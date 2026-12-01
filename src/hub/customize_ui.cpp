#include "app.h"
#if !RH_WIN
#include <strings.h>
#define _stricmp strcasecmp   // macOS: POSIX name for the case-insensitive compare
#endif

#include "customize_logic.h"
#include "hidden_ui.h"
#include "osk.h"
#include "prefs.h"
#include "progress_ui.h"
#include "savestore.h"
#include "ui_sheet.h"

#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#include "third_party/stb_image.h"
#include <miniz.h>   // PNG encoder for the vault copy of a cover

/* ---------- Make it yours: per-game rename + custom cover (L3) and custom shelves (L4) ----------
 * Data: synced prefs (common/prefs.h): renames[key], covers[key], user_shelves. This file only uses the setters; the merge is prefs.cpp's.
 *  - A rename is applied to A.lib[].title (so tiles, hero, details and search all show it); the scanned name is kept here
 *    (custom_original_title) for art/genre lookups and so search still matches it (ListItem::alt_title).
 *  - A custom cover replaces the box art in art_for_entry (tiles.cpp).
 *  - User shelves are appended to Home after the built-in shelves (home_shelves hook); the built-ins are not touched.
 * UI = small modals: Customize (rename / cover / reset), Screenshot cover picker, Add to shelf, Manage shelves, Smart shelf. Every control is a
 * ui::button / osk::input (the screenshot cells are pad stops too), so all of it is pad-navigable. Modals are drawn where their opener lives
 * (custom_draw(loc)) so they nest. Each is a ui::dialog (ui_sheet.h): pinned title, scrolling middle, pinned button row.
 * Screenshot aids: HUB_SHOT_CUSTOM=customize|shots|picker|manager|smart|smart_edit|home_smart|cover:<file>, HUB_SHOT_CUSTOM_SHELVES=<n>. */

namespace {

using hubui::cust::Shelves;

enum Loc { LocRoot = 0, LocDetails = 1, LocCustomize = 2, LocPicker = 3, LocMgr = 4 };

struct Tex { SDL_Texture* t = nullptr; int w = 0, h = 0; std::string stamp; unsigned long long used = 0; };   // used: LRU tick of the last tex_for() hit
static unsigned long long g_tex_tick = 0;

struct Popup { bool want = false; int parent = LocRoot; bool open = false; };   // want: open it on its next draw; open: it is up

struct State {
    hub::prefs::Prefs P;
    std::string sig;
    double checked = -100;
    std::map<std::string, std::string> orig;   // key -> scanned title
    std::map<std::string, Tex> tex;            // cover / thumbnail cache by path
    Popup cust, shots, pick, mgr, smart;
    /* Smart shelf editor (L1): shelf index being edited (-1 = new), name box, the rule draft, the genres to cycle through. */
    int smart_idx = -1;
    char smart_name[64] = {0};
    hub::prefs::ShelfRule smart_rule;
    std::vector<std::string> smart_genres;
    std::map<std::string, std::vector<std::string>> smart_hits;   // Home cache: smart shelf name -> game keys (rebuilt every ~1 s and on a prefs change)
    double smart_hits_at = -100;
    std::string smart_hits_sig;
    std::string key;                           // game the Customize / picker / shots modals are about
    char name_buf[128] = {0};
    std::string name_key;
    char new_buf[64] = {0};
    char edit_buf[64] = {0};
    int edit = -1, del = -1;                   // Manage shelves: row being renamed / awaiting delete confirmation
    std::vector<std::string> shot_files;
    std::string shot_dir;
    bool shot_once = false, shelves_seeded = false;
};
State CU;

double now_s() { return (double)SDL_GetTicks() / 1000.0; }

std::string file_stamp(const std::string& p) {
    std::error_code ec;
    auto fp = std::filesystem::u8path(p);
    auto t = std::filesystem::last_write_time(fp, ec);
    if (ec) return std::string();
    auto sz = std::filesystem::file_size(fp, ec);
    return std::to_string((long long)t.time_since_epoch().count()) + ":" + std::to_string((long long)sz);
}

/* PNG / BMP file -> texture, cached by path + stamp (a missing or unreadable file gives null). */
Tex* tex_for(const std::string& path) {
    SDL_Renderer* ren = A.win ? SDL_GetRenderer(A.win) : nullptr;
    if (!ren || path.empty()) return nullptr;
    std::string st = file_stamp(path);
    if (st.empty()) return nullptr;
    auto it = CU.tex.find(path);
    if (it != CU.tex.end() && it->second.stamp == st) { it->second.used = ++g_tex_tick; return it->second.t ? &it->second : nullptr; }
    if (it != CU.tex.end() && it->second.t) SDL_DestroyTexture(it->second.t);
    while (CU.tex.size() > 64) {   // LRU: free only the oldest unused texture, never the whole cache
        auto old = CU.tex.end();
        for (auto i = CU.tex.begin(); i != CU.tex.end(); ++i) if (old == CU.tex.end() || i->second.used < old->second.used) old = i;
        if (old == CU.tex.end()) break;
        if (old->second.t) SDL_DestroyTexture(old->second.t);
        CU.tex.erase(old);
    }
    Tex nt;
    nt.stamp = st;
    nt.used = ++g_tex_tick;
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
    std::string data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (!data.empty() && data.size() < (48u << 20)) {
        const bool bmp = path.size() > 4 && _stricmp(path.c_str() + path.size() - 4, ".bmp") == 0;
        if (bmp) {
            SDL_RWops* rw = SDL_RWFromConstMem(data.data(), (int)data.size());
            SDL_Surface* s = rw ? SDL_LoadBMP_RW(rw, 1) : nullptr;
            if (s) { nt.t = SDL_CreateTextureFromSurface(ren, s); nt.w = s->w; nt.h = s->h; SDL_FreeSurface(s); }
        } else {
            int w = 0, h = 0, n = 0;
            unsigned char* px = stbi_load_from_memory((const unsigned char*)data.data(), (int)data.size(), &w, &h, &n, 4);
            if (px) {
                nt.t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, w, h);
                if (nt.t) { SDL_UpdateTexture(nt.t, nullptr, px, w * 4); SDL_SetTextureBlendMode(nt.t, SDL_BLENDMODE_BLEND); nt.w = w; nt.h = h; }
                stbi_image_free(px);
            }
        }
    }
    CU.tex[path] = nt;
    return nt.t ? &CU.tex[path] : nullptr;
}

/* PNG / BMP file -> RGBA pixels (top-down). */
bool decode_rgba(const std::string& path, std::vector<unsigned char>* px, int* w, int* h) {
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
    std::string data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (data.empty() || data.size() > (48u << 20)) return false;
    if (path.size() > 4 && _stricmp(path.c_str() + path.size() - 4, ".bmp") == 0) {
        SDL_RWops* rw = SDL_RWFromConstMem(data.data(), (int)data.size());
        SDL_Surface* s = rw ? SDL_LoadBMP_RW(rw, 1) : nullptr;
        if (!s) return false;
        SDL_Surface* c = SDL_ConvertSurfaceFormat(s, SDL_PIXELFORMAT_ABGR8888, 0);
        SDL_FreeSurface(s);
        if (!c) return false;
        *w = c->w; *h = c->h;
        px->resize((size_t)c->w * c->h * 4);
        for (int y = 0; y < c->h; ++y) std::memcpy(px->data() + (size_t)y * c->w * 4, (unsigned char*)c->pixels + (size_t)y * c->pitch, (size_t)c->w * 4);
        SDL_FreeSurface(c);
        return true;
    }
    int n = 0;
    unsigned char* p = stbi_load_from_memory((const unsigned char*)data.data(), (int)data.size(), w, h, &n, 4);
    if (!p) return false;
    px->assign(p, p + (size_t)*w * *h * 4);
    stbi_image_free(p);
    return *w > 0 && *h > 0;
}

/* Where a game's own cover lives in the vault: <vault>/<system>/<key>/cover.png (the cloud engine syncs it with the game's other files). */
std::string vault_cover_path(const hub::GameEntry& e) {
    std::string d = hub::saves::game_dir_path(sys_short(e), e.key);
    while (!d.empty() && (d.back() == '\\' || d.back() == '/')) d.pop_back();
    return d + plat::kSep + "cover.png";
}

/* Decode `src` (PNG or BMP), shrink it to at most 800 px on the long side (a cover is a small picture: keeps the synced file tiny),
 * write it as PNG to the vault path (temp file + rename). */
bool write_vault_cover(const hub::GameEntry& e, const std::string& src, std::string* dst) {
    std::vector<unsigned char> px; int w = 0, h = 0;
    if (!decode_rgba(src, &px, &w, &h)) return false;
    const int longest = std::max(w, h);
    if (longest > 800) {   // integer box-average downscale
        const int k = (longest + 799) / 800;
        const int nw = std::max(1, w / k), nh = std::max(1, h / k);
        std::vector<unsigned char> o((size_t)nw * nh * 4);
        for (int y = 0; y < nh; ++y)
            for (int x = 0; x < nw; ++x) {
                unsigned sum[4] = {0, 0, 0, 0};
                for (int dy = 0; dy < k; ++dy)
                    for (int dx = 0; dx < k; ++dx) {
                        const unsigned char* s = &px[((size_t)(y * k + dy) * w + (x * k + dx)) * 4];
                        for (int c = 0; c < 4; ++c) sum[c] += s[c];
                    }
                for (int c = 0; c < 4; ++c) o[((size_t)y * nw + x) * 4 + c] = (unsigned char)(sum[c] / (unsigned)(k * k));
            }
        px.swap(o); w = nw; h = nh;
    }
    size_t len = 0;
    void* png = tdefl_write_image_to_png_file_in_memory_ex(px.data(), w, h, 4, &len, 6, MZ_FALSE);
    if (!png) return false;
    const std::string out = vault_cover_path(e);
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(out).parent_path(), ec);
    const std::string tmp = out + ".hubtmp";
    bool ok = false;
    {
        std::ofstream f(std::filesystem::u8path(tmp), std::ios::binary | std::ios::trunc);
        f.write((const char*)png, (std::streamsize)len);
        ok = f.good();
    }
    mz_free(png);
    if (ok) { std::filesystem::rename(std::filesystem::u8path(tmp), std::filesystem::u8path(out), ec); ok = !ec; }
    if (!ok) std::filesystem::remove(std::filesystem::u8path(tmp), ec);
    if (ok) *dst = out;
    return ok;
}

/* ---- prefs cache ---- */

std::string prefs_sig() {
    return file_stamp(hub::prefs::prefs_path(hub::saves::vault_dir()));
}

void apply_titles() {
    for (auto& e : A.lib) {
        auto it = CU.orig.find(e.key);
        if (it == CU.orig.end()) it = CU.orig.emplace(e.key, e.title).first;
        e.title = hubui::cust::display_title(CU.P.renames, e.key, it->second);
    }
    A.vis_dirty = true;
}

void reload(bool force) {
    double t = now_s();
    if (!force && t - CU.checked < 1.5) return;
    CU.checked = t;
    std::string sg = prefs_sig();
    if (!force && sg == CU.sig) return;
    CU.sig = sg;
    hub::prefs::Prefs p;
    hub::prefs::load(hub::saves::vault_dir(), &p);   // missing / corrupt = empty prefs
    CU.P = p;
    apply_titles();
}

/* Load the file fresh, let `f` change it with the prefs setters (true = something changed), save, refresh the cache. */
bool commit(const std::function<bool(hub::prefs::Prefs&)>& f) {
    const std::string root = hub::saves::vault_dir();
    hub::prefs::Prefs p;
    hub::prefs::load(root, &p);
    bool ok = true;
    if (f(p)) ok = hub::prefs::save(root, p);
    reload(true);
    return ok;
}

const hub::GameEntry* entry_of(const std::string& key);

/* Cover from any picture: a copy goes into the vault (so it syncs and survives the source being moved), prefs store that copy's path. */
bool set_cover(const std::string& key, const std::string& src) {
    std::string path = src;
    if (const hub::GameEntry* e = entry_of(key)) {
        std::string d;
        if (write_vault_cover(*e, src, &d)) path = d;
    }
    return commit([&](hub::prefs::Prefs& p) { auto m = p.covers; m[key] = path; return hub::prefs::set_covers(&p, m); });
}

bool commit_shelves(const std::function<bool(Shelves*)>& edit) {
    return commit([&](hub::prefs::Prefs& p) {
        Shelves v = p.user_shelves;
        if (!edit(&v)) return false;
        return hub::prefs::set_user_shelves(&p, v);
    });
}

const hub::GameEntry* entry_of(const std::string& key) { return find_entry(key); }

/* ---- smart shelf editor ---- */

void open_smart_editor(int idx, int parent) {
    CU.smart_idx = idx;
    CU.smart_rule = hub::prefs::ShelfRule();
    CU.smart_name[0] = 0;
    if (idx >= 0 && idx < (int)CU.P.user_shelves.size() && CU.P.user_shelves[idx].smart) {
        CU.smart_rule = CU.P.user_shelves[idx].rule;
        std::snprintf(CU.smart_name, sizeof CU.smart_name, "%s", CU.P.user_shelves[idx].name.c_str());
    } else CU.smart_idx = -1;
    CU.smart_genres = progress_genres();
    CU.smart.want = true;
    CU.smart.parent = parent;
}

/* ---- dialog frame ---- */

/* Every modal here is a ui::dialog under its old popup name (QA scripts look the names up). `pp.want` opens it on this draw, `pp.open` keeps it
 * up; set pp.open = false to close it (dialog_end closes the popup). B / Esc close it through the kit (dialog_end), which runs AFTER the
 * dialogs nested in it: B on "Cover from a screenshot" or "Add to shelf" opened from Customize now closes only that one (each used to read B at
 * its top, before its nested dialog, so one B closed both). The old heading is the pinned title, the grey line under it the subtitle. */
bool begin_dialog(const char* name, const char* title, Popup& pp, ui::DialogSize size, const char* subtitle = nullptr) {
    if (pp.want) { pp.open = true; pp.want = false; }
    ui::DialogOpts o;
    o.keep_id = true;
    o.back_closes = true;
    o.subtitle = subtitle;
    return ui::dialog_begin(name, title, &pp.open, size, o);
}

void sub_heading(const char* t) {
    ImGui::Dummy(ImVec2(0, sp(1.f)));
    ImGui::PushFont(ui::F.bold);
    ImGui::TextUnformatted(t);
    ImGui::PopFont();
}

/* "New shelf name [____] (Create)" row. Returns true when a shelf was made (name of it in *made). */
bool new_shelf_row(char* buf, size_t sz, const char* idsuffix, std::string* made) {
    bool go = false;
    ImGui::PushID(idsuffix);
    ImGui::SetNextItemWidth(sp(26.f));
    if (osk::input("##newshelf", "New shelf name", buf, sz, ImGuiInputTextFlags_EnterReturnsTrue)) go = buf[0] != 0;
    ui::dialog_same_line(ui::dialog_button_w("Create shelf", true), sp(1.f));   // under the box when the dialog is narrow
    if (ui::button("Create shelf", ImVec2(0, sp(4.f)), false, true, ui::Icon::Plus)) go = true;
    ImGui::PopID();
    if (!go) return false;
    std::string nm;
    bool ok = commit_shelves([&](Shelves* v) { return hubui::cust::add_shelf(v, buf, &nm); });
    if (!ok || nm.empty()) { push_toast(nm.empty() ? "You can have up to 24 shelves" : "Couldn't save the shelf", COL_BAD, 4.0); return false; }
    buf[0] = 0;
    if (made) *made = nm;
    return true;
}

/* ---------- screenshot cover picker ---------- */

void draw_shots() {
    const hub::GameEntry* e = entry_of(CU.key);
    if (!begin_dialog("Cover from a screenshot##cust", "Cover from a screenshot", CU.shots, ui::DialogSize::Large, e ? e->title.c_str() : nullptr)) return;
    if (!e) { CU.shots.open = false; ui::dialog_end(); return; }
    if (CU.shot_files.empty())
        ImGui::TextWrapped("No screenshots yet. Take one in game from the quick menu (View + Y), then come back.");
    const float tw = sp(18.f), th = tw / 1.6f;
    const float avail = ImGui::GetContentRegionAvail().x;
    const int per_row = std::max(1, (int)((avail + sp(1.f)) / (tw + sp(1.f))));
    /* The pictures are the dialog's scrolling middle (they were a nested list with its own scrollbar). Each one is a pad stop (EnableNav: the
     * D-pad walks the grid, A picks it like a click); the focus ring shows for the pad / keyboard focus and under the mouse. */
    for (size_t i = 0; i < CU.shot_files.size() && i < 40; ++i) {
        const std::string path = CU.shot_dir + "\\" + CU.shot_files[i];
        ImGui::PushID((int)i);
        if (i % per_row) ImGui::SameLine(0, sp(1.f));
        ImVec2 p = ImGui::GetCursorScreenPos();
        bool pick = ImGui::InvisibleButton("shot", ImVec2(tw, th), ImGuiButtonFlags_EnableNav);
        const bool pad_focus = ImGui::IsItemFocused() && ImGui::GetIO().NavVisible;   // a mouse click also sets the focus: no ring for that
        const bool hot = ImGui::IsItemHovered() || pad_focus;
        if (i == 0) ImGui::SetItemDefaultFocus();
        if (pad_focus && g_headless) shot_trace_once("cover-focus", CU.key + " i=" + std::to_string(i));   // QA trace (HUB_SHOT_TRACE)
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p1(p.x + tw, p.y + th);
        dl->AddRectFilled(p, p1, IM_COL32(0, 0, 0, 255), sp(1.f));
        if (Tex* t = tex_for(path)) ui::draw_art(dl, t->t, t->w, t->h, p, p1, sp(1.f));
        if (hot) ui::focus_ring(dl, p, p1, sp(1.f));
        ImGui::PopID();
        if (pick) {
            bool ok = set_cover(CU.key, path);
            push_toast(ok ? "Cover set from the screenshot" : "Couldn't save the cover", ok ? COL_GOOD : COL_BAD, 3.0);
            CU.shots.open = false;
        }
    }
    ui::dialog_buttons();
    if (ui::button("Cancel", ImVec2(sp(14.f), sp(4.5f)))) CU.shots.open = false;
    ui::dialog_end();
}

/* ---------- Add to shelf ---------- */

void draw_manager();

/* Counts how many library games a rule picks right now (for the editor's live line). */
int smart_match_count(const hub::prefs::ShelfRule& r) {
    int n = 0;
    const unsigned long long now = unix_now();
    for (const auto& e : A.lib) if (hubui::prog::rule_matches(r, progress_facts(e), now)) ++n;
    return n;
}

void draw_smart() {
    if (!begin_dialog("Smart shelf##cust", CU.smart_idx >= 0 ? "Edit smart shelf" : "New smart shelf", CU.smart, ui::DialogSize::Large,
                      "It fills itself with every game that matches. Leave a row alone to ignore it.")) return;
    using hubui::prog::next_players; using hubui::prog::next_days; using hubui::prog::next_decade;
    hub::prefs::ShelfRule& r = CU.smart_rule;
    sub_heading("Name");
    ImGui::SetNextItemWidth(sp(34.f));
    osk::input("##smart_name", "Shelf name", CU.smart_name, sizeof CU.smart_name);

    sub_heading("Consoles");
    {
        static const char* const kSys[] = {"n64", "gc", "wii", "wiiu", "3ds", "nds", "gba", "gbc", "gb", "ps1", "ps2", "psp", "switch", "switch2"};
        bool first = true;
        for (const char* sy : kSys) {
            bool have = false;
            for (const auto& e : A.lib) if (hub::console_id(e) == sy) { have = true; break; }
            const bool on = std::find(r.systems.begin(), r.systems.end(), sy) != r.systems.end();
            if (!have && !on) continue;   // only consoles the player has games for
            std::string up = sy;
            for (auto& c : up) c = (char)std::toupper((unsigned char)c);
            if (hub::console_is_switch2(sy)) up = "SWITCH 2";
            if (!first) ui::dialog_same_line(ui::dialog_button_w(up.c_str(), on), sp(0.75f));   // the chips wrap at the dialog's edge
            first = false;
            ImGui::PushID(sy);
            if (ui::button(up.c_str(), ImVec2(0, sp(3.5f)), on, true, on ? ui::Icon::Check : ui::Icon::None)) hubui::prog::toggle_system(&r, sy);
            ImGui::PopID();
        }
        if (first) ImGui::TextDisabled("Add some games first.");
    }

    sub_heading("Match");
    const float bw = sp(24.f), bh = sp(3.75f);
    {   // genre: cycles any -> each genre in the library -> any
        std::string lbl = "Genre: " + (r.genre.empty() ? std::string("any") : r.genre);
        if (ui::button(lbl.c_str(), ImVec2(bw, bh), !r.genre.empty())) {
            const auto& g = CU.smart_genres;
            auto it = std::find(g.begin(), g.end(), r.genre);
            if (r.genre.empty()) r.genre = g.empty() ? std::string() : g.front();
            else if (it == g.end() || it + 1 == g.end()) r.genre.clear();
            else r.genre = *(it + 1);
        }
        ui::dialog_same_line(bw, sp(1.f));
        lbl = r.min_players > 0 ? "Players: " + std::to_string(r.min_players) + " or more" : std::string("Players: any");
        if (ui::button(lbl.c_str(), ImVec2(bw, bh), r.min_players > 0)) r.min_players = next_players(r.min_players);
    }
    {
        std::string lbl = "Status: " + (r.status.empty() ? std::string("any") : hubui::prog::status_label(r.status));
        if (ui::button(lbl.c_str(), ImVec2(bw, bh), !r.status.empty())) r.status = hubui::prog::next_status(r.status);
        ui::dialog_same_line(bw, sp(1.f));
        lbl = r.decade > 0 ? "Decade: the " + std::to_string(r.decade) + "s" : std::string("Decade: any");
        if (ui::button(lbl.c_str(), ImVec2(bw, bh), r.decade > 0)) r.decade = next_decade(r.decade);
    }
    {
        std::string lbl = r.not_played_days > 0 ? "Not played in " + std::to_string(r.not_played_days) + " days" : std::string("Last played: any time");
        if (ui::button(lbl.c_str(), ImVec2(bw, bh), r.not_played_days > 0)) r.not_played_days = next_days(r.not_played_days);
        ui::dialog_same_line(bw, sp(1.f));
        if (ui::button("Favorites only", ImVec2(bw, bh), r.favorites_only, true, r.favorites_only ? ui::Icon::Check : ui::Icon::None)) r.favorites_only = !r.favorites_only;
    }

    ImGui::Dummy(ImVec2(0, sp(1.f)));
    const bool empty = hubui::prog::rule_is_empty(r);
    ImGui::PushTextWrapPos(0.f);   // a long rule wraps inside the dialog
    if (empty) ImGui::TextDisabled("Pick at least one thing to match.");
    else {
        const int n = smart_match_count(r);
        ImGui::TextDisabled("%s  -  %d game%s right now", hubui::prog::rule_summary(r).c_str(), n, n == 1 ? "" : "s");
    }
    ImGui::PopTextWrapPos();
    ui::dialog_buttons();
    if (ui::button("Save shelf", ImVec2(sp(16.f), sp(4.5f)), true, !empty, ui::Icon::Check)) {
        const std::string nm = CU.smart_name;
        const hub::prefs::ShelfRule rule = r;
        const int idx = CU.smart_idx;
        std::string made;
        bool ok = commit_shelves([&](Shelves* v) {
            return idx >= 0 ? hubui::prog::edit_smart_shelf(v, idx, nm, rule) : hubui::prog::add_smart_shelf(v, nm, rule, &made);
        });
        if (ok) { push_toast("Smart shelf saved", COL_GOOD, 2.5); CU.smart_hits_at = -100; CU.smart.open = false; }
        else push_toast(CU.P.user_shelves.size() >= 24 ? "You can have up to 24 shelves" : "Couldn't save the shelf", COL_BAD, 4.0);
    }
    ui::dialog_same_line(sp(14.f), sp(1.f));
    if (ui::button("Cancel", ImVec2(sp(14.f), sp(4.5f)))) CU.smart.open = false;
    ui::dialog_end();
}

void draw_picker() {
    const hub::GameEntry* e = entry_of(CU.key);
    if (!begin_dialog("Add to shelf##cust", "Add to shelf", CU.pick, ui::DialogSize::Medium, e ? e->title.c_str() : nullptr)) return;
    if (!e) { CU.pick.open = false; ui::dialog_end(); return; }
    const Shelves shelves = CU.P.user_shelves;
    if (shelves.empty()) ImGui::TextWrapped("You have no shelves yet. Name one below and this game goes in it.");
    for (size_t i = 0; i < shelves.size(); ++i) {   // the shelves are the dialog's scrolling middle (they were a nested list with its own scrollbar)
        const bool in = hubui::cust::has_game(shelves, (int)i, CU.key);
        std::string lbl = shelves[i].smart ? shelves[i].name + "  (smart: " + hubui::prog::rule_summary(shelves[i].rule) + ")"
                                           : shelves[i].name + "  (" + std::to_string(shelves[i].keys.size()) + ")";
        ImGui::PushID((int)i);
        if (ui::button(lbl.c_str(), ImVec2(-FLT_MIN, sp(4.5f)), in, !shelves[i].smart, in ? ui::Icon::Check : ui::Icon::Plus)) {
            const std::string key = CU.key;
            bool ok = commit_shelves([&](Shelves* v) { return hubui::cust::toggle_game(v, (int)i, key); });
            if (ok) push_toast(in ? "Removed from " + shelves[i].name : "Added to " + shelves[i].name, COL_GOOD, 2.5);
            else push_toast("Couldn't save the shelf", COL_BAD, 4.0);
        }
        if (i == 0) ImGui::SetItemDefaultFocus();
        ImGui::PopID();
    }
    sub_heading("New shelf");
    std::string made;
    if (new_shelf_row(CU.new_buf, sizeof CU.new_buf, "pick", &made)) {
        const std::string key = CU.key;
        commit_shelves([&](Shelves* v) { int at = hubui::cust::find_shelf(*v, made); return at >= 0 && hubui::cust::add_game(v, at, key); });
        push_toast("Added to " + made, COL_GOOD, 2.5);
    }
    ui::dialog_buttons();
    if (ui::button("New smart shelf...", ImVec2(0, sp(4.5f)), false, true, ui::Icon::Plus)) open_smart_editor(-1, LocPicker);
    ui::dialog_same_line(ui::dialog_button_w("Manage shelves", true), sp(1.f));
    if (ui::button("Manage shelves", ImVec2(0, sp(4.5f)), false, true, ui::Icon::Gear)) { CU.mgr.want = true; CU.mgr.parent = LocPicker; }
    ui::dialog_same_line(sp(14.f), sp(1.f));
    if (ui::button("Done", ImVec2(sp(14.f), sp(4.5f)), true)) CU.pick.open = false;
    if (CU.mgr.parent == LocPicker) draw_manager();   // opened from here: nests inside this modal (see custom_draw)
    if (CU.smart.parent == LocPicker) draw_smart();
    ui::dialog_end();
}

/* ---------- Manage shelves: new / rename / reorder / delete ---------- */

void draw_manager() {
    if (!begin_dialog("Manage shelves##cust", "Your shelves", CU.mgr, ui::DialogSize::Large, "They show on Home after the built-in shelves.")) return;
    std::string made;
    new_shelf_row(CU.new_buf, sizeof CU.new_buf, "mgr", &made);
    if (ui::button("New smart shelf...", ImVec2(0, sp(4.f)), false, true, ui::Icon::Plus)) open_smart_editor(-1, LocMgr);
    ImGui::Dummy(ImVec2(0, sp(1.f)));
    const Shelves shelves = CU.P.user_shelves;
    if (shelves.empty()) ImGui::TextDisabled("No shelves yet.");
    /* the shelves are the dialog's scrolling middle (they were a nested list with its own scrollbar); each row's buttons wrap at the edge */
    auto next = [](const char* label, bool icon) { ui::dialog_same_line(ui::dialog_button_w(label, icon), sp(1.f)); };
    for (int i = 0; i < (int)shelves.size(); ++i) {
        ImGui::PushID(i);
        ImGui::PushFont(ui::F.bold);
        ImGui::Text("%s", shelves[i].name.c_str());
        ImGui::PopFont();
        {
            char cnt[32];
            std::snprintf(cnt, sizeof cnt, "%d game%s", (int)shelves[i].keys.size(), shelves[i].keys.size() == 1 ? "" : "s");
            const std::string what = shelves[i].smart ? "smart: " + hubui::prog::rule_summary(shelves[i].rule) : std::string(cnt);
            ui::dialog_same_line(ImGui::CalcTextSize(what.c_str()).x);   // beside the name when it fits, else under it (and wrapped)
            ImGui::PushTextWrapPos(0.f);
            ImGui::TextDisabled("%s", what.c_str());
            ImGui::PopTextWrapPos();
        }
        if (CU.edit == i) {
            ImGui::SetNextItemWidth(sp(26.f));
            bool go = osk::input("##rename_shelf", "Shelf name", CU.edit_buf, sizeof CU.edit_buf, ImGuiInputTextFlags_EnterReturnsTrue);
            next("Save", false);
            if (ui::button("Save", ImVec2(0, sp(4.f)), true)) go = true;
            next("Cancel", false);
            if (ui::button("Cancel", ImVec2(0, sp(4.f)))) CU.edit = -1;
            if (go) {
                const std::string nn = CU.edit_buf;
                commit_shelves([&](Shelves* v) { return hubui::cust::rename_shelf(v, i, nn); });
                CU.edit = -1;
            }
        } else if (CU.del == i) {
            ImGui::TextWrapped("Delete this shelf? The games stay in your library.");
            if (ui::button("Yes, delete", ImVec2(0, sp(4.f)), true)) { commit_shelves([&](Shelves* v) { return hubui::cust::delete_shelf(v, i); }); CU.del = -1; }
            next("Keep it", false);
            if (ui::button("Keep it", ImVec2(0, sp(4.f)))) CU.del = -1;
        } else {
            if (ui::button("Up", ImVec2(0, sp(4.f)), false, i > 0, ui::Icon::ChevronL)) commit_shelves([&](Shelves* v) { return hubui::cust::move_shelf(v, i, -1); });
            next("Down", true);
            if (ui::button("Down", ImVec2(0, sp(4.f)), false, i + 1 < (int)shelves.size(), ui::Icon::ChevronR)) commit_shelves([&](Shelves* v) { return hubui::cust::move_shelf(v, i, +1); });
            next("Rename", false);
            if (ui::button("Rename", ImVec2(0, sp(4.f)))) { CU.edit = i; CU.del = -1; std::snprintf(CU.edit_buf, sizeof CU.edit_buf, "%s", shelves[i].name.c_str()); }
            if (shelves[i].smart) {
                next("Edit rule", true);
                if (ui::button("Edit rule", ImVec2(0, sp(4.f)), false, true, ui::Icon::Gear)) open_smart_editor(i, LocMgr);
            }
            next("Delete", true);
            if (ui::button("Delete", ImVec2(0, sp(4.f)), false, true, ui::Icon::Close)) { CU.del = i; CU.edit = -1; }
        }
        ImGui::Dummy(ImVec2(0, sp(0.75f)));
        ImGui::PopID();
    }
    ui::dialog_buttons();
    if (ui::button("Done", ImVec2(sp(14.f), sp(4.5f)), true)) { CU.edit = CU.del = -1; CU.mgr.open = false; }
    if (CU.smart.parent == LocMgr) draw_smart();
    ui::dialog_end();
    if (!CU.mgr.open) CU.edit = CU.del = -1;   // closed (Done, B / Esc): no row stays half-renamed or half-deleted
}

/* ---------- Customize (rename / cover / reset) ---------- */

void refresh_shots(const hub::GameEntry& e) {
    CU.shot_dir = hub::saves::game_dir_path(sys_short(e), e.key);
    while (!CU.shot_dir.empty() && (CU.shot_dir.back() == '\\' || CU.shot_dir.back() == '/')) CU.shot_dir.pop_back();
    CU.shot_dir += plat::kSep; CU.shot_dir += "shots";
    CU.shot_files.clear();
    std::error_code ec;
    for (auto& it : std::filesystem::directory_iterator(std::filesystem::u8path(CU.shot_dir), ec)) {
        if (!it.is_regular_file(ec)) continue;
        std::string n = it.path().filename().u8string(), x = n.size() > 4 ? n.substr(n.size() - 4) : "";
        for (auto& c : x) c = (char)std::tolower((unsigned char)c);
        if (x == ".png" || x == ".bmp") CU.shot_files.push_back(n);
    }
    std::sort(CU.shot_files.begin(), CU.shot_files.end(), std::greater<std::string>());   // newest first (timestamp names)
}

void draw_customize() {
    const hub::GameEntry* ep = entry_of(CU.key);
    const std::string orig = ep ? custom_original_title(*ep) : std::string();
    /* The middle scrolls and the button row (Reset / Done) stays on screen, so Done is never cut off on a short window. */
    if (!begin_dialog("Customize##cust", "Customize", CU.cust, ui::DialogSize::Medium, ep ? orig.c_str() : nullptr)) return;
    if (!ep) { CU.cust.open = false; ui::dialog_end(); return; }
    const hub::GameEntry& e = *ep;
    if (CU.name_key != e.key) { CU.name_key = e.key; std::snprintf(CU.name_buf, sizeof CU.name_buf, "%s", e.title.c_str()); }
    const bool renamed = custom_is_renamed(e.key);
    auto cit = CU.P.covers.find(e.key);
    const bool has_cover = cit != CU.P.covers.end() && !cit->second.empty();
    bool hide_now = false;

    sub_heading("Name");
    ImGui::SetNextItemWidth(sp(34.f));
    bool go = osk::input("##cust_name", "Game name", CU.name_buf, sizeof CU.name_buf, ImGuiInputTextFlags_EnterReturnsTrue);
    ui::dialog_same_line(ui::dialog_button_w("Rename"), sp(1.f));
    if (ui::button("Rename", ImVec2(0, sp(4.f)), true)) go = true;
    if (go) {
        const std::string nn = CU.name_buf, key = e.key;
        bool ok = commit([&](hub::prefs::Prefs& p) { return hub::prefs::set_renames(&p, hubui::cust::with_rename(p.renames, key, orig, nn)); });
        push_toast(ok ? "Name saved" : "Couldn't save the name", ok ? COL_GOOD : COL_BAD, 2.5);
        CU.name_key.clear();
    }
    if (renamed) {
        if (ui::button("Back to original name", ImVec2(0, sp(4.f)))) {
            const std::string key = e.key;
            commit([&](hub::prefs::Prefs& p) { auto m = p.renames; m.erase(key); return hub::prefs::set_renames(&p, m); });
            CU.name_key.clear();
        }
    }

    sub_heading("Cover");
    if (has_cover) ImGui::TextDisabled("Using your own cover picture.");
    else ImGui::TextDisabled("Using the normal box art.");
    {
        std::string f = osk::file("cust_cover", ui::button("From a file...", ImVec2(0, sp(4.f)), false, true, ui::Icon::Folder), {".png", ".bmp"});
        if (!f.empty()) {
            if (!tex_for(f)) push_toast("Couldn't read that picture (PNG or BMP)", COL_BAD, 4.0);
            else {
                const std::string key = e.key;
                bool ok = set_cover(key, f);
                push_toast(ok ? "Cover set" : "Couldn't save the cover", ok ? COL_GOOD : COL_BAD, 3.0);
            }
        }
    }
    ui::dialog_same_line(ui::dialog_button_w("Pick a screenshot", true), sp(1.f));
    {   // the screenshot list: re-read every 2 s or when the game changes
        static std::string s_k; static double s_at = -10;
        if (CU.shots.want || s_k != e.key || now_s() - s_at > 2.0) { s_k = e.key; s_at = now_s(); refresh_shots(e); }
    }
    const bool have_shots = !CU.shot_files.empty();
    if (ui::button("Pick a screenshot", ImVec2(0, sp(4.f)), false, have_shots, ui::Icon::Play)) { CU.shots.want = true; CU.shots.parent = LocCustomize; }
    if (!have_shots && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("This game has no screenshots yet. Take one in game, then come back.");
    if (has_cover) {
        ui::dialog_same_line(ui::dialog_button_w("Back to box art"), sp(1.f));
        if (ui::button("Back to box art", ImVec2(0, sp(4.f)))) {
            const std::string key = e.key;
            commit([&](hub::prefs::Prefs& p) { auto m = p.covers; m.erase(key); return hub::prefs::set_covers(&p, m); });
            std::error_code ec; std::filesystem::remove(std::filesystem::u8path(vault_cover_path(e)), ec);
        }
    }

    sub_heading("Shelves");
    {
        int n = hubui::cust::membership_count(CU.P.user_shelves, e.key);
        ImGui::TextDisabled(n ? "On %d of your shelves." : "Not on any of your shelves.", n);
        if (ui::button("Add to shelf...", ImVec2(0, sp(4.f)), false, true, ui::Icon::Plus)) { CU.pick.want = true; CU.pick.parent = LocCustomize; }
    }

    if (!is_native(e)) {   // Hide game (library-12): one press, then an Undo card; synced to all your PCs like the Hidden games list
        sub_heading("Hide");
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("Takes it off your shelves and out of the library. Show hidden brings it back to look at.");   // wrapped: it ran off the card (1.40.0 UI QA)
        ImGui::PopStyleColor();
        if (ui::button("Hide game", ImVec2(0, sp(4.f)), false, true, ui::Icon::Close)) hide_now = true;
    }
    ui::dialog_buttons();
    if (hide_now) {
        const std::string hk = e.key;
        hide_game_now(hk);   // e is gone from the library after this
        CU.cust.open = false;
        ui::dialog_end();
        return;
    }

    if (renamed || has_cover) {
        if (ui::button("Reset everything", ImVec2(0, sp(4.5f)))) {
            const std::string key = e.key;
            commit([&](hub::prefs::Prefs& p) {
                auto r = p.renames; r.erase(key);
                auto c = p.covers; c.erase(key);
                bool a = hub::prefs::set_renames(&p, r), b = hub::prefs::set_covers(&p, c);
                return a || b;
            });
            { std::error_code ec; std::filesystem::remove(std::filesystem::u8path(vault_cover_path(e)), ec); }
            CU.name_key.clear();
            push_toast("Back to the original name and cover", COL_GOOD, 2.5);
        }
        ui::dialog_same_line(sp(14.f), sp(1.f));
    }
    if (ui::button("Done", ImVec2(sp(14.f), sp(4.5f)), true)) CU.cust.open = false;
    if (CU.shots.parent == LocCustomize) draw_shots();
    if (CU.pick.parent == LocCustomize) draw_picker();
    ui::dialog_end();
}

}  // namespace

/* ======================= public hooks (declared in app.h) ======================= */

void custom_reset_originals() {
    CU.orig.clear();
    CU.name_key.clear();
    reload(true);   // loads prefs and applies the renames to the fresh A.lib
}

std::string custom_original_title(const hub::GameEntry& e) {
    auto it = CU.orig.find(e.key);
    return it == CU.orig.end() ? e.title : it->second;
}

bool custom_is_renamed(const std::string& key) { return CU.P.renames.count(key) != 0 && CU.orig.count(key) != 0 && CU.P.renames.at(key) != CU.orig.at(key); }

bool custom_cover(const std::string& key, SDL_Texture** tex, int* w, int* h) {
    auto it = CU.P.covers.find(key);
    if (it == CU.P.covers.end() || it->second.empty()) return false;
    Tex* t = tex_for(it->second);
    if (!t) {   // the stored path is from another PC (or moved): this PC's synced vault copy of the cover
        const hub::GameEntry* e = find_entry(key);
        if (e) t = tex_for(vault_cover_path(*e));
    }
    if (!t) return false;
    *tex = t->t; *w = t->w; *h = t->h;
    return true;
}

bool custom_set_cover(const std::string& key, const std::string& path) { return !key.empty() && set_cover(key, path); }

const hub::prefs::Progress* custom_progress(const std::string& key) {
    auto it = CU.P.progress.find(key);
    return it == CU.P.progress.end() ? nullptr : &it->second;
}

bool custom_set_status(const std::string& key, const std::string& status) {
    if (key.empty() || !hubui::prog::valid_status(status)) return false;
    return commit([&](hub::prefs::Prefs& p) { return hub::prefs::set_progress(&p, hubui::prog::with_status(p.progress, key, status)); }) ;
}

bool custom_set_note(const std::string& key, const std::string& note) {
    if (key.empty()) return false;
    return commit([&](hub::prefs::Prefs& p) { return hub::prefs::set_progress(&p, hubui::prog::with_note(p.progress, key, note)); });
}

void custom_open_customize(const std::string& key) {
    CU.key = key;
    CU.cust.want = true;
    CU.cust.parent = LocDetails;
}

void custom_open_picker(const std::string& key, bool from_details) {
    if (!entry_of(key)) return;
    CU.key = key;
    CU.pick.want = true;
    CU.pick.parent = from_details ? LocDetails : LocRoot;
}

void custom_open_manager() { CU.mgr.want = true; CU.mgr.parent = LocRoot; }

void custom_draw(int loc) {
    if (loc == LocRoot) {
        reload(false);
        if (g_headless && !CU.shelves_seeded && ImGui::GetFrameCount() > 4) {   // screenshot aid: HUB_SHOT_CUSTOM_SHELVES=<n> made-up shelves (screenshot vault only)
            CU.shelves_seeded = true;
            if (const char* ns = std::getenv("HUB_SHOT_CUSTOM_SHELVES")) {
                const int n = std::max(0, std::min(24, std::atoi(ns)));
                commit_shelves([&](Shelves* v) {
                    bool any = false;
                    for (int i = 0; i < n; ++i) {
                        std::string made;
                        if (i % 4 == 3) {   // every fourth one is a smart shelf
                            hub::prefs::ShelfRule r;
                            r.systems = {"gc", "n64"};
                            r.min_players = 2;
                            any = hubui::prog::add_smart_shelf(v, "Party games " + std::to_string(i + 1), r, &made) || any;
                        } else {
                            any = hubui::cust::add_shelf(v, "Weekend shelf " + std::to_string(i + 1), &made) || any;
                            const int at = hubui::cust::find_shelf(*v, made);
                            if (at >= 0 && i % 2 == 0) hubui::cust::add_game(v, at, "fake:2");
                        }
                    }
                    return any;
                });
            }
        }
        if (g_headless && !CU.shot_once && ImGui::GetFrameCount() > 8) {   // screenshot aid: HUB_SHOT_CUSTOM=customize|picker|manager|shots
            const char* c = std::getenv("HUB_SHOT_CUSTOM");
            if (c && !A.sel_game.empty() && entry_of(A.sel_game)) {
                CU.shot_once = true;
                std::string m = c;
                if (m == "customize" || m == "shots") { A.show_details = true; custom_open_customize(A.sel_game); CU.shots.parent = LocCustomize; CU.shots.want = m == "shots"; }
                else if (m == "picker") custom_open_picker(A.sel_game, false);
                else if (m == "manager") custom_open_manager();
                else if (m == "smart") { open_smart_editor(-1, LocRoot); CU.smart_rule.systems = {"n64"}; CU.smart_rule.min_players = 2; CU.smart_rule.favorites_only = true; std::snprintf(CU.smart_name, sizeof CU.smart_name, "Co-op favorites"); }
                else if (m == "smart_edit") {   // edit the first smart shelf (shelf 0 is often a plain one): seeded with its name and rule
                    int si = -1;
                    for (int i = 0; i < (int)CU.P.user_shelves.size() && si < 0; ++i) if (CU.P.user_shelves[i].smart) si = i;
                    open_smart_editor(si, LocRoot);
                }
                else if (m.compare(0, 6, "cover:") == 0) custom_set_cover(A.sel_game, m.substr(6));   // QA: copy this picture in as the selected game's cover
            }
        }
    }
    if (CU.cust.parent == loc) draw_customize();
    if (CU.pick.parent == loc) draw_picker();
    if (CU.mgr.parent == loc) draw_manager();
    if (CU.smart.parent == loc) draw_smart();
}

/* Home: the user's shelves, after the built-in ones. Tiles are the same as everywhere (spec_for_entry / draw_tile). */
void custom_home_shelves(float avail, float tw, float th, float gap, float bleed) {
    if (A.lib.empty()) return;
    if (g_headless && ImGui::GetFrameCount() > 10) { const char* c = std::getenv("HUB_SHOT_CUSTOM"); if (c && std::string(c) == "home_smart") ImGui::SetScrollHereY(0.05f); }   // screenshot aid: scroll Home to the user shelves
    /* Smart shelves: evaluate each rule against the library (at most once a second, or right after a prefs change), then treat the
     * result like a hand-made shelf. Nothing is stored: the rule is the shelf. */
    Shelves shelves = CU.P.user_shelves;
    bool any_smart = false;
    for (const auto& sh : shelves) any_smart = any_smart || sh.smart;
    if (any_smart) {
        const std::string sig = CU.sig + "|" + std::to_string(A.lib.size());
        if (CU.smart_hits_sig != sig || now_s() - CU.smart_hits_at > 1.0) {
            CU.smart_hits_sig = sig;
            CU.smart_hits_at = now_s();
            std::vector<hubui::prog::Facts> facts;
            std::map<std::string, std::string> titles;
            for (const auto& e : A.lib) { facts.push_back(progress_facts(e)); titles[e.key] = e.title; }
            Shelves res = hubui::prog::resolve_smart(shelves, facts, titles, unix_now());
            CU.smart_hits.clear();
            for (const auto& sh : res) if (sh.smart) CU.smart_hits[sh.name] = sh.keys;
        }
        for (auto& sh : shelves) if (sh.smart) sh.keys = CU.smart_hits[sh.name];
    }
    std::map<std::string, int> idx;
    for (const auto& sh : shelves)
        for (const auto& k : sh.keys)
            if (const hub::GameEntry* e = find_entry(k)) idx[k] = (int)(e - A.lib.data());
    const std::vector<hubui::Shelf> view = hubui::cust::compose_user_shelves(shelves, idx);
    for (const hubui::Shelf& sh : view) {
        bool overflow = hubui::shelf_max_scroll((int)sh.items.size(), tw, gap, bleed, avail) > 0;
        shelf_header(sh.title.c_str(), "", bleed, (int)sh.items.size(), nullptr, overflow);
        shelf_strip("shelf_" + sh.id, (int)sh.items.size(), tw, th, [&](int i, ImVec2 sz) {
            const hub::GameEntry& e = A.lib[sh.items[i]];
            TileSpec spec = spec_for_entry(e, sh.id.c_str(), false, true);
            TileResult r = draw_tile(spec, sz);
            handle_entry_result(e, spec, r);
            return r;
        });
        ImGui::Dummy(ImVec2(0, sp(1.f)));
    }
    if (!CU.P.user_shelves.empty()) {   // only once a shelf exists; before that, Manage shelves is reached from "Add to shelf..."
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + bleed);
        if (ui::button("Edit your shelves...", ImVec2(0, 0), false, true, ui::Icon::Plus)) custom_open_manager();
        ImGui::Dummy(ImVec2(0, sp(1.f)));
    }
}
