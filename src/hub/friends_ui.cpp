#include "app.h"
#include <cstring>
#include "../net/username.h"
#include "prefs.h"
#include "profile.h"
#include "runner_ctl.h"
#include "toast.h"
#include "ui_sound.h"
#include "attach_xfer.h"
#include "../net/ident_env.h"
#include "winutil.h"
#include "challenge_ui.h"
#include "friend_pick_ui.h"
#include "hack_ui.h"
#include "ui_sheet.h"
#include "dialogs2b_logic.h"
#include "notice_logic.h"

#include <algorithm>
#if !RH_WIN
#include "plat/plat_proc.h"
#else
#include <shellapi.h>
#endif

FriendsUi FR;
static std::set<std::string> g_fake_queued;   // screenshot aid: fake lines that show the "Waiting to send" tag

/* friends_ui.inc - friends list panel, chat, lobby invites, notifications. Included by main.cpp (after the art helpers),
 * so it can use App A and its helpers. Data comes from hubnet::FriendsClient, or from fake data (HUB_SHOT_FAKE_FRIENDS). */




long long wall_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

/* ---------- data accessors (real client or fake) ---------- */
static void fr_refresh_lists() {
    int fc = ImGui::GetCurrentContext() ? ImGui::GetFrameCount() : 0;
    if (FR.d_frame == fc && fc != 0) return;
    FR.d_frame = fc;
    FR.d_friends = FR.fake ? FR.f_friends : FR.cli.friends();
    FR.d_in = FR.fake ? FR.f_in : FR.cli.incoming_requests();
    FR.d_out = FR.fake ? FR.f_out : FR.cli.outgoing_requests();
    std::string me = FR.fake ? std::string() : FR.cli.my_uid();
    hubnet::dedupe_friends(FR.d_friends, me);
    hubnet::dedupe_requests(FR.d_friends, FR.d_in, FR.d_out, me);
    FR.d_stale.clear();
    FR.d_ask.clear();
    if (!FR.show_dupes) {
        std::set<std::string> retired;
        if (!FR.fake && FR.started) retired = FR.cli.retired_ids();
        std::vector<hubnet::StaleEntry> stale = hubnet::stale_same_name(FR.d_friends, retired);
        if (!stale.empty()) {
            std::vector<hubnet::Friend> keep;
            for (auto& f : FR.d_friends) {
                const hubnet::StaleEntry* e = nullptr;
                for (auto& s : stale) if (s.uid == f.uid) e = &s;
                if (e && e->confirmed) FR.d_stale.push_back(f);
                else {
                    if (e && !FR.kept_uids.count(f.uid)) FR.d_ask.push_back(f);
                    keep.push_back(f);
                }
            }
            FR.d_friends = std::move(keep);
        }
    }
}
const std::vector<hubnet::Friend>& fr_friends() { fr_refresh_lists(); return FR.d_friends; }
const std::vector<hubnet::Request>& fr_incoming() { fr_refresh_lists(); return FR.d_in; }
const std::vector<hubnet::Request>& fr_outgoing() { fr_refresh_lists(); return FR.d_out; }
const std::vector<hubnet::Message>& fr_conv(const std::string& uid) { return FR.fake ? FR.f_conv[uid] : FR.cli.conversation(uid); }
int fr_unread(const std::string& uid) {
    if (FR.fake) { auto it = FR.f_unread.find(uid); return it == FR.f_unread.end() ? 0 : it->second; }
    return FR.cli.unread(uid);
}
int fr_total_unread() {
    if (!FR.fake) return FR.cli.total_unread();
    int n = 0;
    for (auto& kv : FR.f_unread) n += kv.second;
    return n;
}
void fr_mark_read(const std::string& uid) { if (FR.fake) FR.f_unread[uid] = 0; else FR.cli.mark_read(uid); }
bool g_shot_admin = false;                       // screenshot aids (HUB_SHOT_ADMIN / HUB_SHOT_ACCESS)
hubnet::Access g_shot_access = hubnet::Access::Ok;
bool fr_is_admin() { return g_shot_admin || (FR.started && !FR.fake && FR.cli.is_admin()); }
hubnet::Access fr_access() { return g_shot_access != hubnet::Access::Ok ? g_shot_access : (FR.started && !FR.fake ? FR.cli.access() : hubnet::Access::Ok); }
static const char* g_shot_status = nullptr;   // screenshot aid HUB_SHOT_FRSTATUS=replaced|bad-secret|reconnect: show that status while "disconnected"
bool fr_connected() { if (g_shot_status) return false; return FR.fake || (FR.started && FR.cli.connected()); }
std::string fr_status_text() {
    if (g_shot_status) return !std::strcmp(g_shot_status, "replaced") ? "This identity was replaced by a newer one" : !std::strcmp(g_shot_status, "bad-secret") ? "Identity rejected by server (bad secret)" : "Disconnected (connection lost)";
    return FR.fake ? "Online" : (FR.started ? FR.cli.status_text() : "Offline");
}
std::string fr_my_code() { return FR.fake ? "RH-7KQ2-M9XD" : (FR.started ? FR.cli.my_code() : ""); }
const hubnet::Friend* fr_find(const std::string& uid) {
    for (auto& f : fr_friends()) if (f.uid == uid) return &f;
    return nullptr;
}

/* ---------- small helpers ---------- */
hubui::FriendRow fr_row(const hubnet::Friend& f) {
    hubui::FriendRow r;
    r.uid = f.uid; r.name = f.name; r.game_title = f.status.game_title;
    switch (f.status.state) {
        case hubnet::PresenceState::Online: r.state = hubui::FS_Online; break;
        case hubnet::PresenceState::InLobby: r.state = hubui::FS_InLobby; break;
        case hubnet::PresenceState::InGame: r.state = hubui::FS_InGame; break;
        default: r.state = hubui::FS_Offline; break;
    }
    r.joinable = f.status.joinable && !f.status.lobby_code.empty();
    r.players = f.status.players; r.max_players = f.status.max_players;
    r.updated_ms = f.status.updated;
    r.in_my_room = fr_in_my_room() && !f.status.lobby_code.empty() && f.status.lobby_code == A.code;
    return r;
}
ImU32 fr_state_col(int st) {
    switch (st) {
        case hubui::FS_Online: return ui::GOOD;
        case hubui::FS_InLobby: return ui::WARN;
        case hubui::FS_InGame: return ui::ACCENT;
        default: return ui::TEXT3;
    }
}
ImU32 fr_avatar_col(const std::string& name) {
    static const ImU32 pal[] = {IM_COL32(108, 122, 255, 255), IM_COL32(232, 110, 150, 255), IM_COL32(60, 180, 160, 255),
                                IM_COL32(230, 150, 70, 255), IM_COL32(160, 110, 235, 255), IM_COL32(90, 160, 235, 255)};
    unsigned h = 7;
    for (unsigned char c : name) h = h * 31 + c;
    return pal[h % 6];
}
/* ---- social profile (S1): avatar / favourite game / status line, saved in the synced prefs and sent on presence ---- */
static void fr_cover_frame(ImDrawList* dl, ImVec2 c, float r, const std::string& game_key, ImU32 bg, bool* drawn);
static hub::profile::Profile g_my_prof;
static bool g_my_prof_loaded = false;
hub::profile::Profile fr_my_profile() {
    if (!g_my_prof_loaded) {
        hub::prefs::Prefs p;
        if (hub::prefs::load(hub::saves::vault_dir(), &p)) {
            g_my_prof.avatar = hub::profile::valid_avatar(p.profile.avatar) ? p.profile.avatar : std::string();
            g_my_prof.fav_game = p.profile.fav_game;
            g_my_prof.status = hub::profile::clean_status(p.profile.status);
        }
        if (g_headless && std::getenv("HUB_SHOT_PROFILES") && g_my_prof.empty()) { g_my_prof.avatar = "c:gc"; g_my_prof.status = "Smash night!"; }   // screenshot aid (never sent from a real run)
        g_my_prof_loaded = true;
    }
    return g_my_prof;
}
static void fr_my_profile_save(const hub::profile::Profile& np) {
    g_my_prof = np;
    g_my_prof_loaded = true;
    hub::prefs::Prefs p;
    const std::string root = hub::saves::vault_dir();
    hub::prefs::load(root, &p);
    bool ch = hub::prefs::set_profile_avatar(&p, np.avatar);
    ch |= hub::prefs::set_profile_fav_game(&p, np.fav_game);
    ch |= hub::prefs::set_profile_status(&p, np.status);
    if (ch && hub::prefs::save(root, p) && !g_headless) hub::saves::cloud_account_prefs_changed();
}
hub::profile::Profile fr_profile_of(const std::string& name) {
    if (name == A.st.name) return fr_my_profile();
    hub::profile::Profile pr;
    for (const auto& f : fr_friends()) {
        if (f.name != name) continue;
        if (f.online() && hub::profile::valid_avatar(f.status.prof_avatar)) pr.avatar = f.status.prof_avatar;
        if (f.online()) { pr.fav_game = f.status.prof_game; pr.status = f.status.prof_status; }
        break;
    }
    return pr;
}
/* Pixel console icon (a tiny pad / handheld bitmap in the console's colours) or a cover frame (the game's cover when this PC has it). */
void fr_profile_avatar_disc(ImDrawList* dl, ImVec2 c, float r, const std::string& avatar, ImU32 bg) {
    if (avatar.size() < 3) return;
    if (avatar[0] == 'g') { bool d = false; fr_cover_frame(dl, c, r, avatar.substr(2), bg, &d); if (d) return; dl->AddCircleFilled(c, r, bg, 28); fr_text_c(dl, ui::F.bold, c, ui::TEXT2, "?"); return; }
    struct Sty { const char* id; ImU32 body, det; bool hand; };
    static const Sty sty[] = {
        {"nes", IM_COL32(200, 200, 200, 255), IM_COL32(210, 50, 50, 255), false},   {"snes", IM_COL32(190, 190, 205, 255), IM_COL32(120, 80, 190, 255), false},
        {"n64", IM_COL32(130, 135, 145, 255), IM_COL32(240, 200, 40, 255), false},  {"gc", IM_COL32(110, 90, 210, 255), IM_COL32(240, 240, 240, 255), false},
        {"wii", IM_COL32(242, 244, 248, 255), IM_COL32(64, 190, 238, 255), false},   {"wiiu", IM_COL32(235, 235, 235, 255), IM_COL32(40, 160, 230, 255), false}, {"gb", IM_COL32(185, 185, 165, 255), IM_COL32(170, 40, 110, 255), true},
        {"gbc", IM_COL32(140, 90, 210, 255), IM_COL32(240, 240, 240, 255), true},   {"gba", IM_COL32(80, 80, 215, 255), IM_COL32(240, 240, 240, 255), true},
        {"ds", IM_COL32(200, 200, 205, 255), IM_COL32(60, 60, 70, 255), true},      {"3ds", IM_COL32(215, 60, 60, 255), IM_COL32(245, 245, 245, 255), true},
        {"ps1", IM_COL32(170, 170, 175, 255), IM_COL32(60, 190, 90, 255), false},   {"ps2", IM_COL32(40, 40, 50, 255), IM_COL32(60, 120, 230, 255), false}};
    const Sty* s = &sty[0];
    for (const auto& k : sty) if (avatar.compare(2, std::string::npos, k.id) == 0) { s = &k; break; }
    static const char* const pad[] = {".#########.", "###########", "#d#######d#", "ddd#####d#d", "#d#######d#", "###########", ".##.....##."};
    static const char* const hand[] = {"#######", "#.....#", "#.....#", "#.....#", "#######", "#d###d#", "ddd##d#", "#d####d"};
    dl->AddCircleFilled(c, r, ui::mix(bg, IM_COL32(0, 0, 0, 255), 0.35f), 28);
    const char* const* rows = s->hand ? hand : pad;
    int nr = s->hand ? 8 : 7, nc = s->hand ? 7 : 11;
    float cell = r * (s->hand ? 0.19f : 0.15f);
    ImVec2 o(c.x - nc * cell * 0.5f, c.y - nr * cell * 0.5f);
    for (int y = 0; y < nr; y++) for (int x = 0; x < nc; x++) {
        char ch = rows[y][x];
        if (ch == '.') { if (s->hand && y >= 1 && y <= 3 && x >= 1 && x <= 5) dl->AddRectFilled(o + ImVec2(x * cell, y * cell), o + ImVec2((x + 1) * cell, (y + 1) * cell), IM_COL32(25, 30, 28, 255)); continue; }
        dl->AddRectFilled(o + ImVec2(x * cell, y * cell), o + ImVec2((x + 1) * cell, (y + 1) * cell), ch == 'd' ? s->det : s->body);
    }
}
void fr_avatar(ImDrawList* dl, ImVec2 c, float r, const std::string& name, int state, ImU32 ring) {
    ImU32 col = state == hubui::FS_Offline ? ui::mix(fr_avatar_col(name), ui::PANEL2, 0.6f) : fr_avatar_col(name);
    hub::profile::Profile prof = fr_profile_of(name);
    if (hub::profile::valid_avatar(prof.avatar)) {
        fr_profile_avatar_disc(dl, c, r, prof.avatar, col);
        ImVec2 dc = c + ImVec2(r * 0.72f, r * 0.72f);
        dl->AddCircleFilled(dc, r * 0.34f, ring, 16);
        dl->AddCircleFilled(dc, r * 0.24f, fr_state_col(state), 16);
        return;
    }
    dl->AddCircleFilled(c, r, col, 28);
    std::string in(1, hubnet::username_initial(name));   // first letter/digit, accents folded (names may start with a symbol or an accented letter)
    ImFont* f = ui::F.bold;
    float fs = std::max(f->FontSize, r * 0.95f);
    ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0.f, in.c_str());
    dl->AddText(f, fs, c - ts * 0.5f, IM_COL32_WHITE, in.c_str());
    ImVec2 dc = c + ImVec2(r * 0.72f, r * 0.72f);
    dl->AddCircleFilled(dc, r * 0.34f, ring, 16);
    dl->AddCircleFilled(dc, r * 0.24f, fr_state_col(state), 16);
}
void fr_text_c(ImDrawList* dl, ImFont* f, ImVec2 c, ImU32 col, const char* s) {
    ImVec2 ts = f->CalcTextSizeA(f->FontSize, FLT_MAX, 0.f, s);
    dl->AddText(f, f->FontSize, c - ts * 0.5f, col, s);
}
float fr_tw(ImFont* f, const std::string& s) { return f->CalcTextSizeA(f->FontSize, FLT_MAX, 0.f, s.c_str()).x; }

void fr_icon(ImDrawList* dl, FrIcon k, ImVec2 c, float s, ImU32 col) {
    float t = std::max(1.5f, s * 0.085f);
    switch (k) {
        case FrIcon::Bell: {
            float r = s * 0.30f;
            ImVec2 top = c + ImVec2(0, -s * 0.06f);
            dl->PathClear();
            dl->PathArcTo(top, r, IM_PI, IM_PI * 2.f, 16);
            dl->PathLineTo(c + ImVec2(r, s * 0.22f));
            dl->PathLineTo(c + ImVec2(r + s * 0.1f, s * 0.30f));
            dl->PathLineTo(c + ImVec2(-r - s * 0.1f, s * 0.30f));
            dl->PathLineTo(c + ImVec2(-r, s * 0.22f));
            dl->PathStroke(col, ImDrawFlags_Closed, t);
            dl->AddCircleFilled(c + ImVec2(0, s * 0.42f), s * 0.07f, col, 10);
            dl->AddLine(c + ImVec2(0, -s * 0.40f), c + ImVec2(0, -s * 0.34f), col, t);
            break;
        }
        case FrIcon::People: {
            ImVec2 a = c + ImVec2(-s * 0.12f, 0);
            dl->AddCircle(a + ImVec2(0, -s * 0.16f), s * 0.15f, col, 16, t);
            dl->PathClear();
            dl->PathArcTo(a + ImVec2(0, s * 0.36f), s * 0.28f, IM_PI * 1.08f, IM_PI * 1.92f, 12);
            dl->PathStroke(col, 0, t);
            ImVec2 b = c + ImVec2(s * 0.22f, 0);
            dl->AddCircle(b + ImVec2(0, -s * 0.10f), s * 0.11f, ui::scale_alpha(col, 0.6f), 14, t * 0.9f);
            dl->PathClear();
            dl->PathArcTo(b + ImVec2(0, s * 0.34f), s * 0.2f, IM_PI * 1.15f, IM_PI * 1.85f, 10);
            dl->PathStroke(ui::scale_alpha(col, 0.6f), 0, t * 0.9f);
            break;
        }
        case FrIcon::Chat: {
            ImVec2 p0 = c + ImVec2(-s * 0.36f, -s * 0.28f), p1 = c + ImVec2(s * 0.36f, s * 0.16f);
            dl->AddRect(p0, p1, col, s * 0.12f, 0, t);
            dl->AddLine(ImVec2(p0.x + s * 0.12f, p1.y), ImVec2(p0.x + s * 0.08f, p1.y + s * 0.2f), col, t);
            dl->AddLine(ImVec2(p0.x + s * 0.08f, p1.y + s * 0.2f), ImVec2(p0.x + s * 0.30f, p1.y), col, t);
            break;
        }
        case FrIcon::UserPlus: {
            ImVec2 a = c + ImVec2(-s * 0.1f, 0);
            dl->AddCircle(a + ImVec2(0, -s * 0.16f), s * 0.15f, col, 16, t);
            dl->PathClear();
            dl->PathArcTo(a + ImVec2(0, s * 0.36f), s * 0.28f, IM_PI * 1.08f, IM_PI * 1.92f, 12);
            dl->PathStroke(col, 0, t);
            ImVec2 p = c + ImVec2(s * 0.30f, -s * 0.12f);
            dl->AddLine(p + ImVec2(-s * 0.1f, 0), p + ImVec2(s * 0.1f, 0), col, t);
            dl->AddLine(p + ImVec2(0, -s * 0.1f), p + ImVec2(0, s * 0.1f), col, t);
            break;
        }
        case FrIcon::Copy: {
            dl->AddRect(c + ImVec2(-s * 0.26f, -s * 0.18f), c + ImVec2(s * 0.12f, s * 0.30f), col, s * 0.06f, 0, t);
            dl->AddRect(c + ImVec2(-s * 0.12f, -s * 0.32f), c + ImVec2(s * 0.26f, s * 0.16f), col, s * 0.06f, 0, t);
            break;
        }
        case FrIcon::More:
            for (int i = -1; i <= 1; ++i) dl->AddCircleFilled(c + ImVec2(i * s * 0.22f, 0), s * 0.065f, col, 10);
            break;
        case FrIcon::Cross:
            dl->AddLine(c + ImVec2(-s * 0.2f, -s * 0.2f), c + ImVec2(s * 0.2f, s * 0.2f), col, t);
            dl->AddLine(c + ImVec2(-s * 0.2f, s * 0.2f), c + ImVec2(s * 0.2f, -s * 0.2f), col, t);
            break;
        case FrIcon::Ban:
            dl->AddCircle(c, s * 0.3f, col, 20, t);
            dl->AddLine(c + ImVec2(-s * 0.21f, s * 0.21f), c + ImVec2(s * 0.21f, -s * 0.21f), col, t);
            break;
        case FrIcon::Bracket:
            dl->AddLine(c + ImVec2(-s * 0.32f, -s * 0.22f), c + ImVec2(-s * 0.08f, -s * 0.22f), col, t);
            dl->AddLine(c + ImVec2(-s * 0.32f, s * 0.22f), c + ImVec2(-s * 0.08f, s * 0.22f), col, t);
            dl->AddLine(c + ImVec2(-s * 0.08f, -s * 0.22f), c + ImVec2(-s * 0.08f, s * 0.22f), col, t);
            dl->AddLine(c + ImVec2(-s * 0.08f, 0), c + ImVec2(s * 0.32f, 0), col, t);
            break;
        case FrIcon::Send:
            dl->AddTriangleFilled(c + ImVec2(-s * 0.34f, -s * 0.30f), c + ImVec2(s * 0.38f, 0), c + ImVec2(-s * 0.34f, s * 0.30f), col);
            dl->AddTriangleFilled(c + ImVec2(-s * 0.34f, -s * 0.30f), c + ImVec2(-s * 0.10f, 0), c + ImVec2(-s * 0.34f, s * 0.30f), ui::scale_alpha(IM_COL32_BLACK, 0.25f));
            break;
    }
}

/* Square-ish icon button with optional badge. Returns pressed. */
bool fr_icon_button(const char* id, FrIcon k, float size, bool active, int badge, ImU32 badge_col, const char* tip, ImVec2* rect_max) {
    ImGui::PushID(id);
    bool pressed = ImGui::InvisibleButton("b", ImVec2(size, size), ImGuiButtonFlags_EnableNav);
    bool hov = ImGui::IsItemHovered(), focus = ImGui::IsItemFocused() && ImGui::GetIO().NavVisible;
    float* an = ImGui::GetStateStorage()->GetFloatRef(ImGui::GetItemID(), 0.f);
    ui::anim(*an, (hov || focus) ? 1.f : 0.f, 16.f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p0 = ImGui::GetItemRectMin(), p1 = ImGui::GetItemRectMax();
    float rd = sp(1.5f);
    dl->AddRectFilled(p0, p1, active ? with_alpha(ui::ACCENT, 0.28f) : ui::mix(ui::PANEL, ui::PANEL3, *an), rd);
    dl->AddRect(p0, p1, ui::HAIRLINE, rd, 0, 1.f);
    fr_icon(dl, k, (p0 + p1) * 0.5f, size * 0.52f, active ? ui::mix(ui::ACCENT, ui::HILITE, 0.55f) : ui::mix(ui::TEXT2, ui::HILITE, *an));
    if (badge > 0) {
        char b[8];
        std::snprintf(b, sizeof b, "%d", std::min(badge, 99));
        float bw = std::max(sp(2.f), fr_tw(ui::F.cap, b) + sp(1.f));
        ImVec2 bc(p1.x - sp(0.25f), p0.y + sp(0.25f));
        dl->AddRectFilled(ImVec2(bc.x - bw * 0.7f, bc.y - sp(1.f)), ImVec2(bc.x + bw * 0.3f, bc.y + sp(1.f)), badge_col, sp(1.f));
        fr_text_c(dl, ui::F.cap, ImVec2(bc.x - bw * 0.2f, bc.y), IM_COL32_WHITE, b);
    }
    if (focus) ui::focus_ring(dl, p0, p1, rd);
    if (hov && tip) ImGui::SetTooltip("%s", tip);
    if (rect_max) *rect_max = p1;
    ImGui::PopID();
    return pressed;
}
/* Small text pill button drawn at a given screen position (no layout). */
bool fr_pill_button(const char* id, const char* label, ImVec2 pos, float h, bool primary, bool enabled, float* width_out) {
    float w = fr_tw(ui::F.bold, label) + sp(2.5f);
    if (width_out) *width_out = w;
    ImGui::SetCursorScreenPos(pos);
    ImGui::BeginDisabled(!enabled);
    bool pressed = ImGui::InvisibleButton(id, ImVec2(w, h), ImGuiButtonFlags_EnableNav);
    bool hov = ImGui::IsItemHovered() || (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible);
    const bool pad_focus = ImGui::IsItemFocused() && ImGui::GetIO().NavVisible;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p0 = ImGui::GetItemRectMin(), p1 = ImGui::GetItemRectMax();
    float rd = h * 0.5f;
    if (primary) dl->AddRectFilled(p0, p1, ui::mix(ui::ACCENT, IM_COL32_WHITE, hov ? 0.2f : 0.f), rd);
    else {
        dl->AddRectFilled(p0, p1, ui::mix(ui::PANEL3, ui::HILITE, hov ? 0.1f : 0.f), rd);
        dl->AddRect(p0, p1, ui::HAIRLINE, rd, 0, 1.f);
    }
    fr_text_c(dl, ui::F.bold, (p0 + p1) * 0.5f, enabled ? (primary ? IM_COL32_WHITE : ui::TEXT) : ui::TEXT3, label);
    if (pad_focus) ui::focus_ring(dl, p0, p1, rd);
    ImGui::EndDisabled();
    return pressed;
}

/* Game thumbnail: library/catalog art when we have it, otherwise a coloured tile with initials. */
static ArtRef fr_game_art(const std::string& game_id) {
    ArtRef a;
    const hub::GameEntry* ge = nullptr;
    if (!game_id.empty()) { ge = find_entry(game_id); if (!ge) ge = find_room_entry(game_id); }
    if (ge) a = art_for_entry(*ge);
    else if (const GameInfo* g = game_id.empty() ? nullptr : hub::find_game(game_id)) a = art_for_pick(*g);
    return a;
}
void fr_game_thumb(ImDrawList* dl, const std::string& game_id, const std::string& title, ImVec2 p0, ImVec2 p1, float rad) {
    ArtRef a = fr_game_art(game_id);
    if (a.tex) { ui::draw_art(dl, a.tex, a.w, a.h, p0, p1, rad); return; }
    ImU32 c0, c1;
    game_colors(game_id, &c0, &c1);
    gradient_round_rect(dl, p0, p1, c0, c1, rad);
    std::string in = initials(title);
    if (in.empty()) in = "?";
    fr_text_c(dl, ui::F.bold, (p0 + p1) * 0.5f, IM_COL32_WHITE, in.c_str());
}

static void fr_cover_frame(ImDrawList* dl, ImVec2 c, float r, const std::string& game_key, ImU32 bg, bool* drawn) {
    ArtRef a = fr_game_art(game_key);
    *drawn = false;
    if (!a.tex) return;
    dl->AddRectFilled(c - ImVec2(r, r), c + ImVec2(r, r), bg, r * 0.3f);
    ui::draw_art(dl, a.tex, a.w, a.h, c - ImVec2(r * 0.88f, r * 0.88f), c + ImVec2(r * 0.88f, r * 0.88f), r * 0.2f);
    *drawn = true;
}

std::string fr_time(long long ms) {
    time_t t = (time_t)(ms / 1000);
    tm lt{};
    plat::local_tm(t, &lt);
    char b[16];
    std::snprintf(b, sizeof b, "%02d:%02d", lt.tm_hour, lt.tm_min);
    return b;
}
int fr_day(long long ms) {
    time_t t = (time_t)(ms / 1000);
    tm lt{};
    plat::local_tm(t, &lt);
    return lt.tm_year * 400 + lt.tm_yday;
}
std::string fr_day_label(long long ms) {
    int d = fr_day(ms), today = fr_day(wall_ms());
    if (d == today) return "Today";
    if (d == today - 1) return "Yesterday";
    time_t t = (time_t)(ms / 1000);
    tm lt{};
    plat::local_tm(t, &lt);
    char b[32];
    std::strftime(b, sizeof b, "%b %d", &lt);
    return b;
}

/* ---------- actions ---------- */
hubnet::Invite fr_make_invite() {
    hubnet::Invite inv;
    inv.lobby_code = A.code;
    inv.game_id = A.selected_game;
    if (const hub::GameEntry* g = find_room_entry(A.selected_game)) { inv.game_title = g->title; inv.system = sys_short(*g); }
    else if (const GameInfo* gi = hub::find_game(A.selected_game)) { inv.game_title = gi->title; inv.system = gi->system; }
    inv.expires_at = wall_ms() + 30LL * 60 * 1000;
    return inv;
}
bool fr_in_my_room() { return A.in_room && room_connected(); }
bool fr_send_dm(const std::string& uid, const std::string& text) {
    if (FR.fake || !FR.started || uid.empty() || text.empty()) return false;
    FR.cli.send_message(uid, text);
    return true;
}
bool fr_send_attach_dm(const std::string& uid, const std::string& text, const hubnet::Attach& a) {
    if (uid.empty()) return false;
    if (FR.fake) {
        hubnet::Message m;
        m.id = "fk" + std::to_string(wall_ms()) + uid; m.from = "me"; m.to = uid; m.mine = true; m.text = text; m.at = wall_ms();
        m.has_attach = true; m.attach = a;
        FR.f_conv[uid].push_back(m);
        return true;
    }
    if (!FR.started) { set_toast("Offline. Will send when connected.", false, 4.0); return false; }
    FR.cli.send_message(uid, text, &a, std::string());
    return true;
}
/* Test aid: HUB_SHOT_TRACE=<file> appends one line per friends-panel action, so the click harness can assert what a click did. */
static void fr_trace(const char* what, const std::string& arg = std::string()) {
    static const char* path = g_headless ? std::getenv("HUB_SHOT_TRACE") : nullptr;
    if (!path) return;
    if (FILE* f = std::fopen(path, "a")) { std::fprintf(f, "%s %s\n", what, arg.c_str()); std::fclose(f); }
}
void fr_invite_uids(const std::vector<std::string>& uids) {
    fr_trace("invite", uids.empty() ? "" : uids[0]);
    if (uids.empty() || !fr_in_my_room()) return;
    std::vector<std::string> send = uids;
    {   // never invite past the room's capacity: the friend would only land on "room is full"
        const hub::GameEntry* rg = find_room_entry(A.selected_game);
        int members = (int)room_members().size(), gmax = rg ? max_players_for(*rg) : 4;
        std::string block = hubui::invite_room_block(members, gmax, (int)send.size());
        if (!block.empty()) {
            int left = hubui::invite_room_left(members, gmax);
            set_notice(block, 6.0);
            if (left <= 0) return;
            send.resize((size_t)left);
        }
    }
    if (!FR.fake) FR.cli.send_invite(send, fr_make_invite());
    double now = ImGui::GetTime();
    std::string names;
    for (auto& u : send) {
        FR.invited_at[u] = now;
        if (const hubnet::Friend* f = fr_find(u)) { if (!names.empty()) names += ", "; names += f->name; }
    }
    if (FR.fake) set_toast("Invited " + names + " to room " + A.code + ".");   // live: the server's invite_result reports who was reached
}
/* Notices on the join paths: never a sound or a toast while a game runs (the hard rule); the invite waits in the bell instead. */
static void fr_join_notice(const std::string& text, double secs = 8.0) { if (!game_active()) set_notice(text, secs); }
static bool fr_join_now(const std::string& code, const std::string& game_id, const std::string& title, long long expires_at) {
    if (launch_blocked("fr_join_lobby")) return false;
    if (game_active() || session_active()) return false;   // a game started while the question was open: the invite stays in the bell
    if (hubui::invite_expired(expires_at, wall_ms())) { fr_join_notice("That invite has expired."); return false; }
    if (A.in_room && A.code == code) { A.page = Page::Online; return true; }
    bool owned = game_id.empty() || find_entry(game_id) || find_room_entry(game_id);
    enter_room(false, code);   // leaves any current room, switches to Play Online
    if (A.in_room && A.code == code && !owned) fr_join_notice(hubui::group::missing_game_notice(title), 12.0);
    return true;
}
/* Returns true only when the join went ahead. False: a game runs (invite kept in the bell), we are asking the player to confirm leaving
 * their room, or the code was bad. Callers that resolve a bell entry must do so only on true. `expires_at` = the invite's expiry (0 = none). */
bool fr_join_lobby(const std::string& code, const std::string& game_id, const std::string& title, const std::string& who, long long expires_at) {
    if (launch_blocked("fr_join_lobby")) return false;
    fr_trace("join", code);
    if (!hubnet::valid_room_code(code)) { fr_join_notice("That room code is not valid any more."); return false; }
    const bool game = game_active();       // ANY game, session or full-screen app owns the screen
    const bool session = session_active(); // sessions the hub knows about
    const hubui::group::JoinRoute route = hubui::group::join_route(game, session, hub_has_focus());
    hubnet::Invite inv;
    inv.lobby_code = code; inv.game_id = game_id; inv.game_title = title; inv.expires_at = expires_at;
    const std::string bell_name = who.empty() ? std::string("A friend") : who;
    if (route != hubui::group::JoinRoute::JoinNow) {   // NEVER auto-join or launch after it closes; keep the invite in the bell, joinable by hand
        if (hubui::join_while_running(A.in_room && A.code == code) == hubui::JoinWhileRunning::AlreadyInRoom) {
            fr_join_notice("You are already in that room."); return false;
        }
        group_note_invite("link:" + code, bell_name, inv);
        // a game in front: silent, the bell badge shows it when the hub is next opened. The hub in front: one quiet line, no sound
        if (route == hubui::group::JoinRoute::QuietToast)
            push_toast("Saved in the bell. Join when your game ends.", ui::ACCENT, 5.0);
        return false;
    }
    if (!(A.in_room && A.code == code) && hubui::group::join_needs_confirm(A.in_room, (int)room_members().size(), ::is_host())) {
        if (who.empty()) group_note_invite("link:" + code, bell_name, inv);   // a link has no card: keep a bell entry in case the question expires
        push_toast_action(hubui::group::join_confirm_text(who, ::is_host()), ui::WARN, "Leave and join",
                          [code, game_id, title, who, expires_at]() { if (fr_join_now(code, game_id, title, expires_at) && who.empty()) group_resolve(hubui::group::Kind::Invite, "link:" + code, code); }, 12.0,
                          /*confirm=*/true);   // letting the toast expire is "Stay"; it leaves the room: Y needs the longer look
        return false;
    }
    return fr_join_now(code, game_id, title, expires_at);
}
void fr_open_chat(const std::string& uid) {
    fr_trace("chat", uid);
    FR.chat_uid = uid;
    FR.chat_unread = fr_unread(uid);
    FR.chat_seen = 0;
    fr_mark_read(uid);
    if (!FR.fake && FR.hist_asked.insert(uid).second) FR.cli.request_history(uid);
    A.st.show_friends = true;
}
void fr_toggle_panel() {
    A.st.show_friends = !A.st.show_friends;
    if (A.st.show_friends && A.pad_mode) FR.want_focus = true;
    if (!A.st.show_friends && A.pad_mode) { ImGui::SetWindowFocus("##root"); A.nav_seed = true; A.page_focus_req = true; }
    mark_dirty();
}

void fr_send_text(const std::string& uid, const std::string& text) {
    if (FR.fake) return;
    FR.cli.send_message(uid, text);
}
static hubui::group::HeldNotices FR_HELD;
static hubui::group::FriendToastDedup FR_FRIEND_TOAST;       // one "now friends" toast per person
static std::map<std::string, std::string> FR_ACCEPTING;      // uid -> name of accepts waiting for the server's answer
/* While a game or session runs: no chime, no toast card (held; counted for one quiet summary when play ends). `bell_item` = the item
 * also sits in the bell. `ask`: the ask-to-join card may still show when the hub window itself is in front (never a sound). */
static hubui::group::InHubRoute fr_in_hub_route(bool bell_item, bool ask = false) {
    const hubui::group::InHubRoute r = hubui::group::in_hub_route(game_active(), session_active(), g_headless, hub_has_focus(), ask);
    if (r.hold) FR_HELD.note(bell_item);
    return r;
}
void fr_notify_night(const std::string& night_id, const std::string& who) {   // callers (gamenight_ui) only get here when quiet() is false
    ui_sound::play(ui_sound::Sfx::Notify);
    Notif n;
    n.id = FR.next_id++; n.invite = false; n.night_id = night_id; n.name = who; n.t0 = ImGui::GetTime();
    FR.notifs.push_back(n);
}

void fr_notify(bool invite, const std::string& uid, const std::string& name, const hubnet::Invite& inv) {
    const hubui::group::InHubRoute in_rt = fr_in_hub_route(true);   // invites and friend requests both sit in the bell
    if (in_rt.sound) ui_sound::play(ui_sound::Sfx::Notify);
    for (auto& o : FR.notifs)
        if (!o.done && !o.ask && o.invite == invite && o.uid == uid && (!invite || o.inv.lobby_code == inv.lobby_code)) o.done = true;
    Notif n;
    n.id = FR.next_id++; n.invite = invite; n.uid = uid; n.name = name; n.inv = inv; n.t0 = ImGui::GetTime();
    n.toast = in_rt.toast;   // held while playing: the invite waits in the bell, no stale card after the game
    FR.notifs.push_back(n);
    FR.notifs.erase(std::remove_if(FR.notifs.begin(), FR.notifs.end(), [](const Notif& x) { return x.done; }), FR.notifs.end());
    if (FR.notifs.size() > 30) FR.notifs.erase(FR.notifs.begin());
    if (invite) group_note_invite(uid, name, inv);
    const hubui::group::EventRoute rt = hubui::group::route_event(game_active(), session_active(), A.proc && !A.run.ctl_path.empty(), g_headless);
    if (invite && rt.windows_toast) hubtoast::notify_invite(hubtoast::system_notifier(), A.st.notify_in_game, game_active(), name, inv.game_title, inv.lobby_code);   // opt-in; never while a game or session runs
    /* A game is running: no Windows toast, no flash, no hub window. The invite is in the bell (above); the runner's own OSD tells the player. */
    if (invite && rt.osd) {
        runctl::Command c;
        c.cmd = runctl::Cmd::OsdMsg;
        c.text = (name.empty() ? std::string("A friend") : name) + " invited you. Open RetroHub to join.";
        runctl::send_command_ex(A.run.ctl_path, c);
    }
}
int fr_pending_count() {
    return group_unread();   // the bell badge: unread history entries (requests and invites included)
}
bool fr_panel_shown() { return A.st.show_friends && FR.panel_t > 0.5f; }

std::string fr_error_text(const std::string& r, const std::string& detail) { return hubui::friends_error_text(r, detail); }

/* Presence derived from the hub state. */
hubnet::Status fr_desired_status() {
    hubnet::Status s;
    s.state = hubnet::PresenceState::Online;
    auto fill_game = [&](const std::string& id) {
        const hub::GameEntry* g = find_entry(id);
        if (!g) g = find_room_entry(id);
        if (g) { s.game_id = room_id(*g); s.game_title = g->title; s.system = is_native(*g) ? "n64" : sys_short(*g); }
        else if (const GameInfo* gi = hub::find_game(id)) { s.game_id = gi->id; s.game_title = gi->title; s.system = gi->system; }
    };
    if (A.proc) {
        s.state = hubnet::PresenceState::InGame;
        fill_game(A.run.key);
        if (s.game_title.empty()) s.game_title = A.run.title;
        if (s.system.empty()) s.system = A.run.system_short;
        if (s.game_id == "remix" && !A.run_fighter.empty() && A.run.online) s.game_title += " as " + A.run_fighter;   // "Playing Smash Remix as Falco"
        if (A.in_room && room_connected()) {   // launched from a room: keep it visible so friends can join the next match
            s.lobby_code = A.code;
            s.players = (int)room_members().size();
            const hub::GameEntry* rg = find_room_entry(A.selected_game);
            s.max_players = rg ? max_players_for(*rg) : 4;
            s.joinable = hubui::lobby_joinable(s.players, s.max_players, false);
        }
        return s;
    }
    if (A.in_room && room_connected()) {
        s.state = hubnet::PresenceState::InLobby;
        s.lobby_code = A.code;
        if (!A.selected_game.empty()) fill_game(A.selected_game);
        const hub::GameEntry* rg = find_room_entry(A.selected_game);
        s.players = (int)room_members().size();
        s.max_players = rg ? max_players_for(*rg) : 4;
        s.joinable = hubui::lobby_joinable(s.players, s.max_players, false);
    }
    return s;
}
void fr_update_presence() {
    hubnet::Status s = fr_desired_status();
    {   const hub::profile::Profile mp = fr_my_profile();   // tiny public profile rides on the presence status
        s.prof_avatar = mp.avatar; s.prof_game = mp.fav_game; s.prof_status = mp.status; }
    const hubnet::Status& o = FR.last_status;
    bool same = FR.status_sent && s.prof_avatar == o.prof_avatar && s.prof_game == o.prof_game && s.prof_status == o.prof_status && s.state == o.state && s.game_id == o.game_id && s.game_title == o.game_title && s.system == o.system &&
                s.lobby_code == o.lobby_code && s.joinable == o.joinable && s.players == o.players && s.max_players == o.max_players;
    if (same) return;
    FR.last_status = s;
    FR.status_sent = true;
    FR.cli.set_status(s);
}

/* ---- friends' play time ---- */
static std::vector<hubnet::PlayGame> fr_my_playtime() {
    std::vector<hubnet::PlayGame> v;
    for (const auto& e : A.lib) {
        int m = hubnet::playtime_minutes(hub::game_state(e.key).play_seconds);
        if (m >= 1) v.push_back({e.key, e.title, m});
    }
    return v;
}
void fr_playtime_session_ended() {
    if (FR.fake || !FR.started || (g_headless && !shot_net())) return;
    if (A.st.share_playtime) FR.cli.send_playtime(fr_my_playtime(), true);
}
void fr_set_share_playtime(bool on) {
    if (FR.fake || !FR.started || (g_headless && !shot_net())) return;
    FR.cli.send_playtime(on ? fr_my_playtime() : std::vector<hubnet::PlayGame>(), on);
}
static const std::map<std::string, std::vector<hubui::PlaytimeEntry>>& fr_pt_entries() {
    const auto& src = FR.fake ? FR.f_pt : FR.cli.friend_playtime();
    int ver = FR.fake ? 1 : FR.cli.playtime_version();
    if (ver != FR.pt_cache_ver) {
        FR.pt_cache.clear();
        for (const auto& kv : src) for (const auto& g : kv.second) FR.pt_cache[kv.first].push_back({g.key, g.title, g.minutes});
        FR.pt_cache_ver = ver;
    }
    return FR.pt_cache;
}
std::string fr_playtime_line(const std::string& game_key) {
    if (!FR.fake && FR.started) {
        long long now = wall_ms();
        if (FR.pt_asked_ms == 0 || now - FR.pt_asked_ms > 10 * 60 * 1000LL) { FR.pt_asked_ms = now; FR.cli.request_playtime(); }
    }
    std::map<std::string, std::string> names;
    for (const auto& f : fr_friends()) names[f.uid] = f.name;
    return hubui::friends_playtime_line(fr_pt_entries(), names, game_key);
}
std::string fr_top_games_text(const std::string& uid) {
    auto it = fr_pt_entries().find(uid);
    return it == fr_pt_entries().end() ? std::string() : hubui::friend_top_games_text(it->second);
}

void fr_set_auto_friend(bool on) { if (!FR.fake) FR.cli.set_auto_friend(on); }

/* "Notify me when they come online" (per friend, off by default): the list lives in Settings::watch_online; the client sends it to the
 * server, which pings only the friends on it. */
static void fr_apply_watch() {
    if (!FR.fake && FR.started) FR.cli.set_watch_online(hubui::group::watch_split(A.st.watch_online));
}
static void fr_toggle_watch(const hubnet::Friend& f) {
    std::vector<std::string> keep;
    for (const auto& x : fr_friends()) keep.push_back(x.uid);
    const bool on = !hubui::group::watch_has(A.st.watch_online, f.uid);
    if (!hubui::group::watch_set(&A.st.watch_online, f.uid, on, &keep)) {
        set_toast("You can watch up to " + std::to_string(hubui::group::kWatchMax) + " friends. Turn one off first.", true, 4.0);
        return;
    }
    mark_dirty();
    fr_apply_watch();
    set_toast(on ? "You'll be told when " + f.name + " comes online." : "Online alerts for " + f.name + " are off.", true, 3.0);
}
/* The server says a watched friend just came online: a bell entry and an in-hub toast; the opt-in Windows toast only when nothing runs. */
static void fr_friend_online(const std::string& uid, const std::string& name) {
    if (!hubui::group::online_alert_wanted(A.st.notify_online)) return;   // its own switch: nothing at all
    const hubnet::Friend* f = fr_find(uid);
    const std::string who = !name.empty() ? name : (f ? f->name : std::string());
    group_note(hubui::group::Kind::FriendOnline, uid, who, "", "", "", "", 0);
    if (fr_in_hub_route(true).toast) push_toast((who.empty() ? std::string("A friend") : who) + " came online", ui::ACCENT, 5.0);
    /* While a game or session runs "came online" goes to the bell only (above); otherwise the opt-in Windows toast (as before). */
    if (hubui::group::route_event(game_active(), session_active(), false, g_headless).windows_toast) hubtoast::notify_online(hubtoast::system_notifier(), A.st.notify_in_game, game_active(), who);
}
std::string fr_lobby_ident_msg(bool nopair) {
    if (FR.fake || !FR.started || FR.cli.my_uid().empty() || FR.cli.my_secret().empty()) return "";
    return hubui::lobby_ident_json(FR.cli.my_uid(), FR.cli.my_secret(), nopair);
}

/* Proof of the account for the game-room sockets (net/ident_env.h): the hub's own forwarders get it in-process, our runners through the inherited
 * environment, set only around their CreateProcess. Never on a command line, never logged, bound to our server_url(). */
void fr_ident_env(bool on) {
#if RH_WIN
    if (!on) { SetEnvironmentVariableW(L"RETROHUB_IDENT", nullptr); return; }
    if (FR.fake || !FR.started || FR.cli.my_uid().empty() || FR.cli.my_secret().empty()) return;
    SetEnvironmentVariableW(L"RETROHUB_IDENT", winutil::to_wide(hubnet::ident_env_value(server_url(), FR.cli.my_uid(), FR.cli.my_secret())).c_str());
#else
    if (!on) { unsetenv("RETROHUB_IDENT"); return; }
    if (FR.fake || !FR.started || FR.cli.my_uid().empty() || FR.cli.my_secret().empty()) return;
    plat::set_env("RETROHUB_IDENT", hubnet::ident_env_value(server_url(), FR.cli.my_uid(), FR.cli.my_secret()).c_str());
#endif
}
static void fr_publish_process_ident() {
    static std::string last_uid, last_secret;
    const bool have = FR.started && !FR.fake;
    const std::string uid = have ? FR.cli.my_uid() : std::string(), secret = have ? FR.cli.my_secret() : std::string();
    if (uid == last_uid && secret == last_secret) return;
    last_uid = uid; last_secret = secret;
    hubnet::set_process_ident(server_url(), uid, secret);
}

void fr_start() {
    hub::attach::set_account_provider([]() {   // where DM attachments go: the same Worker and account as the friends socket
        hub::attach::Account a;
        if (FR.fake || !FR.started) return a;
        a.base_url = hub::attach::http_base_from_server(g_headless ? server_url() : std::string(hubnet::default_server()));
        a.user_id = FR.cli.my_uid();
        a.secret = FR.cli.my_secret();
        return a;
    });
    if ((g_headless && !shot_net()) || FR.fake) return;
    FR.cli.set_paths(hub::data_dir(), hub::saves::vault_dir());
    FR.cli.set_auto_friend(A.st.auto_friend);
    /* Headless QA with HUB_SHOT_NET talks to the LOCAL worker only: pass it explicitly (start("") would mean the production default) and
     * refuse anything that is not loopback, whatever server_url() says. */
    if (g_headless) {
        const std::string srv = server_url();
        if (!shot_net() || hubnet::is_production_server(srv)) return;
        FR.started = FR.cli.start(srv, A.st.name);
        FR.last_name = A.st.name;
        fr_apply_watch();
        return;
    }
    FR.started = FR.cli.start("", A.st.name);
    FR.last_name = A.st.name;
    fr_apply_watch();
}

/* After a save sync/import: a vault identity older than ours is the user's original account; adopt it. */
void fr_adopt_identity_after_vault_change() {
    if ((g_headless && !shot_net()) || FR.fake) return;
    if (FR.started) { FR.cli.adopt_vault_identity_if_older(); cloud_account_changed(); return; }   // toast comes from the IdentityAdopted event
    hubnet::Identity id;
    if (hubnet::identity_adopt_vault_if_older(hub::data_dir(), hub::saves::vault_dir(), &id)) {
        cloud_account_changed();
        set_toast("Signed in as " + hubnet::friend_code(id.user_id) + " (your account from your other PC)");
    }
}

void fr_tick() {
    { const std::string sum = FR_HELD.tick(!g_headless && (game_active() || session_active()), hub_has_focus()); if (!sum.empty()) push_toast(sum, ui::ACCENT, 6.0); }   // one quiet summary (only once the hub is in front), no chime
    hubui::attach_send_tick();
    if (FR.fake) { gn_tick(); return; }
    if (!FR.started) return;
    FR.cli.update();
    fr_publish_process_ident();
    { static bool was_conn = false; const bool now_conn = FR.cli.connected(); if (now_conn && !was_conn) hub::saves::cloud_network_back(); was_conn = now_conn; }   // wake a parked cloud pass
    hubnet::Event e;
    while (FR.cli.poll_event(&e)) {
        switch (e.kind) {
            case hubnet::Event::RequestReceived: fr_notify(false, e.uid, e.name, hubnet::Invite()); break;
            case hubnet::Event::RequestResolved:
                if (e.text == "accepted" && FR_FRIEND_TOAST.allow(e.uid, wall_ms())) set_toast((e.name.empty() ? std::string("Your request") : e.name) + " accepted your friend request.");
                break;
            case hubnet::Event::UsernameChecked: case hubnet::Event::UsernameResult: case hubnet::Event::UsernameChanged: un_on_event(e); break;
            case hubnet::Event::IdentityAdopted:
                cloud_account_changed();
                set_toast("Signed in as " + e.text + " (your account from your other PC)");
                break;
            case hubnet::Event::FriendAdded:
                FR_ACCEPTING.erase(e.uid);
                if (FR_FRIEND_TOAST.allow(e.uid, wall_ms())) set_toast(e.automatic ? hubui::auto_friend_text(e.name) : e.name + " is now your friend.");   // the same person is told once
                break;
            case hubnet::Event::MessageReceived:
                if (!e.msg.card.empty()) hubui::challenge_on_message(e.msg);
                if (e.msg.card.empty() && !e.msg.has_attach && gn_on_message(e.uid, e.name, e.text)) { if (fr_panel_shown() && FR.chat_uid == e.uid) fr_mark_read(e.uid); break; }
                {
                    std::string shown = e.text;
                    if (e.msg.has_attach) shown = e.msg.attach.kind == "shot" ? "sent you a picture" : e.msg.attach.kind == "patch" ? "sent you a ROM hack" : "sent you a file";
                    else if (!e.msg.card.empty() && e.text.empty()) shown = "sent you a challenge";
                    qm_chat_incoming(true, e.uid, e.name, shown);
                    if (fr_panel_shown() && FR.chat_uid == e.uid) fr_mark_read(e.uid);
                    else if (const hubui::group::InHubRoute rt = fr_in_hub_route(false); rt.toast) { if (rt.sound) ui_sound::play(ui_sound::Sfx::Notify); push_toast(e.name + ": " + (shown.size() > 80 ? shown.substr(0, 77) + "..." : shown), ui::ACCENT, 5.0); }
                }
                break;
            case hubnet::Event::ReactionReceived:
                if (hub::profile::valid_reaction(e.msg.emoji) && !e.msg.target.empty() && e.msg.target.size() <= 64 && fr_find(e.uid))
                    FR.reacts[e.uid + "|" + e.msg.target].set(e.uid, e.msg.emoji, e.msg.on);
                break;
            case hubnet::Event::AdminResult: set_toast(e.text, e.ok, 6.0); admin_ui_poke(); break;
            case hubnet::Event::InviteRedeemed: lockout_invite_result(e.ok, e.text); break;
            case hubnet::Event::AdminJoinWaiting: admin_note_waiting(e.uid, e.name, e.text, e.msg.at); break;
            case hubnet::Event::AdminInviteUsed: admin_note_invite_used(e.uid, e.name, e.text); break;
            case hubnet::Event::Queued: set_toast("Saved. Will send when you're back online.", true, 4.0); break;
            case hubnet::Event::SendFailed: set_toast(e.text.empty() ? std::string("That could not be sent.") : e.text, false, 7.0); break;
            case hubnet::Event::AskReceived: fr_notify_ask(e.uid, e.name, e.invite, e.msg.ask_host); break;
            case hubnet::Event::WatchedOnline: fr_friend_online(e.uid, e.name); break;
            case hubnet::Event::AskResult:
                if (!e.ok) {
                    const hubnet::Friend* af = fr_find(e.uid);
                    std::string nm = af ? af->name : std::string("that friend");
                    if (e.text == "rate-limited") push_toast(hubui::ask_limited_text(nm, FR.ask_lim.wait_ms(e.uid, wall_ms())), ui::WARN, 6.0);
                    else push_toast("Could not ask " + nm + " to join.", ui::WARN, 6.0);
                }
                break;
            case hubnet::Event::InviteReceived:
                if (!hubui::invite_expired(e.invite.expires_at, wall_ms())) fr_notify(true, e.uid, e.name, e.invite);
                break;
            case hubnet::Event::Error:
                if (e.name == "invite" || e.name == "ask") break;   // reported per target by InviteResult / AskResult
                if (e.name == "accept") {   // the accept we showed "now friends" for was refused: say so, and put the request back in the bell to retry
                    auto it = FR_ACCEPTING.find(e.detail);
                    if (it == FR_ACCEPTING.end() && FR_ACCEPTING.size() == 1) it = FR_ACCEPTING.begin();   // the error did not name the person
                    if (it != FR_ACCEPTING.end() && fr_error_text(e.text, e.detail).empty()) {   // internal failure: nothing else will tell the player, and a retry can work
                        push_toast("Could not accept the request. Try again.", ui::WARN, 6.0);
                        group_note(hubui::group::Kind::FriendRequest, it->first, it->second, "", "", "", "", 0);
                        FR_ACCEPTING.erase(it);
                    }
                }
                { std::string t = fr_error_text(e.text, e.detail); if (!t.empty()) push_toast(t, ui::WARN, 6.0); }
                break;
            case hubnet::Event::InviteResult: {
                std::vector<std::string> okn, badn;
                for (auto& u : e.ok_uids) if (const hubnet::Friend* f = fr_find(u)) okn.push_back(f->name);
                for (auto& u : e.failed_uids) { FR.invited_at.erase(u); if (const hubnet::Friend* f = fr_find(u)) badn.push_back(f->name); }
                std::string t = hubui::invite_result_text(okn, badn, e.failed_reasons.empty() ? std::string() : e.failed_reasons[0], A.code);
                if (!t.empty()) set_toast(t);
                break;
            }
            default: break;
        }
    }
    fr_update_presence();
    un_tick();
    gn_tick();
}

/* ---------- blocked people (Settings > Online > Friends) ----------
 * The server keeps only uids of people you blocked; the client remembers the name you saw when you blocked them. */
static std::vector<std::pair<std::string, std::string>> g_fake_blocked;   // screenshots only (uid, name)
void fr_blocked_section() {
    std::vector<std::pair<std::string, std::string>> rows;
    if (FR.fake) rows = g_fake_blocked;
    else if (FR.started) for (const std::string& u : FR.cli.blocked()) rows.push_back({u, FR.cli.blocked_name(u)});
    ImGui::Dummy(ImVec2(0, sp(0.5f)));
    settings_label("Blocked people", "People you blocked can't send you requests or messages. Unblocking does not make you friends again.");
    if (rows.empty()) { ImGui::TextDisabled("Nobody is blocked."); return; }
    std::string unblock_uid;
    for (const auto& r : rows) {
        ImGui::PushID(r.first.c_str());
        std::string label = r.second.empty() ? hubnet::friend_code(r.first) : r.second;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label.c_str());
        ImGui::SameLine(0, sp(2.f));
        if (button("Unblock", ImVec2(0, 0), false, fr_connected() || FR.fake)) unblock_uid = r.first;
        ImGui::PopID();
    }
    if (!fr_connected() && !FR.fake) ImGui::TextDisabled("Unblock needs a connection. RetroHub will keep trying.");
    if (!unblock_uid.empty()) {
        if (FR.fake) g_fake_blocked.erase(std::remove_if(g_fake_blocked.begin(), g_fake_blocked.end(), [&](const auto& x) { return x.first == unblock_uid; }), g_fake_blocked.end());
        else FR.cli.unblock(unblock_uid);
        set_toast("Unblocked. They can contact you again.", true, 4.0);
    }
}

/* ---------- fake data for screenshots ---------- */
void fr_fake_init() {
    FR.fake = true;
    g_shot_status = std::getenv("HUB_SHOT_FRSTATUS");
    if (std::getenv("HUB_SHOT_BLOCKED")) g_fake_blocked = {{"blkuid1", "Rowan"}, {"blkuid2", "SpamBot9000"}, {"abcdefghjkmnpqrstuvwxyz234", ""}};
    group_fake_seed();
    long long now = wall_ms();
    auto mk = [&](const char* uid, const char* name, hubnet::PresenceState st, const char* gid, const char* gt, const char* sys, const char* lobby,
                  bool joinable, int pl, int mx, long long upd) {
        hubnet::Friend f;
        f.uid = uid; f.name = name; f.code = std::string("RH-") + "AB2C-D" + uid[0] + "FG";
        f.status.state = st; f.status.game_id = gid; f.status.game_title = gt; f.status.system = sys; f.status.lobby_code = lobby;
        f.status.joinable = joinable; f.status.players = pl; f.status.max_players = mx; f.status.updated = upd;
        FR.f_friends.push_back(f);
    };
    using PS = hubnet::PresenceState;
    mk("miauid", "Mia", PS::InLobby, "mk64", "Mario Kart 64", "n64", "K7M2QX", true, 2, 4, now - 4 * 60000);
    mk("jakuid", "Jake", PS::InGame, "smash64", "Smash Classic", "n64", "QW8R2T", true, 2, 4, now - 12 * 60000);
    mk("kaiuid", "Kai", PS::InGame, "mk64", "Mario Kart 64", "n64", "", false, 0, 0, now - 25 * 60000);
    mk("lunuid", "Luna", PS::Online, "", "", "", "", false, 0, 0, now);
    mk("devuid", "Dev", PS::InLobby, "mp2", "Mario Party 2", "n64", "ABC234", false, 4, 4, now - 70 * 60000);
    mk("samuid", "Sam", PS::Offline, "", "", "", "", false, 0, 0, now - 3 * 3600 * 1000LL);
    mk("priuid", "Priya", PS::Offline, "", "", "", "", false, 0, 0, now - 2 * 86400 * 1000LL);
    if (std::getenv("HUB_SHOT_DROPIN")) {   // screenshot aid: a friend in a running 3/4 NES party game (first online catalog NES game) -> "Join game" next to "Watch"
        for (const auto& c : hub::catalog())
            if (c.system == "nes" && c.online) { mk("rilyuid", "Riley", PS::InGame, c.id.c_str(), c.title.c_str(), "nes", "R1LY22", false, 3, 4, now - 6 * 60000); break; }
    }
    if (std::getenv("HUB_SHOT_PROFILES")) {   // screenshot aid: profiles on the fake friends + room members, reactions on the fake chat
        auto prof = [&](const char* uid, const char* av, const char* st) { for (auto& f : FR.f_friends) if (f.uid == uid) { f.status.prof_avatar = av; f.status.prof_status = st; } };
        prof("miauid", "c:n64", "grinding Melee"); prof("jakuid", "g:mk64", "one more race"); prof("lunuid", "c:gba", "Metroid time");
        prof("kaiuid", "c:ps2", "afk"); prof("devuid", "c:snes", "party host");
        A.room_prof[1] = {"c:n64", "", "grinding Melee"}; A.room_prof[2] = {"c:snes", "", "one more race"};
        FR.reacts["miauid|" + fr_line_key("miauid", "yo! wanna race tonight?")].set("miauid", "fire", true);
        FR.reacts["miauid|" + fr_line_key("miauid", "yo! wanna race tonight?")].set("me", "heart", true);
        FR.reacts["miauid|" + fr_line_key("me", "sure, give me 10 min")].set("miauid", "gg", true);
        A.chat.push_back({"Mia", "gg, ready when you are", 1, 1, {{"You", "heart"}, {"Jake", "lol"}}});
        A.chat.push_back({"Jake", "one more race?", 2, 1, {}});
        if (std::getenv("HUB_SHOT_PROF_EDIT")) FR.open_prof = true;
    }
    fg_fake_libs();
    if (std::getenv("HUB_SHOT_LONGNAMES")) {   // screenshot aid: names / status lines / unread counts at their longest
        for (auto& f : FR.f_friends) {
            if (f.uid == "miauid") { f.name = "Maximilianus Prime42"; f.status.prof_status = "grinding Melee ranked until sunrise today"; }
            if (f.uid == "jakuid") f.name = "Jacqueline-Annabelle";
            if (f.uid == "priuid") f.name = "Priyanka Venkataraman";
        }
        A.st.name = "Wolfgang Amadeus 99";
    }
    if (const char* hv = std::getenv("HUB_SHOT_VIEW")) fr_view_profile(std::strcmp(hv, "me") == 0 ? std::string() : std::string(hv));   // screenshot aid: open a friend's profile (uid) or mine ("me")
    FR.f_pt["miauid"] = {{"fake:0", "Smash Classic", 14 * 60 + 20}, {"n64:mk64", "Mario Kart 64", 9 * 60}, {"gc_tp", "The Legend of Zelda: Twilight Princess (GameCube", 588}, {"gba:mf", "Metroid Fusion", 95}, {"gc_mg", "Mario Golf: Toadstool Tour (GameCube)", 200}};
    FR.f_pt["jakuid"] = {{"fake:0", "Smash Classic", 3 * 60}, {"n64:mp2", "Mario Party 2", 40}};
    FR.f_pt["kaiuid"] = {{"fake:0", "Smash Classic", 45}};
    FR.f_pt["devuid"] = {{"fake:0", "Smash Classic", 22 * 60}};
    hubnet::Request r;
    r.uid = "oliuid"; r.name = "Oliver"; r.code = "RH-QW3E-RT4Y"; r.at = now;
    FR.f_in.push_back(r);
    hubnet::Request o;
    o.uid = "rinuid"; o.name = "Rin"; o.code = "RH-ZX5C-VB6N"; o.at = now;
    FR.f_out.push_back(o);
    if (std::getenv("HUB_SHOT_FAKE_NIGHT")) gn_fake_seed();
    if (std::getenv("HUB_SHOT_PLAN_NIGHT")) {   // screenshot aid: Mia's chat with the "Plan a session" dialog open (needs HUB_SHOT_FRIENDS)
        void gn_plan_open_shot(const std::string& uid);   // gamenight_ui.cpp
        fr_open_chat("miauid");
        gn_plan_open_shot("miauid");
    }
    if (const char* cf = std::getenv("HUB_SHOT_FRCONF")) {   // screenshot aid: the remove / block question for Mia (needs HUB_SHOT_FRIENDS); nothing is sent
        for (const hubnet::Friend& f : FR.f_friends) if (f.uid == "miauid") { fr_confirm(std::strcmp(cf, "block") == 0 ? "block" : "remove", f); break; }
    }
    if (std::getenv("HUB_SHOT_FAKE_DUPES")) {   // screenshot aid: the same people repeated in every way; the panel must still show each once
        mk("oldkai", "Kai", PS::Offline, "", "", "", "", false, 0, 0, now - 20 * 86400 * 1000LL);   // Kai's old identity (never retired), same name
        mk("miauid", "Mia", PS::Offline, "", "", "", "", false, 0, 0, now - 86400 * 1000LL);   // second row, same uid
        mk("jakuid", "Jake", PS::Online, "", "", "", "", false, 0, 0, now - 5000);
        mk("oliuid", "Oliver", PS::Online, "", "", "", "", false, 0, 0, now);                  // friend AND incoming request below
        hubnet::Request d1 = FR.f_in[0];
        FR.f_in.push_back(d1);                                                                 // duplicate incoming
        hubnet::Request d2 = FR.f_out[0]; d2.uid = "oliuid"; d2.name = "Oliver";
        FR.f_out.push_back(d2);                                                                // outgoing to a friend
        hubnet::Request d3 = FR.f_in[0]; d3.uid = "rinuid"; d3.name = "Rin";
        FR.f_in.push_back(d3);                                                                 // Rin incoming AND outgoing
    }
    auto msg = [&](const char* from, bool mine, const char* text, long long at) {
        hubnet::Message m;
        m.id = std::to_string(at); m.from = mine ? "me" : from; m.to = mine ? from : "me"; m.mine = mine; m.text = text; m.at = at;
        FR.f_conv["miauid"].push_back(m);
    };
    msg("miauid", false, "yo! wanna race tonight?", now - 26 * 3600 * 1000LL);
    msg("miauid", true, "sure, give me 10 min", now - 26 * 3600 * 1000LL + 60000);
    msg("miauid", false, "I just opened a room, hop in when you're ready", now - 4 * 60000);
    hubnet::Message im;
    im.id = "inv1"; im.from = "miauid"; im.to = "me"; im.invite = true; im.at = now - 3 * 60000;
    im.inv.lobby_code = "K7M2QX"; im.inv.game_id = "mk64"; im.inv.game_title = "Mario Kart 64"; im.inv.system = "n64"; im.inv.expires_at = now + 27 * 60000;
    FR.f_conv["miauid"].push_back(im);
    msg("miauid", false, "bring the good controller", now - 60000);
    if (std::getenv("HUB_SHOT_FAKE_ATTACH")) {   // screenshot aid: attachment lines in Mia's chat (picture, hack, expired, error, queued)
        namespace fsx = std::filesystem;
        std::error_code fec;
        fsx::create_directories(fsx::temp_directory_path() / "rh_fake_attach", fec);
        if (SDL_Surface* sf = SDL_CreateRGBSurfaceWithFormat(0, 320, 180, 32, SDL_PIXELFORMAT_ARGB8888)) {
            for (int y = 0; y < 180; ++y) for (int x = 0; x < 320; ++x)
                ((Uint32*)((Uint8*)sf->pixels + y * sf->pitch))[x] = 0xFF000000u | ((Uint32)(40 + y / 2) << 16) | ((Uint32)(70 + x / 4) << 8) | (Uint32)(180 - y / 3);
            SDL_SaveBMP(sf, (fsx::temp_directory_path() / "rh_fake_attach" / "fakeshot.bmp").u8string().c_str());
            SDL_FreeSurface(sf);
        }
        auto am = [&](const char* id, const char* name, const char* kind, long long size, long long exp, bool mine, const char* text, long long at) {
            hubnet::Message m;
            m.id = std::string("a-") + id; m.from = mine ? "me" : "miauid"; m.to = mine ? "miauid" : "me"; m.mine = mine; m.text = text; m.at = at;
            m.has_attach = true; m.attach.id = id; m.attach.name = name; m.attach.kind = kind; m.attach.size = size; m.attach.expires = exp;
            FR.f_conv["miauid"].push_back(m);
        };
        am("fakeshot", "Mario Kart 64 2026-10-30.png", "shot", 412000, now + 6 * 86400 * 1000LL, false, "look at this", now - 50000);
        am("fakepatch", "Super Mario 64 Star Road.bps", "patch", 3200000, now + 6 * 86400 * 1000LL, false, "try this hack", now - 45000);
        am("fakeold", "old picture.png", "shot", 380000, now - 3600 * 1000LL, false, "", now - 40000);
        am("fakeerr", "big hack.ips", "patch", 5100000, now + 86400 * 1000LL, false, "", now - 35000);
        am("fakemine", "Kart finish.png", "shot", 295000, now + 7 * 86400 * 1000LL, true, "Sent a screenshot", now - 20000);
        hubnet::Message q;
        q.id = "q-1"; q.from = "me"; q.to = "miauid"; q.mine = true; q.text = "see you there!"; q.at = now - 10000;
        FR.f_conv["miauid"].push_back(q);
        g_fake_queued.insert(q.id);
    }
    FR.f_unread["miauid"] = 2;
    FR.f_unread["jakuid"] = 0;
    if (std::getenv("HUB_SHOT_LONGNAMES")) { FR.f_unread["miauid"] = 14; FR.f_unread["jakuid"] = 3; FR.f_unread["lunuid"] = 120; }
    hubnet::Invite inv = im.inv;
    fr_notify(true, "miauid", "Mia", inv);
    if (std::getenv("HUB_SHOT_FAKE_ASK")) {   // screenshot aid: a friend asks to join our game
        hubnet::Invite g;
        g.game_id = "smash64"; g.game_title = "Smash Classic"; g.system = "n64";
        fr_notify_ask("kaiuid", "Kai", g);
    }
}

/* ============================ drawing ============================ */

float fr_panel_w(float disp_w) { return std::min(sp(37.5f), disp_w * 0.92f); }
void fr_anim_panel() {
    float target = A.st.show_friends ? 1.f : 0.f;
    if (FR.panel_t < 0) FR.panel_t = target;
    ui::anim(FR.panel_t, target, 16.f);
    if (std::fabs(FR.panel_t - target) < 0.002f) FR.panel_t = target;
}

/* ---- invite / request cards (toast + bell list) ---- */
float fr_invite_card_h() { return sp(1.75f) * 2 + sp(8.f) + sp(1.f) + sp(3.5f); }
/* The card's height for this invite at width w: its text (a title of up to two lines, the room line, "You don't have ... yet") never runs
 * into the Join / Dismiss row, whatever the UI size. */
static float fr_invite_card_h(const Notif& n, float w) {
    const float pad = sp(1.75f), tw = w - pad * 2.f - sp(8.f) - sp(1.5f);
    const std::string game = n.inv.game_title.empty() ? "a game" : n.inv.game_title;
    const size_t lines = ui::wrap_lines(ui::F.bold, ui::F.bold->FontSize, n.name + " invited you to play " + game, std::max(1.f, tw), 2).size();
    const bool owned = n.inv.game_id.empty() || find_entry(n.inv.game_id) || find_room_entry(n.inv.game_id);
    const float text_h = (float)lines * ui::F.bold->FontSize * 1.2f + sp(0.25f) + ui::F.cap->FontSize + (owned ? 0.f : ui::F.cap->FontSize * 1.25f);
    return pad * 2.f + std::max(sp(8.f), text_h) + sp(1.f) + sp(3.5f);
}
/* Returns 1 = Join, 2 = Dismiss. frac >= 0 draws the remaining-time bar. */
int fr_invite_card(const Notif& n, float w, float frac, bool shadow) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    float pad = sp(1.75f), h = fr_invite_card_h(n, w);
    ImVec2 p1(p0.x + w, p0.y + h);
    long long now = wall_ms();
    bool expired = hubui::invite_expired(n.inv.expires_at, now);
    if (shadow) ui::shadow(dl, p0, p1, sp(2.f), 1.f, sp(0.5f));
    dl->AddRectFilled(p0, p1, ui::PANEL2, sp(2.f));
    dl->AddRect(p0, p1, with_alpha(ui::ACCENT, 0.45f), sp(2.f), 0, 1.f);
    ImVec2 t0 = p0 + ImVec2(pad, pad), t1 = t0 + ImVec2(sp(8.f), sp(8.f));
    fr_game_thumb(dl, n.inv.game_id, n.inv.game_title, t0, t1, sp(1.f));
    float tx = t1.x + sp(1.5f), tw = p1.x - pad - tx;
    std::string game = n.inv.game_title.empty() ? "a game" : n.inv.game_title;
    auto lines = ui::wrap_lines(ui::F.bold, ui::F.bold->FontSize, n.name + " invited you to play " + game, tw, 2);
    float y = t0.y;
    for (auto& l : lines) { dl->AddText(ui::F.bold, ui::F.bold->FontSize, ImVec2(tx, y), ui::TEXT, l.c_str()); y += ui::F.bold->FontSize * 1.2f; }
    std::string sub = "Room " + n.inv.lobby_code;
    int left = hubui::invite_seconds_left(n.inv.expires_at, now);
    sub += expired ? ", expired" : ", " + (left >= 120 ? std::to_string(left / 60) + " min left" : std::to_string(left) + "s left");
    dl->AddText(ui::F.cap, ui::F.cap->FontSize, ImVec2(tx, y + sp(0.25f)), expired ? ui::BAD : ui::TEXT2, ui::ellipsize(ui::F.cap, ui::F.cap->FontSize, sub, tw).c_str());
    bool owned = n.inv.game_id.empty() || find_entry(n.inv.game_id) || find_room_entry(n.inv.game_id);
    if (!owned) dl->AddText(ui::F.cap, ui::F.cap->FontSize, ImVec2(tx, y + sp(0.25f) + ui::F.cap->FontSize * 1.25f), ui::WARN,
                            ui::ellipsize(ui::F.cap, ui::F.cap->FontSize, "You don't have " + game + " yet", tw).c_str());
    int act = 0;
    float by = p1.y - pad - sp(3.5f), bw = (w - pad * 2 - sp(1.f)) * 0.5f;
    ImGui::SetCursorScreenPos(ImVec2(p0.x + pad, by));
    if (ui::button("Join", ImVec2(bw, sp(3.5f)), true, !expired)) act = 1;
    if (shadow && A.pad_mode && !expired) {   // the toast: Menu (Start) joins it from anywhere, so show that on the card
        float gw = ui::key_hint_width(true, "Menu", "", "");
        ui::key_hint(dl, ImVec2(p0.x + pad + bw - gw - sp(1.f), by + (sp(3.5f) - (ui::F.cap->FontSize + sp(0.75f))) * 0.5f), true, "Menu", "", "");
    }
    ImGui::SetCursorScreenPos(ImVec2(p0.x + pad + bw + sp(1.f), by));
    if (ui::button("Dismiss", ImVec2(bw, sp(3.5f)), false, true)) act = 2;
    if (frac >= 0.f) {
        float bw2 = (w - sp(4.f)) * std::max(0.f, std::min(1.f, frac));
        dl->AddRectFilled(ImVec2(p0.x + sp(2.f), p1.y - sp(0.4f)), ImVec2(p0.x + sp(2.f) + bw2, p1.y), with_alpha(ui::ACCENT, 0.9f), sp(0.2f));
    }
    ImGui::SetCursorScreenPos(p0);
    ImGui::Dummy(ImVec2(w, h));
    return act;
}
float fr_request_card_h() { return sp(1.75f) * 2 + sp(4.f) + sp(1.f) + sp(3.5f); }
/* 1 = Accept, 2 = Decline/Dismiss */
int fr_request_card(const std::string& name, const std::string& code, float w, float frac, bool shadow, const char* decline,
                    const std::string& title, const char* accept) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    float pad = sp(1.75f), h = fr_request_card_h();
    ImVec2 p1(p0.x + w, p0.y + h);
    if (shadow) ui::shadow(dl, p0, p1, sp(2.f), 1.f, sp(0.5f));
    dl->AddRectFilled(p0, p1, ui::PANEL2, sp(2.f));
    dl->AddRect(p0, p1, with_alpha(ui::GOOD, 0.45f), sp(2.f), 0, 1.f);
    fr_avatar(dl, ImVec2(p0.x + pad + sp(2.f), p0.y + pad + sp(2.f)), sp(2.f), name, hubui::FS_Online, ui::PANEL2);
    float tx = p0.x + pad + sp(5.f);
    dl->AddText(ui::F.bold, ui::F.bold->FontSize, ImVec2(tx, p0.y + pad), ui::TEXT, ui::ellipsize(ui::F.bold, ui::F.bold->FontSize, (title.empty() ? name + " wants to be friends" : title), p1.x - pad - tx).c_str());
    dl->AddText(ui::F.cap, ui::F.cap->FontSize, ImVec2(tx, p0.y + pad + ui::F.bold->FontSize * 1.3f), ui::TEXT2, code.c_str());
    int act = 0;
    float by = p1.y - pad - sp(3.5f), bw = (w - pad * 2 - sp(1.f)) * 0.5f;
    ImGui::SetCursorScreenPos(ImVec2(p0.x + pad, by));
    if (ui::button(accept, ImVec2(bw, sp(3.5f)), true)) act = 1;
    ImGui::SetCursorScreenPos(ImVec2(p0.x + pad + bw + sp(1.f), by));
    if (ui::button(decline, ImVec2(bw, sp(3.5f)))) act = 2;
    if (frac >= 0.f) {
        float bw2 = (w - sp(4.f)) * std::max(0.f, std::min(1.f, frac));
        dl->AddRectFilled(ImVec2(p0.x + sp(2.f), p1.y - sp(0.4f)), ImVec2(p0.x + sp(2.f) + bw2, p1.y), with_alpha(ui::GOOD, 0.9f), sp(0.2f));
    }
    ImGui::SetCursorScreenPos(p0);
    ImGui::Dummy(ImVec2(w, h));
    return act;
}
void fr_accept(const std::string& uid, const std::string& name) {
    fr_trace("accept", uid);
    if (FR.fake) {
        for (size_t i = 0; i < FR.f_in.size(); ++i) if (FR.f_in[i].uid == uid) { FR.f_in.erase(FR.f_in.begin() + i); break; }
    } else FR.cli.accept(uid);
    group_resolve(hubui::group::Kind::FriendRequest, uid);
    if (!FR.fake && !fr_connected()) return;   // offline: the outbox keeps it and says so (Event::Queued); no false "now friends"
    if (!FR.fake) FR_ACCEPTING[uid] = name;
    if (FR_FRIEND_TOAST.allow(uid, wall_ms())) set_toast("You and " + name + " are now friends.");   // the later friend_added event for this person is deduped
}
void fr_join_notif(Notif& n) {
    if (fr_join_lobby(n.inv.lobby_code, n.inv.game_id, n.inv.game_title, n.name, n.inv.expires_at))
        group_resolve(hubui::group::Kind::Invite, n.uid, n.inv.lobby_code);   // otherwise the invite stays in the bell
    n.done = true;
}

void fr_ask_to_join(const std::string& uid) {
    const hubnet::Friend* f = fr_find(uid);
    if (!f) return;
    fr_trace("ask", uid);
    long long now = wall_ms();
    if (!FR.ask_lim.allow(uid, now)) { set_toast(hubui::ask_limited_text(f->name, FR.ask_lim.wait_ms(uid, now)), false, 5.0); return; }
    if (!FR.fake) FR.cli.ask_to_join(uid, f->status.game_id, f->status.game_title, f->status.system);
    set_toast(hubui::ask_sent_text(f->name), true, 5.0);
}
void fr_ask_host(const std::string& uid, const std::string& game_id, const std::string& title, const std::string& system) {
    const hubnet::Friend* f = fr_find(uid);
    if (!f) return;
    fr_trace("ask-host", uid);
    long long now = wall_ms();
    if (!FR.ask_lim.allow(uid, now)) { set_toast(hubui::ask_limited_text(f->name, FR.ask_lim.wait_ms(uid, now)), false, 5.0); return; }
    if (!FR.fake) FR.cli.ask_to_join(uid, game_id, title, system, /*host=*/true);
    set_toast("Asked " + f->name + " to host " + title + ".", true, 5.0);
}


void fr_library_collect(std::vector<std::pair<std::string, const std::vector<hubnet::LibGame>*>>* out) {
    for (const hubnet::Friend& f : fr_friends()) {
        const std::vector<hubnet::LibGame>* l = nullptr;
        if (FR.fake) { auto it = FR.f_libs.find(f.uid); if (it != FR.f_libs.end()) l = &it->second; }
        else if (FR.started) l = FR.cli.friend_library(f.uid);
        if (l && !l->empty()) out->push_back({f.uid, l});
    }
}
size_t fr_library_lists_held() {
    std::vector<std::pair<std::string, const std::vector<hubnet::LibGame>*>> v;
    fr_library_collect(&v);
    return v.size();
}
uint32_t fr_library_epoch() { return FR.fake ? (uint32_t)FR.f_libs.size() : (FR.started ? FR.cli.library_epoch() : 0u); }
void fr_publish_library(bool share, std::vector<hubnet::LibGame> games) {
    if (FR.fake || !FR.started) return;
    FR.cli.publish_library(share, std::move(games));
}

void fr_notify_ask(const std::string& uid, const std::string& name, const hubnet::Invite& game, bool host) {
    long long now = wall_ms();
    auto it = FR.ask_seen.find(uid);
    if (it != FR.ask_seen.end() && hubui::ask_is_repeat(it->second, now)) return;
    FR.ask_seen[uid] = now;
    for (auto& o : FR.notifs) if (o.ask && o.uid == uid) o.done = true;
    Notif n;
    n.id = FR.next_id++; n.invite = false; n.ask = true; n.ask_host = host; n.uid = uid; n.name = name; n.inv = game; n.t0 = ImGui::GetTime();
    n.toast = fr_in_hub_route(true, true).toast;   // held while playing unless the hub window is in front; the bell entry below keeps it
    FR.notifs.push_back(n);
    FR.notifs.erase(std::remove_if(FR.notifs.begin(), FR.notifs.end(), [](const Notif& x) { return x.done; }), FR.notifs.end());
    if (FR.notifs.size() > 30) FR.notifs.erase(FR.notifs.begin());
    group_note_ask_join(uid, name, fr_in_my_room() ? A.code : std::string(), game.game_title);   // bell history: stays actionable
    if (A.proc) flash_taskbar();
}
void fr_ask_accept(Notif& n) {
    fr_trace("ask-accept", n.uid);
    if (!fr_in_my_room()) {
        n.toast = false;   // stays in the bell
        set_toast("Open or join a room first, then " + n.name + " can be invited.", false, 6.0);
        return;
    }
    fr_invite_uids({n.uid});
    n.done = true;
}

/* Invite toast, shrunk form: after kInvitePillAfter s the card collapses to a one-line pill; clicking it opens the full card again. */
static const double kInvitePillAfter = 10.0;
static float fr_invite_pill_h() { return sp(4.f); }
static std::string fr_invite_pill_text(const Notif& n) { return n.name + " invited you. Join"; }
/* Returns true when clicked. */
static bool fr_invite_pill(const Notif& n, float w, float frac) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p0 = ImGui::GetCursorScreenPos(), p1(p0.x + w, p0.y + fr_invite_pill_h());
    bool clicked = ImGui::InvisibleButton("##pill", ImVec2(w, fr_invite_pill_h()), ImGuiButtonFlags_EnableNav);
    bool hov = ImGui::IsItemHovered();
    ui::shadow(dl, p0, p1, fr_invite_pill_h() * 0.5f, 1.f, sp(0.5f));
    dl->AddRectFilled(p0, p1, hov ? ui::PANEL3 : ui::PANEL2, fr_invite_pill_h() * 0.5f);
    dl->AddRect(p0, p1, with_alpha(ui::ACCENT, hov ? 0.8f : 0.45f), fr_invite_pill_h() * 0.5f, 0, 1.f);
    float pad = sp(1.75f);
    std::string t = ui::ellipsize(ui::F.bold, ui::F.bold->FontSize, fr_invite_pill_text(n), w - pad * 2);
    dl->AddText(ui::F.bold, ui::F.bold->FontSize, ImVec2(p0.x + pad, p0.y + (fr_invite_pill_h() - ui::F.bold->FontSize) * 0.5f), ui::TEXT, t.c_str());
    if (frac >= 0.f) {
        float bw2 = (w - fr_invite_pill_h()) * std::max(0.f, std::min(1.f, frac));
        dl->AddRectFilled(ImVec2(p0.x + fr_invite_pill_h() * 0.5f, p1.y - sp(0.4f)), ImVec2(p0.x + fr_invite_pill_h() * 0.5f + bw2, p1.y), with_alpha(ui::ACCENT, 0.9f), sp(0.2f));
    }
    return clicked;
}

/* Toast cards (top right, below the top bar). */
/* Friend request / invite cards stack upward from `bottom_y` (bottom right, clear of the page header buttons such as "Invite friends"). */
/* Screenshot runs (HUB_SHOT_TRACE): one line each time a card starts or stops being drawn. */
static void fr_card_trace(const Notif& n, bool shown, double age) {
    if (!g_headless) return;
    static std::map<int, int> state;   // notif id -> 1 drawn, 2 hidden
    int& s = state[n.id];
    if (s == (shown ? 1 : 2)) return;
    s = shown ? 1 : 2;
    const char* kind = !n.night_id.empty() ? "night" : n.invite ? "invite" : n.ask ? "ask" : "request";
    char a[32];
    std::snprintf(a, sizeof a, " age=%.1f", age);
    shot_trace(shown ? "card-shown" : "card-hidden", std::string(kind) + (shown ? std::string(a) : std::string()));
}

const std::vector<hubui::notice::Box>& toasts_moved();   // frame.cpp: this frame's toasts placed clear of a dialog
static std::vector<int> g_drawn_invites;   // invite cards (full or the pill) fr_draw_toasts drew in its last call, by notif id
static int g_drawn_frame = -10;            // ImGui frame of that call
static bool fr_invite_drawn(const Notif& n) {
    return ImGui::GetFrameCount() - g_drawn_frame <= 1 && std::find(g_drawn_invites.begin(), g_drawn_invites.end(), n.id) != g_drawn_invites.end();
}

/* A card is drawn as usual unless it would lie over an open dialog or menu, a toast moved clear of a dialog, or past the window's top edge.
 * While hidden its clock stands still (notice_logic.h card_tick), so it gets its whole time on screen afterwards; the Friends list's game
 * night row reads the same clock. A full-window page (the Traditional game page) is not a dialog: the cards show over it, as they do over
 * the library. An invite's own expiry (expires_at) is never stretched. */
void fr_draw_toasts(float right_x, float bottom_y) {
    namespace nt = hubui::notice;
    double now = ImGui::GetTime();
    const double dt = ImGui::GetIO().DeltaTime;
    float y = bottom_y, w = std::min(sp(45.f), right_x - sp(2.f));
    /* screenshot aid: HUB_SHOT_CARD_AT=<s> = the made-up friends' cards (invite, ask, game night) arrive that many seconds into the run */
    static const double card_at = (g_headless && std::getenv("HUB_SHOT_CARD_AT")) ? std::atof(std::getenv("HUB_SHOT_CARD_AT")) : -1.0;
    std::vector<nt::Box> keep_off;   // open dialogs and menus (not a full-window page), toasts moved clear of a dialog
    bool any_popup = false;          // a popup is up (a page, a dialog, a menu): its window is on top, so a card shown is brought above it
    {
        ImGuiContext& g = *ImGui::GetCurrentContext();
        const ImVec2 ds = ImGui::GetIO().DisplaySize;
        for (const ImGuiPopupData& p : g.OpenPopupStack) {
            ImGuiWindow* pw = p.Window;
            if (!pw || !(pw->Active || pw->WasActive)) continue;
            any_popup = true;
            const ImRect r = pw->Rect();
            const nt::Box b{r.Min.x, r.Min.y, r.Max.x, r.Max.y};
            if (nt::real_dialog(b, ds.x, ds.y)) keep_off.push_back({b.x0 - sp(1.f), b.y0 - sp(1.f), b.x1 + sp(1.f), b.y1 + sp(1.f)});
        }
        const std::vector<nt::Box>& tm = toasts_moved();
        keep_off.insert(keep_off.end(), tm.begin(), tm.end());
    }
    g_drawn_invites.clear();
    g_drawn_frame = ImGui::GetFrameCount();
    for (auto& n : FR.notifs) {
        if (n.done || !n.toast) continue;
        if (FR.fake && card_at > 0.0 && now < card_at) { n.t0 = now; continue; }
        if (FR.fake && g_headless && card_at <= 0.0) n.t0 = std::max(n.t0, now - 1.0);   // screenshots: the toast must outlive a slow library scan
        if (FR.fake && g_headless && std::getenv("HUB_SHOT_INVITE_AGE")) n.t0 = now - std::atof(std::getenv("HUB_SHOT_INVITE_AGE"));   // screenshot aid: age the invite toast (>10 = shrunk pill)
        double life = !n.night_id.empty() ? hubui::dlg2b::kNightCardLife : (n.invite || n.ask) ? 30.0 : 20.0, age = now - n.t0;   // a night card's Friends-list row follows the same life
        const bool pill = n.invite && n.night_id.empty() && !n.expanded && (age > kInvitePillAfter || A.popup_last_frame);   // a modal or menu is open: the card shrinks to the one-line pill so it never sits over its buttons (a click expands it)
        float h = pill ? fr_invite_pill_h() : n.invite ? fr_invite_card_h(n, w) : fr_request_card_h();
        float cw = pill ? std::min(w, fr_tw(ui::F.bold, fr_invite_pill_text(n)) + sp(3.5f)) : w;
        const nt::CardTick tk = nt::card_tick(nt::card_hidden(nt::Box{right_x - cw, y - h, right_x, y}, keep_off, sp(1.f)), n.t0, now, dt, life);
        n.t0 = tk.t0;
        if (tk.expired) { n.toast = false; continue; }
        if (!tk.draw) { fr_card_trace(n, false, age); continue; }   // hidden this frame: its clock stands still; a smaller card after it may still fit
        fr_card_trace(n, true, age);
        float in = (float)std::min(1.0, age / 0.3);
        in = 1.f - (1.f - in) * (1.f - in);
        ImGui::SetNextWindowPos(ImVec2(right_x - cw + (1.f - in) * sp(8.f), y - h));
        ImGui::SetNextWindowSize(ImVec2(cw, h));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, 0);
        std::string wid = "##toast" + std::to_string(n.id);
        /* over a popup the card only shows: ImGui lets no click reach it past an open modal anyway, so it lets clicks through to the page */
        const ImGuiWindowFlags cf = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar |
                                    ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoFocusOnAppearing | (any_popup ? ImGuiWindowFlags_NoInputs : 0);
        if (ImGui::Begin(wid.c_str(), nullptr, cf)) {
            if (any_popup) ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());   // above the full-window page (or a dialog it does not touch)
            if (n.invite && n.night_id.empty()) g_drawn_invites.push_back(n.id);
            float frac = (float)(1.0 - age / life);
            if (!n.night_id.empty()) {
                std::string tt, ss; const char* act = "Host";
                if (!gn_card_info(n.night_id, &tt, &ss, &act)) { n.done = true; }
                else {
                    int a = fr_request_card(n.name, ss, w, frac, true, "Dismiss", tt, act);
                    if (a == 1) { gn_card_action(n.night_id); n.done = true; }
                    if (a == 2) { gn_card_dismiss(n.night_id); n.done = true; }
                }
            } else if (pill) {
                if (fr_invite_pill(n, cw, frac)) n.expanded = true;
            } else if (n.invite) {
                int a = fr_invite_card(n, w, frac, true);
                if (a == 1) fr_join_notif(n);
                if (a == 2) n.toast = false;
            } else if (n.ask) {
                int a = fr_request_card(n.name, n.ask_host ? "Open a room with it and they get an invite" : "They will get an invite to your room", w, frac, true, "Decline",
                                        n.ask_host ? hubui::ask_host_toast_title(n.name, n.inv.game_title) : hubui::ask_toast_title(n.name, n.inv.game_title), "Accept");
                if (a == 1) fr_ask_accept(n);
                if (a == 2) n.done = true;
            } else {
                int a = fr_request_card(n.name, "wants to be your friend", w, frac, true, "Dismiss");
                if (a == 1) { fr_accept(n.uid, n.name); n.done = true; }
                if (a == 2) n.toast = false;
            }
        }
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
        y -= h + sp(1.f);
    }
}

/* Screenshot aid (HUB_SHOT_PAD token toast:leave:<age>, with HUB_SHOT_FAKE_ROOM): the "Leave and join" question for Jake's room, asked the
 * way X on his row asks it, made <age> seconds old, so a pad walk can press Y at a known age. */
void fr_shot_confirm_toast(double age) {
    if (!g_headless || !FR.fake) return;
    auto find = []() -> Toast* { for (Toast& t : A.toasts) if (t.action_label == "Leave and join") return &t; return nullptr; };
    if (!find()) fr_join_lobby("QW8R2T", "smash64", "Smash Classic", "Jake", 0);
    if (Toast* t = find()) {
        const double now = ImGui::GetTime();
        t->t0 = now - age;
        t->until = t->t0 + 12.0;
        shot_trace("toast-age", std::to_string(age));
    }
}

/* Only an invite card (or its pill) that is on screen: fr_draw_toasts drew it in its last call. A card hidden over a dialog or past the
 * window's top edge is in the bell, and Start does not join it. */
bool fr_invite_toast_visible() {
    for (auto& n : FR.notifs) if (!n.done && n.toast && n.invite && fr_invite_drawn(n)) return true;
    return false;
}
bool fr_join_invite_toast() {
    for (int i = (int)FR.notifs.size() - 1; i >= 0; --i) {
        auto& n = FR.notifs[i];
        if (n.done || !n.toast || !n.invite || !fr_invite_drawn(n)) continue;
        if (hubui::invite_expired(n.inv.expires_at, wall_ms())) {
            n.done = true;
            fr_join_notice("That invite has expired.");
            return true;
        }
        shot_trace("join-toast", n.inv.lobby_code);
        fr_join_notif(n);
        return true;
    }
    return false;
}

/* ---- top bar (inside the content column) ---- */
void fr_top_bar() {
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x, h = sp(4.5f);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // presence pill (left)
    std::string txt;
    ImU32 dot;
    if (!fr_connected()) { txt = (FR.started || g_shot_status) ? fr_status_text() : "Friends offline"; dot = ui::WARN; }
    else {
        hubnet::Status s = fr_desired_status();
        if (s.state == hubnet::PresenceState::InGame) { txt = "Playing " + s.game_title; dot = ui::ACCENT; }
        else if (s.state == hubnet::PresenceState::InLobby) { txt = "In room " + A.code; dot = ui::WARN; }
        else { txt = "Online"; dot = ui::GOOD; }
        int on = 0;
        for (auto& f : fr_friends()) if (f.online()) ++on;
        txt += ", " + std::to_string(on) + (on == 1 ? " friend online" : " friends online");
    }
    txt = ui::ellipsize(ui::F.cap, ui::F.cap->FontSize, txt, std::max(sp(10.f), w - sp(12.f)));
    float pw = fr_tw(ui::F.cap, txt) + sp(4.f);
    ImVec2 q0(p.x, p.y + sp(0.5f)), q1(p.x + pw, p.y + h - sp(0.5f));
    dl->AddRectFilled(q0, q1, ui::PANEL, sp(1.75f));
    dl->AddRect(q0, q1, ui::HAIRLINE, sp(1.75f), 0, 1.f);
    dl->AddCircleFilled(ImVec2(q0.x + sp(1.75f), (q0.y + q1.y) * 0.5f), sp(0.5f), dot, 12);
    dl->AddText(ui::F.cap, ui::F.cap->FontSize, ImVec2(q0.x + sp(3.f), (q0.y + q1.y - ui::F.cap->FontSize) * 0.5f), ui::TEXT2, txt.c_str());

    // buttons (right)
    float bs = h - sp(0.5f);
    int online = 0;
    for (auto& f : fr_friends()) if (f.online()) ++online;
    int unread = fr_total_unread();
    ImGui::SetCursorScreenPos(ImVec2(p.x + w - bs, p.y + sp(0.25f)));
    if (fr_icon_button("friends", FrIcon::People, bs, A.st.show_friends, unread > 0 ? unread : online, unread > 0 ? ui::BAD : ui::GOOD,
                       A.st.show_friends ? "Hide friends (F2)" : "Show friends (F2)"))
        fr_toggle_panel();
    ImGui::SetCursorScreenPos(ImVec2(p.x + w - bs * 2 - sp(0.75f), p.y + sp(0.25f)));
    ImVec2 bell_max;
    int pend = fr_pending_count();
    if (fr_icon_button("bell", FrIcon::Bell, bs, false, pend, ui::ACCENT, "Notifications", &bell_max) || (FR.shot_bell && !ImGui::IsPopupOpen("##notifs"))) {   // shot_bell (headless aid only) stays armed: something else closing the popup in the first frames must not lose the shot
        ImGui::OpenPopup("##notifs");
    }
    ImGui::SetNextWindowPos(ImVec2(bell_max.x, bell_max.y + sp(0.75f)), ImGuiCond_Always, ImVec2(1.f, 0.f));
    float pwid = std::min(sp(46.f), ImGui::GetIO().DisplaySize.x - sp(4.f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(pwid, sp(10.f)), ImVec2(pwid, ImGui::GetIO().DisplaySize.y * 0.7f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(sp(1.5f), sp(1.5f)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, sp(2.f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ui::PANEL);
    if (ImGui::BeginPopup("##notifs")) {
        float cw = ImGui::GetContentRegionAvail().x;
        ImGui::PushFont(ui::F.bold);
        ImGui::TextUnformatted("Notifications");
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(0, sp(0.5f)));
        group_draw_bell_list(cw);
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(w, h + sp(0.5f)));
}

/* ---- friend row ---- */
void fr_confirm(const char* kind, const hubnet::Friend& f) {
    fr_trace(kind, f.uid);
    FR.confirm_kind = kind; FR.confirm_uid = f.uid; FR.confirm_name = f.name; FR.confirm_open = true;
}
/* ---- the small friend menu: icon rows, tight width, danger rows in red ---- */
static std::string fr_menu_pad() {
    float sw = ImGui::CalcTextSize(" ").x;
    return std::string((size_t)std::max(2.f, std::ceil(sp(3.f) / std::max(1.f, sw))), ' ');
}
static void fr_menu_icon(ImVec2 p, FrIcon ic, bool danger) {
    float lh = ImGui::GetTextLineHeight();
    fr_icon(ImGui::GetWindowDrawList(), ic, ImVec2(p.x + sp(1.5f), p.y + lh * 0.5f), lh * 1.15f, danger ? ui::BAD : ui::TEXT2);
}
static bool fr_menu_item(FrIcon ic, const char* label, bool danger = false, bool checked = false) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    if (danger) ImGui::PushStyleColor(ImGuiCol_Text, ui::BAD);
    const bool hit = ImGui::MenuItem((fr_menu_pad() + label).c_str());
    if (danger) ImGui::PopStyleColor();
    ImVec2 q = ImGui::GetItemRectMax();
    fr_menu_icon(p, ic, danger);
    if (checked) {   // toggle rows: a check mark at the right edge
        ImDrawList* dl = ImGui::GetWindowDrawList();
        float lh = ImGui::GetTextLineHeight(), cx = q.x - sp(1.2f), cy = p.y + lh * 0.5f, u = lh * 0.28f;
        dl->AddLine(ImVec2(cx - u, cy), ImVec2(cx - u * 0.25f, cy + u * 0.8f), ui::GOOD, 2.f);
        dl->AddLine(ImVec2(cx - u * 0.25f, cy + u * 0.8f), ImVec2(cx + u * 1.1f, cy - u * 0.9f), ui::GOOD, 2.f);
    }
    return hit;
}
static bool fr_menu_begin(FrIcon ic, const char* label) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    const bool open = ImGui::BeginMenu((fr_menu_pad() + label).c_str());
    fr_menu_icon(p, ic, false);
    { static const bool shot_more = std::getenv("HUB_SHOT_CTX_MORE") != nullptr;   // screenshot aid: hover "More" so the submenu opens
      static int frames = 0;
      if (shot_more && ++frames > 3 && !open) { ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax(); ImGui::GetIO().AddMousePosEvent((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f); } }
    return open;
}
void fr_friend_row(const hubnet::Friend& f, const hubui::FriendRow& fr, float w, long long now) {
    float h = sp(7.f);
    ImGui::PushID(f.uid.c_str());
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p0 = ImGui::GetCursorScreenPos(), p1(p0.x + w, p0.y + h);
    ImGui::SetNextItemAllowOverlap();
    bool clicked = ImGui::InvisibleButton("row", ImVec2(w, h), ImGuiButtonFlags_EnableNav);
    bool focus = ImGui::IsItemFocused() && ImGui::GetIO().NavVisible;
    bool hov = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(p0, p1);
    bool can_join = hubui::friend_can_join(fr);
    bool can_ask = hubui::friend_can_ask(fr);
    bool can_watch = hubui::friend_can_watch(fr, !f.status.lobby_code.empty() && !f.status.game_id.empty()) && !spectate_pending();
    bool can_dropin = false;   // 3-4 port NES/SNES party game with a free port, and this PC owns the game
    if (hubui::friend_can_dropin(fr, !f.status.lobby_code.empty() && !f.status.game_id.empty(), 2) && !dropin_pending() && !spectate_pending()) {
        const hub::GameEntry* dg = find_room_entry(f.status.game_id);
        can_dropin = dg && !is_remote_stand_in(*dg) && dropin_supported(*dg) &&
                     (dg->system == hub::System::N64 || hubui::friend_can_dropin(fr, true));   // N64: 2-3 humans; NES/SNES: 3
    }
    const char* join_lbl = fr.state == hubui::FS_InGame ? "Join room" : "Join";
    bool can_invite = false;   // in a room, they are online and not in it, and it has a free slot (full room: the picker explains why)
    if (fr_in_my_room() && f.online()) {
        const hub::GameEntry* rg = find_room_entry(A.selected_game);
        can_invite = hubui::friend_can_invite(true, true, f.status.lobby_code == A.code, hubui::invite_room_left((int)room_members().size(), rg ? max_players_for(*rg) : 4));
    }
    auto inv_it = FR.invited_at.find(f.uid);
    bool invited_recent = inv_it != FR.invited_at.end() && ImGui::GetTime() - inv_it->second < 20.0;
    static const char* shot_hover = std::getenv("HUB_SHOT_HOVER");   // screenshot aid: pretend this friend uid is hovered
    bool show = hov || focus || (shot_hover && f.uid == shot_hover);
    int unread = fr_unread(f.uid);
    if (show) dl->AddRectFilled(p0, p1, ui::PANEL2, sp(1.5f));
    ImVec2 ac(p0.x + sp(3.f), (p0.y + p1.y) * 0.5f);
    fr_avatar(dl, ac, sp(2.25f), f.name, fr.state, show ? ui::PANEL2 : ui::PANEL);
    if (unread > 0) {
        char b[8];
        if (unread > 99) std::snprintf(b, sizeof b, "99+"); else std::snprintf(b, sizeof b, "%d", unread);
        float bw = std::max(sp(2.f), fr_tw(ui::F.cap, b) + sp(1.f));   // a pill that grows with the digits, never wider than needed
        ImVec2 bc = ac + ImVec2(sp(1.9f), -sp(1.9f));
        dl->AddRectFilled(ImVec2(bc.x - bw * 0.5f, bc.y - sp(1.f)), ImVec2(bc.x + bw * 0.5f, bc.y + sp(1.f)), ui::BAD, sp(1.f));
        fr_text_c(dl, ui::F.cap, bc, IM_COL32_WHITE, b);
    }
    // right side: buttons while hovered/focused, game thumbnail otherwise
    float right = p1.x - sp(1.f);
    bool has_game = (fr.state == hubui::FS_InGame || fr.state == hubui::FS_InLobby) && (!f.status.game_id.empty() || !f.status.game_title.empty());
    float btn_h = sp(3.25f), by = ac.y - btn_h * 0.5f;
    if (show) {
        float x = right;
        ImVec2 mp(x - sp(3.25f), by);
        ImGui::SetCursorScreenPos(mp);
        if (ImGui::InvisibleButton("more", ImVec2(sp(3.25f), btn_h))) ImGui::OpenPopup("ctx");
        bool mh = ImGui::IsItemHovered();
        dl->AddRectFilled(mp, mp + ImVec2(sp(3.25f), btn_h), ui::mix(ui::PANEL3, ui::HILITE, mh ? 0.1f : 0.f), btn_h * 0.5f);
        fr_icon(dl, FrIcon::More, mp + ImVec2(sp(1.625f), btn_h * 0.5f), sp(2.6f), ui::TEXT);
        if (mh) ImGui::SetTooltip("More");
        x = mp.x - sp(0.5f);
        ImVec2 cp(x - sp(3.25f), by);
        ImGui::SetCursorScreenPos(cp);
        if (ImGui::InvisibleButton("msg", ImVec2(sp(3.25f), btn_h))) fr_open_chat(f.uid);
        bool ch = ImGui::IsItemHovered();
        dl->AddRectFilled(cp, cp + ImVec2(sp(3.25f), btn_h), ui::mix(ui::PANEL3, ui::HILITE, ch ? 0.1f : 0.f), btn_h * 0.5f);
        fr_icon(dl, FrIcon::Chat, cp + ImVec2(sp(1.625f), btn_h * 0.5f), sp(2.4f), ui::TEXT);
        if (ch) ImGui::SetTooltip("Message");
        x = cp.x - sp(0.5f);
        float pw = 0;
        if (can_invite) {
            const char* il = invited_recent ? "Invited" : "Invite";
            pw = fr_tw(ui::F.bold, il) + sp(2.5f);
            if (fr_pill_button("invite", il, ImVec2(x - pw, by), btn_h, false, !invited_recent)) fr_invite_uids({f.uid});
            x -= pw + sp(0.5f);
        }
        if (can_ask && !can_dropin) {   // "Join game" supersedes "Ask to join" (still in the menu)
            const char* al = "Ask to join";
            pw = fr_tw(ui::F.bold, al) + sp(2.5f);
            if (fr_pill_button("ask", al, ImVec2(x - pw, by), btn_h, false, true)) fr_ask_to_join(f.uid);
            x -= pw + sp(0.5f);
        }
        if (can_dropin) {
            const char* dl_ = "Join game";
            pw = fr_tw(ui::F.bold, dl_) + sp(2.5f);
            if (fr_pill_button("dropin", dl_, ImVec2(x - pw, by), btn_h, false, true)) dropin_start(f.status.lobby_code, f.status.game_id, f.status.game_title, f.name);
            x -= pw + sp(0.5f);
        }
        if (can_watch && fr.state == hubui::FS_InGame && (!can_dropin || x - (fr_tw(ui::F.bold, "Watch") + sp(2.5f)) >= p0.x + sp(6.5f) + sp(8.f))) {   // beside "Join game" only when the name keeps room (else Watch stays in the menu)
            const char* wl = "Watch";
            pw = fr_tw(ui::F.bold, wl) + sp(2.5f);
            if (fr_pill_button("watch", wl, ImVec2(x - pw, by), btn_h, false, true)) spectate_start(f.status.lobby_code, f.status.game_id, f.status.game_title, f.name);
            x -= pw + sp(0.5f);
        }
        if (can_join) {
            if (fr_pill_button("join", join_lbl, ImVec2(x - fr_tw(ui::F.bold, join_lbl) - sp(2.5f), by), btn_h, true, true, &pw)) fr_join_lobby(f.status.lobby_code, f.status.game_id, f.status.game_title, f.name);
            x -= pw + sp(0.5f);
        }
        right = x;
    } else if (has_game) {
        ImVec2 t1(right, ac.y + sp(2.5f)), t0(right - sp(5.f), ac.y - sp(2.5f));
        fr_game_thumb(dl, f.status.game_id, f.status.game_title, t0, t1, sp(0.75f));
        right = t0.x - sp(1.f);
    }
    float tx = p0.x + sp(6.5f), tw = std::max(sp(6.f), right - tx);
    dl->AddText(ui::F.bold, ui::F.bold->FontSize, ImVec2(tx, p0.y + sp(1.5f)), fr.state == hubui::FS_Offline ? ui::TEXT2 : ui::TEXT,
                ui::ellipsize(ui::F.bold, ui::F.bold->FontSize, f.name, tw).c_str());
    dl->AddText(ui::F.cap, ui::F.cap->FontSize, ImVec2(tx, p0.y + sp(1.5f) + ui::F.bold->FontSize * 1.25f),
                fr.state == hubui::FS_Offline ? ui::TEXT3 : ui::TEXT2,
                ui::ellipsize(ui::F.cap, ui::F.cap->FontSize,
                              hubui::friend_presence_line(fr, now) + (f.online() && !f.status.prof_status.empty() ? ", " + f.status.prof_status : std::string()) + (ladder_row_text(f.uid).empty() ? std::string() : ", " + ladder_row_text(f.uid)), tw).c_str());
    if (focus) ui::focus_ring(dl, p0, p1, sp(1.5f));

    if (clicked) ImGui::OpenPopup("ctx");   // left-click on the row opens the actions menu (Message is its first entry); right-click does the same
    if (ImGui::IsMouseHoveringRect(p0, p1) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("ctx");
    if (focus) {
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false)) {
            if (can_join) fr_join_lobby(f.status.lobby_code, f.status.game_id, f.status.game_title, f.name);
            else if (can_invite) fr_invite_uids({f.uid});
            else if (can_ask) fr_ask_to_join(f.uid);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false)) ImGui::OpenPopup("ctx");
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(sp(0.75f), sp(0.75f)));
    ImGui::SetNextWindowSizeConstraints(ImVec2(sp(19.f), 0), ImVec2(sp(24.f), FLT_MAX));
    { static const char* shot_ctx = std::getenv("HUB_SHOT_CTX"); static bool ctx_done = false;   // screenshot aid: open this friend uid's actions menu once
      if (shot_ctx && !ctx_done && f.uid == shot_ctx) { ctx_done = true; ImGui::OpenPopup("ctx"); } if (shot_ctx && f.uid == shot_ctx) ImGui::SetNextWindowPos(ImVec2(p0.x + sp(5.f), std::min(p1.y - sp(1.f), ImGui::GetIO().DisplaySize.y - sp(24.f)))); }
    if (ImGui::BeginPopup("ctx")) {
        hubui::FriendMenuIn mi;
        mi.can_join = can_join; mi.can_invite = can_invite; mi.can_ask = can_ask; mi.can_dropin = can_dropin; mi.can_watch = can_watch;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(sp(1.f), sp(0.6f)));
        for (hubui::FriendMenuItem it : hubui::friend_menu_items(mi)) {
            switch (it) {
                case hubui::FriendMenuItem::Message: if (fr_menu_item(FrIcon::Chat, "Message")) fr_open_chat(f.uid); break;
                case hubui::FriendMenuItem::JoinRoom: if (fr_menu_item(FrIcon::Send, "Join room")) fr_join_lobby(f.status.lobby_code, f.status.game_id, f.status.game_title, f.name); break;
                case hubui::FriendMenuItem::Invite: if (fr_menu_item(FrIcon::UserPlus, "Invite to room")) fr_invite_uids({f.uid}); break;
                case hubui::FriendMenuItem::Profile: if (fr_menu_item(FrIcon::People, "View profile")) fr_view_profile(f.uid); break;
                case hubui::FriendMenuItem::CopyCode:
                    if (fr_menu_item(FrIcon::Copy, "Copy friend code")) { SDL_SetClipboardText(f.code.c_str()); fr_trace("copy", f.uid); set_toast("Friend code copied.", true, 3.0); }
                    break;
                case hubui::FriendMenuItem::More:
                    if (fr_menu_begin(FrIcon::More, "More")) {
                        for (hubui::FriendMoreItem mo : hubui::friend_more_items(mi)) {
                            switch (mo) {
                                case hubui::FriendMoreItem::AskJoin: if (fr_menu_item(FrIcon::Send, "Ask to join")) fr_ask_to_join(f.uid); break;
                                case hubui::FriendMoreItem::JoinGame: if (fr_menu_item(FrIcon::Send, "Join game")) dropin_start(f.status.lobby_code, f.status.game_id, f.status.game_title, f.name); break;
                                case hubui::FriendMoreItem::Watch: if (fr_menu_item(FrIcon::People, "Watch")) spectate_start(f.status.lobby_code, f.status.game_id, f.status.game_title, f.name); break;
                                case hubui::FriendMoreItem::Notify:
                                    if (fr_menu_item(FrIcon::Bell, "Notify when online", false, hubui::group::watch_has(A.st.watch_online, f.uid))) fr_toggle_watch(f);
                                    break;
                                case hubui::FriendMoreItem::Bracket: if (fr_menu_item(FrIcon::Bracket, "Tournament bracket...")) bracket_open(); break;
                                case hubui::FriendMoreItem::Remove: ImGui::Separator(); if (fr_menu_item(FrIcon::Cross, "Remove friend", true)) fr_confirm("remove", f); break;
                                case hubui::FriendMoreItem::Block: if (fr_menu_item(FrIcon::Ban, "Block", true)) fr_confirm("block", f); break;
                            }
                        }
                        ImGui::EndMenu();
                    }
                    break;
            }
        }
        ImGui::PopStyleVar();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
    ImGui::SetCursorScreenPos(p0);
    ImGui::Dummy(ImVec2(w, h + sp(0.25f)));
    ImGui::PopID();
}

void fr_section(const std::string& title) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddText(ui::F.cap, ui::F.cap->FontSize, ImVec2(p.x + sp(0.5f), p.y + sp(0.5f)), ui::TEXT3, title.c_str());
    ImGui::Dummy(ImVec2(1, ui::F.cap->FontSize + sp(1.25f)));
}

/* ---- profile view (friend or me) ---- */
void fr_view_profile(const std::string& uid) { FR.view_uid = uid; FR.view_self = uid.empty(); FR.open_view = true; }

static void fr_view_heading(const char* t, ImU32 col = 0) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::Dummy(ImVec2(0, sp(1.f)));
    ImVec2 p = ImGui::GetCursorScreenPos();
    float cw = ImGui::GetContentRegionAvail().x;
    dl->AddText(ui::F.cap, ui::F.cap->FontSize, p, col ? col : ui::TEXT3, t);
    float ty = p.y + ui::F.cap->FontSize + sp(0.4f);
    dl->AddLine(ImVec2(p.x, ty), ImVec2(p.x + cw, ty), ui::HAIRLINE, 1.f);
    ImGui::Dummy(ImVec2(cw, ui::F.cap->FontSize + sp(1.f)));
}
static void fr_view_note(const char* t) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float cw = ImGui::GetContentRegionAvail().x;
    dl->AddText(ui::F.body, ui::F.body->FontSize, p, ui::TEXT3, ui::ellipsize(ui::F.body, ui::F.body->FontSize, t, cw).c_str());
    ImGui::Dummy(ImVec2(cw, ui::F.body->FontSize + sp(0.5f)));
}
/* A game row: cover, title, optional second line, optional text at the right. Title and subtitle are cut to the room that is left. */
static void fr_view_game_row(const std::string& game_id, const std::string& title, const std::string& sub, const std::string& right, float h) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    float cw = ImGui::GetContentRegionAvail().x, th = h - sp(0.8f), tw = th * 1.2f;
    fr_game_thumb(dl, game_id, title, ImVec2(p0.x, p0.y + sp(0.4f)), ImVec2(p0.x + tw, p0.y + sp(0.4f) + th), sp(0.6f));
    float x = p0.x + tw + sp(1.25f), rw = right.empty() ? 0.f : fr_tw(ui::F.bold, right) + sp(1.f), avail = std::max(sp(6.f), p0.x + cw - rw - x);
    ImFont* tf = ui::F.bold;
    float ty = sub.empty() ? p0.y + (h - tf->FontSize) * 0.5f : p0.y + (h - tf->FontSize * 1.25f - ui::F.cap->FontSize) * 0.5f;
    dl->AddText(tf, tf->FontSize, ImVec2(x, ty), ui::TEXT, ui::ellipsize(tf, tf->FontSize, title, avail).c_str());
    if (!sub.empty()) dl->AddText(ui::F.cap, ui::F.cap->FontSize, ImVec2(x, ty + tf->FontSize * 1.25f), ui::TEXT2, ui::ellipsize(ui::F.cap, ui::F.cap->FontSize, sub, avail).c_str());
    if (!right.empty()) dl->AddText(tf, tf->FontSize, ImVec2(p0.x + cw - rw + sp(0.5f), p0.y + (h - tf->FontSize) * 0.5f), ui::TEXT2, right.c_str());
    ImGui::Dummy(ImVec2(cw, h));
}
/* A text button for the view (custom drawn like fr_pill_button, but in layout flow). */
static bool fr_view_button(const char* id, const char* label, float w, bool primary, bool danger = false) {
    float h = sp(3.6f);
    ImGui::PushID(id);
    bool hit = ImGui::InvisibleButton("b", ImVec2(w, h), ImGuiButtonFlags_EnableNav);
    bool hov = ImGui::IsItemHovered() || (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    float rd = h * 0.5f;
    if (primary) dl->AddRectFilled(a, b, ui::mix(ui::ACCENT, IM_COL32_WHITE, hov ? 0.2f : 0.f), rd);
    else if (danger) { dl->AddRectFilled(a, b, with_alpha(ui::BAD, hov ? 0.30f : 0.14f), rd); dl->AddRect(a, b, with_alpha(ui::BAD, 0.55f), rd, 0, 1.f); }
    else { dl->AddRectFilled(a, b, ui::mix(ui::PANEL3, ui::HILITE, hov ? 0.1f : 0.f), rd); dl->AddRect(a, b, ui::HAIRLINE, rd, 0, 1.f); }
    fr_text_c(dl, ui::F.bold, (a + b) * 0.5f, primary ? IM_COL32_WHITE : danger ? ui::BAD : ui::TEXT, label);
    if (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible) ui::focus_ring(dl, a, b, rd);
    ImGui::PopID();
    return hit;
}
static float fr_view_button_w(const char* label) { return fr_tw(ui::F.bold, label) + sp(4.f); }
/* A settings row with an on/off switch at the right. */
static bool fr_view_switch(const char* id, const char* label, bool on) {
    float h = sp(4.4f);
    ImGui::PushID(id);
    float cw = ImGui::GetContentRegionAvail().x;
    bool hit = ImGui::InvisibleButton("s", ImVec2(cw, h), ImGuiButtonFlags_EnableNav);
    bool hov = ImGui::IsItemHovered() || (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    if (hov) dl->AddRectFilled(a, b, ui::PANEL2, sp(1.25f));
    float sw = sp(5.f), sh = sp(2.6f);
    dl->AddText(ui::F.body, ui::F.body->FontSize, ImVec2(a.x + sp(1.f), a.y + (h - ui::F.body->FontSize) * 0.5f), ui::TEXT, ui::ellipsize(ui::F.body, ui::F.body->FontSize, label, cw - sw - sp(3.5f)).c_str());
    ImVec2 s0(b.x - sw - sp(1.f), a.y + (h - sh) * 0.5f), s1(s0.x + sw, s0.y + sh);
    dl->AddRectFilled(s0, s1, on ? ui::ACCENT : ui::PANEL3, sh * 0.5f);
    if (!on) dl->AddRect(s0, s1, ui::HAIRLINE, sh * 0.5f, 0, 1.f);
    dl->AddCircleFilled(ImVec2(on ? s1.x - sh * 0.5f : s0.x + sh * 0.5f, (s0.y + s1.y) * 0.5f), sh * 0.38f, IM_COL32_WHITE, 16);
    if (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible) ui::focus_ring(dl, a, b, sp(1.25f));
    ImGui::PopID();
    return hit;
}

static void fr_view_modal() {
    if (FR.open_view) { ImGui::OpenPopup("Profile##frview"); FR.open_view = false; }
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    const float W = std::min(sp(54.f), disp.x * 0.94f), H = std::min(sp(92.f), disp.y * 0.92f);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(sp(2.5f), sp(2.25f)));
    if (!ImGui::BeginPopupModal("Profile##frview", nullptr, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar)) {
        ImGui::PopStyleVar();
        return;
    }
    ImGui::PopStyleVar();
    const bool self = FR.view_self;
    const hubnet::Friend* fp = self ? nullptr : fr_find(FR.view_uid);
    if (ui::modal_back() || (!self && !fp)) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
    const long long now = wall_ms();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 win0 = ImGui::GetWindowPos();
    const std::string uid = self ? std::string() : fp->uid;

    hubui::FriendRow row;
    std::string name = A.st.name, code = fr_my_code(), presence = fr_status_text();
    int state = fr_connected() ? hubui::FS_Online : hubui::FS_Offline;
    hub::profile::Profile prof = self ? fr_my_profile() : hub::profile::Profile();
    if (!self) {
        row = fr_row(*fp);
        name = fp->name; code = fp->code; state = row.state;
        presence = hubui::friend_presence_line(row, now);
        prof = fr_profile_of(fp->name);
    }
    bool can_join = !self && hubui::friend_can_join(row);
    bool can_invite = false;
    if (!self && fr_in_my_room() && fp->online()) {
        const hub::GameEntry* rg = find_room_entry(A.selected_game);
        can_invite = hubui::friend_can_invite(true, true, fp->status.lobby_code == A.code, hubui::invite_room_left((int)room_members().size(), rg ? max_players_for(*rg) : 4));
    }

    ImGui::BeginChild("##viewbody", ImVec2(0, 0), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoBackground);
    const float cw = ImGui::GetContentRegionAvail().x;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(sp(1.f), sp(0.5f)));

    /* header */
    {
        ImVec2 p0 = ImGui::GetCursorScreenPos();
        const float r = sp(4.6f);
        fr_avatar(dl, p0 + ImVec2(r + sp(0.3f), r + sp(0.3f)), r, name, state, ui::PANEL);
        const float tx = p0.x + r * 2.f + sp(2.f), tw = cw - (tx - p0.x) - sp(5.f);
        float y = p0.y;
        dl->AddText(ui::F.h2, ui::F.h2->FontSize, ImVec2(tx, y), ui::TEXT, ui::ellipsize(ui::F.h2, ui::F.h2->FontSize, name, tw).c_str());
        y += ui::F.h2->FontSize * 1.25f;
        const std::string cs = code.empty() ? "..." : code;
        dl->AddText(ui::F.body, ui::F.body->FontSize, ImVec2(tx, y), ui::mix(ui::ACCENT, ui::HILITE, 0.55f), cs.c_str());
        {
            float cx = tx + fr_tw(ui::F.body, cs) + sp(0.75f), bs = sp(3.f);
            ImGui::SetCursorScreenPos(ImVec2(cx, y + ui::F.body->FontSize * 0.5f - bs * 0.5f));
            if (ImGui::InvisibleButton("copycode", ImVec2(bs, bs), ImGuiButtonFlags_EnableNav) && !code.empty()) { SDL_SetClipboardText(code.c_str()); set_toast("Friend code copied.", true, 3.0); }
            bool ch = ImGui::IsItemHovered() || (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible);
            if (ch) dl->AddRectFilled(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ui::PANEL3, sp(0.8f));
            fr_icon(dl, FrIcon::Copy, (ImGui::GetItemRectMin() + ImGui::GetItemRectMax()) * 0.5f, bs * 0.8f, ch ? ui::TEXT : ui::TEXT2);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Copy friend code");
        }
        y += ui::F.body->FontSize * 1.4f;
        dl->AddCircleFilled(ImVec2(tx + sp(0.45f), y + ui::F.cap->FontSize * 0.55f), sp(0.45f), fr_state_col(state), 10);
        dl->AddText(ui::F.cap, ui::F.cap->FontSize, ImVec2(tx + sp(1.4f), y), state == hubui::FS_Offline ? ui::TEXT3 : ui::TEXT2,
                    ui::ellipsize(ui::F.cap, ui::F.cap->FontSize, presence, tw - sp(1.4f)).c_str());
        y += ui::F.cap->FontSize * 1.4f;
        if (!prof.status.empty() && (self || fp->online())) {
            dl->AddText(ui::F.body, ui::F.body->FontSize, ImVec2(tx, y), ui::TEXT, ui::ellipsize(ui::F.body, ui::F.body->FontSize, prof.status, tw).c_str());
            y += ui::F.body->FontSize * 1.4f;
        }
        if (!prof.fav_game.empty()) {
            std::string ft = prof.fav_game;
            for (const auto& e : A.lib) if (e.key == prof.fav_game) { ft = e.title; break; }
            if (ft == prof.fav_game) if (const GameInfo* gi = hub::find_game(prof.fav_game)) ft = gi->title;
            const float th = sp(2.8f);
            fr_game_thumb(dl, prof.fav_game, ft, ImVec2(tx, y + sp(0.2f)), ImVec2(tx + th * 0.9f, y + sp(0.2f) + th), sp(0.5f));
            std::string lab = "Favourite: " + hubui::clean_game_title(ft);
            dl->AddText(ui::F.cap, ui::F.cap->FontSize, ImVec2(tx + th * 0.9f + sp(1.f), y + sp(0.2f) + (th - ui::F.cap->FontSize) * 0.5f), ui::TEXT2,
                        ui::ellipsize(ui::F.cap, ui::F.cap->FontSize, lab, tw - th - sp(1.f)).c_str());
            y += th + sp(0.5f);
        }
        ImGui::SetCursorScreenPos(p0);
        ImGui::Dummy(ImVec2(cw, std::max(r * 2.f + sp(0.6f), y - p0.y + sp(0.25f))));
    }

    /* actions */
    {
        ImGui::Dummy(ImVec2(0, sp(0.25f)));
        ImVec2 row0 = ImGui::GetCursorScreenPos();
        float x = 0.f;
        auto place = [&](const char* id, const char* label, bool primary) {
            float bw = fr_view_button_w(label);
            if (x > 0.f && x + bw > cw) return false;   // never run past the edge
            ImGui::SetCursorScreenPos(ImVec2(row0.x + x, row0.y));
            bool hit = fr_view_button(id, label, bw, primary);
            x += bw + sp(0.75f);
            return hit;
        };
        if (self) {
            if (place("edit", "Edit profile", true)) { ImGui::CloseCurrentPopup(); FR.open_prof = true; }
        } else {
            if (place("msg", "Message", !can_join)) { fr_open_chat(uid); ImGui::CloseCurrentPopup(); }
            if (can_join && place("join", "Join their room", true)) {
                fr_join_lobby(fp->status.lobby_code, fp->status.game_id, fp->status.game_title, fp->name); ImGui::CloseCurrentPopup();
            }
            if (can_invite && place("inv", "Invite to room", false)) fr_invite_uids({uid});
        }
        ImGui::SetCursorScreenPos(row0);
        ImGui::Dummy(ImVec2(cw, sp(3.6f)));
    }

    /* together (friends only) */
    if (!self) {
        fr_view_heading("TOGETHER");
        const std::string rec = rivals_record_text(uid, fp->name), mains = rivals_mains_text(uid), l5 = rivals_last5(uid), sess = rivals_sessions_text(uid);
        std::string lg_id, lg_title; long long lg_at = 0;
        const bool has_last = group_last_together(uid, &lg_id, &lg_title, &lg_at);
        if (rec.empty() && sess.empty() && !has_last) fr_view_note("Nothing played together yet.");
        if (!rec.empty()) {
            ImVec2 p = ImGui::GetCursorScreenPos();
            dl->AddText(ui::F.bold, ui::F.bold->FontSize, p, ui::TEXT, ui::ellipsize(ui::F.bold, ui::F.bold->FontSize, rec, cw).c_str());
            float y = p.y + ui::F.bold->FontSize * 1.3f;
            if (!mains.empty()) { dl->AddText(ui::F.cap, ui::F.cap->FontSize, ImVec2(p.x, y), ui::TEXT2, ui::ellipsize(ui::F.cap, ui::F.cap->FontSize, mains, cw).c_str()); y += ui::F.cap->FontSize * 1.4f; }
            if (!l5.empty()) {
                dl->AddText(ui::F.cap, ui::F.cap->FontSize, ImVec2(p.x, y + sp(0.45f)), ui::TEXT3, "Last games");
                float cx = p.x + fr_tw(ui::F.cap, "Last games") + sp(1.f), cell = sp(2.3f);
                for (size_t i = 0; i < l5.size(); ++i) {
                    char c = l5[i];
                    ImU32 col = c == 'W' ? ui::GOOD : c == 'L' ? ui::BAD : ui::TEXT3;
                    ImVec2 a(cx + (float)i * (cell + sp(0.4f)), y), b(a.x + cell, y + cell);
                    dl->AddRectFilled(a, b, with_alpha(col, 0.22f), sp(0.5f));
                    char s[2] = {c, 0};
                    fr_text_c(dl, ui::F.cap, (a + b) * 0.5f, col, s);
                }
                y += cell + sp(0.5f);
            }
            ImGui::Dummy(ImVec2(cw, y - p.y));
        }
        if (!sess.empty()) fr_view_note(sess.c_str());
        if (has_last) {
            std::string ago = hubui::group::ago_text(lg_at, now);
            fr_view_game_row(lg_id, hubui::clean_game_title(lg_title.empty() ? "a game" : lg_title), "Last played together" + (ago.empty() ? std::string() : ", " + ago), "", sp(5.2f));
        }
    }

    /* top games */
    {
        fr_view_heading(self ? "YOUR TOP GAMES" : "TOP GAMES");
        std::vector<hubui::PlaytimeEntry> src;
        if (self) { for (const auto& g : fr_my_playtime()) src.push_back({g.key, g.title, g.minutes}); }
        else { auto it = fr_pt_entries().find(uid); if (it != fr_pt_entries().end()) src = it->second; }
        auto top = hubui::friend_top_games(src, 5);
        if (top.empty()) fr_view_note(self ? "Play something and it shows up here." : "No play time shared yet.");
        for (const auto& g : top) fr_view_game_row(g.key, g.title, "", g.hours, sp(4.4f));
    }

    /* games you both have */
    if (!self) {
        fr_view_heading("GAMES YOU BOTH HAVE");
        auto sh = fg_shared_with(uid);
        if (sh.empty()) fr_view_note("Nothing to compare yet.");
        const size_t kMax = 6;
        for (size_t i = 0; i < sh.size() && i < kMax; ++i) fr_view_game_row(sh[i].cid.empty() ? sh[i].key : sh[i].cid, hubui::clean_game_title(sh[i].title), "", "", sp(3.8f));
        if (sh.size() > kMax) fr_view_note(("+" + std::to_string(sh.size() - kMax) + " more").c_str());
    }

    /* yourself: rivals and rating */
    if (self) {
        fr_view_heading("YOUR STATS");
        rivals_draw_card();
    }

    /* settings and danger zone */
    if (!self) {
        fr_view_heading("SETTINGS FOR THIS FRIEND");
        if (fr_view_switch("watch", "Notify me when they come online", hubui::group::watch_has(A.st.watch_online, uid))) fr_toggle_watch(*fp);
        fr_view_heading("DANGER ZONE", with_alpha(ui::BAD, 0.9f));
        float bw = std::max(fr_view_button_w("Remove friend"), fr_view_button_w("Block"));
        if (fr_view_button("rm", "Remove friend", bw, false, true)) { ImGui::CloseCurrentPopup(); fr_confirm("remove", *fp); }
        ImGui::SameLine();
        if (fr_view_button("blk", "Block", bw, false, true)) { ImGui::CloseCurrentPopup(); fr_confirm("block", *fp); }
    }
    ImGui::Dummy(ImVec2(0, sp(1.f)));
    { static const bool shot_bottom = std::getenv("HUB_SHOT_VIEW_BOTTOM") != nullptr; if (shot_bottom) ImGui::SetScrollHereY(1.f); }   // screenshot aid: show the end of the view
    ImGui::PopStyleVar();
    ImGui::EndChild();

    /* close button, top right of the dialog (drawn last so it sits above the header) */
    ImGui::SetCursorScreenPos(ImVec2(win0.x + W - sp(2.f) - sp(4.f), win0.y + sp(1.25f)));
    if (ui::icon_button("view_close", ui::Icon::Close, sp(4.f), false, "Close (B)")) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

/* ---- profile editor (S1) ---- */
/* A ui::dialog (ui_sheet.h) under its old popup name: the title is pinned, the avatars / favourite game / status line scroll in the middle
 * on a short window or a big UI size, and Done stays put. Changes save as they are made; B / Esc close (the typed status line is kept
 * only by Done or by finishing the edit, as before). */
static bool g_prof_open = false;
static void fr_profile_modal() {
    if (FR.open_prof) { g_prof_open = true; FR.open_prof = false; FR.prof_buf_init = false; }
    ui::DialogOpts po;
    po.keep_id = true;
    if (ui::dialog_begin("Your profile##frprof", "Your profile", &g_prof_open, ui::DialogSize::Medium, po)) {
        hub::profile::Profile pr = fr_my_profile();
        if (!FR.prof_buf_init) { std::snprintf(FR.prof_status_buf, sizeof FR.prof_status_buf, "%s", pr.status.c_str()); FR.prof_buf_init = true; }
        bool changed = false;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImGui::TextUnformatted("Avatar");
        const float cell = sp(6.f);
        std::vector<std::string> opts{""};
        for (auto k : hub::profile::kConsoles) opts.push_back(std::string("c:") + k);
        if (!pr.fav_game.empty()) opts.push_back("g:" + pr.fav_game);
        const int per_row = hubui::dlg2b::cells_per_row(ImGui::GetContentRegionAvail().x, cell, sp(0.75f), 7);   // 7 a row, fewer when the dialog is narrow
        for (size_t i = 0; i < opts.size(); i++) {
            if (i % per_row) ImGui::SameLine(0, sp(0.75f));
            ImGui::PushID((int)i);
            ImVec2 p = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("av", ImVec2(cell, cell), ImGuiButtonFlags_EnableNav)) { pr.avatar = opts[i]; changed = true; shot_trace("prof-avatar", opts[i]); }   // EnableNav: the D-pad walks the cells, A picks
            bool sel = pr.avatar == opts[i];
            const bool pad_focus = ImGui::IsItemFocused() && ImGui::GetIO().NavVisible;   // the ring is for D-pad / keyboard focus only
            ImVec2 c = p + ImVec2(cell, cell) * 0.5f;
            if (ImGui::IsItemHovered() || sel) dl->AddCircle(c, cell * 0.5f + 1.f, sel ? ui::ACCENT : ui::HILITE, 24, sel ? 2.f : 1.f);
            if (pad_focus) { ui::focus_ring(dl, p, p + ImVec2(cell, cell), cell * 0.5f); if (g_headless) shot_trace_once("prof-avatar-focus", opts[i].empty() ? std::string("initial") : opts[i]); }
            if (opts[i].empty()) { fr_avatar_col(A.st.name); dl->AddCircleFilled(c, cell * 0.42f, fr_avatar_col(A.st.name), 24); fr_text_c(dl, ui::F.bold, c, IM_COL32_WHITE, std::string(1, hubnet::username_initial(A.st.name)).c_str()); }
            else fr_profile_avatar_disc(dl, c, cell * 0.42f, opts[i], ui::PANEL2);
            ImGui::PopID();
        }
        ImGui::Dummy(ImVec2(1, sp(1.f)));
        ImGui::TextUnformatted("Favourite game");
        std::string cur = "None";
        for (const auto& e : A.lib) if (e.key == pr.fav_game) cur = e.title;
        ImGui::SetNextItemWidth(std::min(sp(40.f), ImGui::GetContentRegionAvail().x));
        if (ImGui::BeginCombo("##favgame", cur.c_str())) {
            if (ImGui::Selectable("None", pr.fav_game.empty())) { pr.fav_game.clear(); if (pr.avatar.rfind("g:", 0) == 0) pr.avatar.clear(); changed = true; }
            for (const auto& e : A.lib) {
                if (e.key.size() > 36 || e.key.size() < 3) continue;
                if (ImGui::Selectable(e.title.c_str(), e.key == pr.fav_game)) { if (pr.avatar.rfind("g:", 0) == 0) pr.avatar = "g:" + e.key; pr.fav_game = e.key; changed = true; }
            }
            ImGui::EndCombo();
        }
        ImGui::Dummy(ImVec2(1, sp(0.75f)));
        ImGui::TextUnformatted("Status line");
        ImGui::SetNextItemWidth(std::min(sp(40.f), ImGui::GetContentRegionAvail().x));
        if (osk::input("##profstatus", "what are you playing?", FR.prof_status_buf, (int)hub::profile::kStatusMax + 1, ImGuiInputTextFlags_EnterReturnsTrue)) changed = true;
        if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
        if (changed) { pr.status = hub::profile::clean_status(FR.prof_status_buf); fr_my_profile_save(pr); }
        ImGui::Dummy(ImVec2(1, sp(0.75f)));
        ImGui::PushStyleColor(ImGuiCol_Text, ui::TEXT3);
        ImGui::TextWrapped("Friends see this on your row and in rooms.");
        ImGui::PopStyleColor();
        ui::dialog_buttons();
        if (ui::button("Done", ImVec2(sp(10.f), sp(3.5f)), true, true)) {
            pr.status = hub::profile::clean_status(FR.prof_status_buf);
            fr_my_profile_save(pr);
            g_prof_open = false;
        }
        ui::dialog_end();
    }
}

/* ---- reactions (S4) ---- */
std::string fr_line_key(const std::string& sender_uid, const std::string& text) {
    unsigned long long h = 1469598103934665603ULL;
    for (unsigned char ch : sender_uid + "|" + text) { h ^= ch; h *= 1099511628211ULL; }
    char b[24];
    std::snprintf(b, sizeof b, "%016llx", h);
    return b;
}
void fr_react_dm(const std::string& peer, const std::string& key, const std::string& code) {
    if (!hub::profile::valid_reaction(code)) return;
    hub::profile::Tally& t = FR.reacts[peer + "|" + key];
    bool on = !t.mine("me", code);
    t.set("me", code, on);
    if (!FR.fake) FR.cli.send_reaction(peer, key, code, on);
}

/* ---- DM attachments (Plan 4): a file a friend sent us, or one we sent ---- */
struct AttDl { int job = 0; bool started = false, done = false, ok = false, then_add = false; int pct = 0; std::string path, err; };
static std::map<std::string, AttDl> g_att;

static std::string att_path(const hubnet::Attach& a) {
    std::string id;
    for (char ch : a.id) if (std::isalnum((unsigned char)ch)) id += ch;
    namespace fsx = std::filesystem;
    if (id.rfind("fake", 0) == 0) return (fsx::temp_directory_path() / "rh_fake_attach" / (id + ".bmp")).u8string();
    std::string ext = a.kind == "shot" ? ".png" : a.kind == "state" ? ".state" : fsx::u8path(a.name).extension().u8string();
    if (ext.empty() || ext.size() > 8) ext = ".bin";
    return (fsx::u8path(hub::data_dir()) / "attach_cache" / (id + ext)).u8string();
}
static AttDl& att_get(const hubnet::Attach& a) {
    AttDl& d = g_att[a.id];
    if (d.path.empty()) {
        d.path = att_path(a);
        std::error_code ec;
        if (std::filesystem::exists(std::filesystem::u8path(d.path), ec)) d.started = d.done = d.ok = true;
        if (a.id == "fakeerr") { d.started = d.done = true; d.ok = false; d.err = "Cloud space is full right now. Try again later."; }
    }
    return d;
}
static void att_start(const hubnet::Attach& a, AttDl& d) {
    if (d.job || FR.fake) return;
    d.started = true; d.done = false; d.ok = false; d.err.clear();
    d.job = hub::attach::download(a, d.path);
}
static void att_poll(AttDl& d) {
    if (!d.job) return;
    hub::attach::Result r;
    if (!hub::attach::poll(d.job, &r)) { d.job = 0; return; }
    d.pct = r.percent;
    if (!r.done) return;
    d.done = true; d.ok = r.ok;
    d.err = r.ok ? std::string() : (r.error.empty() ? std::string("Couldn't download that file.") : r.error);
    hub::attach::forget(d.job);
    d.job = 0;
    if (r.ok && d.then_add) { d.then_add = false; hack_add_patch(d.path); }
}
static bool fr_is_queued(const hubnet::Message& m) {
    if (!m.mine) return false;
    return FR.fake ? g_fake_queued.count(m.id) > 0 : (FR.started && FR.cli.queued(m.id));
}
/* "Waiting to send" under one of my lines that sits in the outbox, with a Cancel link. */
static void fr_queued_tag(const hubnet::Message& m, float aw) {
    if (FR.cancelled_msgs.count(m.id)) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui::TEXT3);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + aw - ImGui::CalcTextSize("Not sent").x);
        ImGui::TextUnformatted("Not sent");
        ImGui::PopStyleColor();
        return;
    }
    if (!fr_is_queued(m)) return;
    ImGui::PushID(m.id.c_str());
    const char* lab = "Waiting to send";
    float w = ImGui::CalcTextSize(lab).x + ImGui::CalcTextSize("Cancel").x + sp(3.f);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, aw - w));
    ImGui::PushStyleColor(ImGuiCol_Text, ui::WARN);
    ImGui::TextUnformatted(lab);
    ImGui::PopStyleColor();
    ImGui::SameLine(0, sp(1.f));
    if (ImGui::SmallButton("Cancel")) {
        if (FR.fake) g_fake_queued.erase(m.id); else FR.cli.cancel_queued(m.id);
        FR.cancelled_msgs.insert(m.id);
    }
    ImGui::PopID();
}
static void fr_open_file(const std::string& path) {
#if RH_WIN
    ShellExecuteW(nullptr, L"open", std::filesystem::u8path(path).wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
    plat::proc::open_path(path);
#endif
}
/* One attachment line as a card. Pictures download themselves the first time they are drawn; a hack downloads when "Add this hack" is pressed. */
static void fr_attach_card(const hubnet::Message& m, int idx, float aw, ImDrawList* cdl) {
    const hubnet::Attach& a = m.attach;
    ImFont* bf = ui::F.body;
    float fs = bf->FontSize, pad = sp(1.25f);
    ImVec2 c = ImGui::GetCursorScreenPos();
    AttDl& d = att_get(a);
    att_poll(d);
    const bool recv = !m.mine, shot = a.kind == "shot", patch = a.kind == "patch";
    const bool expired = a.expires > 0 && a.expires < wall_ms() && !(d.done && d.ok);
    if (recv && shot && !d.started && !expired) att_start(a, d);
    const bool busy = d.job != 0;
    const bool has_btn = recv && !expired && (patch || (shot && (d.ok || !d.err.empty())) || !d.err.empty());
    float cwid = aw * 0.94f, thumb_w = std::min(sp(14.f), cwid * 0.36f), thumb_h = thumb_w * 0.58f;
    /* the text column decides the height: name, size, then up to 3 wrapped status lines */
    std::string st; ImU32 sc = ui::TEXT3;
    if (expired) { st = "Expired (files last 7 days)"; sc = ui::BAD; }
    else if (!d.err.empty()) { st = d.err; sc = ui::BAD; }
    else if (a.kind == "state") st = "Challenge file";
    else if (patch) st = busy ? "Downloading..." : "ROM hack patch";
    else if (m.mine) st = "Sent";
    const float tcol = cwid - pad * 2 - thumb_w - sp(1.25f);
    std::vector<std::string> slines;
    if (!st.empty()) slines = ui::wrap_lines(ui::F.cap, ui::F.cap->FontSize, st, tcol, 4);
    const float text_h = ui::F.bold->FontSize * 1.2f + fs * 1.3f + slines.size() * ui::F.cap->FontSize * 1.25f;
    float ch = pad * 2 + std::max(thumb_h, text_h) + (has_btn ? sp(1.f) + sp(3.f) : 0.f);
    float x0 = m.mine ? c.x + aw - cwid : c.x;
    ImVec2 q0(x0, c.y), q1(x0 + cwid, c.y + ch);
    cdl->AddRectFilled(q0, q1, ui::PANEL2, sp(1.75f));
    cdl->AddRect(q0, q1, with_alpha(ui::ACCENT, 0.4f), sp(1.75f), 0, 1.f);
    ImVec2 t0 = q0 + ImVec2(pad, pad), t1 = t0 + ImVec2(thumb_w, thumb_h);
    int tw = 0, th = 0;
    SDL_Texture* tex = (shot && d.ok) ? hubui::shot_thumb_tex(d.path, &tw, &th) : nullptr;
    if (tex) ui::draw_art(cdl, tex, tw, th, t0, t1, sp(0.75f));
    else {
        cdl->AddRectFilled(t0, t1, ui::BG, sp(0.75f));
        std::string lab = shot ? (recv ? (busy ? std::to_string(d.pct) + "%" : (d.err.empty() ? "Loading..." : "")) : "Picture") : patch ? "ROM HACK" : "FILE";
        if (!lab.empty()) fr_text_c(cdl, ui::F.cap, (t0 + t1) * 0.5f, ui::TEXT3, lab.c_str());
    }
    float tx = t1.x + sp(1.25f), tw2 = q1.x - pad - tx;
    cdl->AddText(ui::F.bold, ui::F.bold->FontSize, ImVec2(tx, t0.y - sp(0.25f)), ui::TEXT, ui::ellipsize(ui::F.bold, ui::F.bold->FontSize, a.name.empty() ? "file" : a.name, tw2).c_str());
    std::string sub = hub::attach::size_text(a.size) + ", " + fr_time(m.at);
    cdl->AddText(bf, fs, ImVec2(tx, t0.y + ui::F.bold->FontSize * 1.2f), ui::TEXT2, ui::ellipsize(bf, fs, sub, tw2).c_str());
    float ly = t0.y + ui::F.bold->FontSize * 1.2f + fs * 1.3f;
    for (auto& l : slines) { cdl->AddText(ui::F.cap, ui::F.cap->FontSize, ImVec2(tx, ly), sc, l.c_str()); ly += ui::F.cap->FontSize * 1.25f; }
    if (has_btn) {
        ImGui::PushID(idx + 200000);
        ImGui::SetCursorScreenPos(ImVec2(q0.x + pad, q1.y - pad - sp(3.f)));
        float bw = cwid - pad * 2;
        if (!d.err.empty()) {
            if (ui::button("Retry", ImVec2(bw, sp(3.f)), true, !busy)) att_start(a, d);
        } else if (patch) {
            if (ui::button(busy ? "Downloading..." : "Add this hack", ImVec2(bw, sp(3.f)), true, !busy)) {
                if (d.ok) hack_add_patch(d.path);
                else { d.then_add = true; att_start(a, d); }
            }
        } else if (shot) {
            if (ui::button("Open", ImVec2(bw, sp(3.f)), true, d.ok)) fr_open_file(d.path);
        }
        ImGui::PopID();
    }
    ImGui::SetCursorScreenPos(c);
    ImGui::Dummy(ImVec2(aw, ch + sp(1.f)));
}

/* ---- chat ---- */
void fr_chat_view(float cw) {
    const hubnet::Friend* f = fr_find(FR.chat_uid);
    if (!f) { FR.chat_uid.clear(); return; }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    hubui::FriendRow fr = fr_row(*f);
    long long now = wall_ms();
    {   // header
        ImVec2 p = ImGui::GetCursorScreenPos();
        float hh = sp(6.f);
        if (ui::icon_button("chat_back", ui::Icon::ChevronL, sp(4.f), false, "Back to friends")) FR.chat_uid.clear();
        fr_avatar(dl, ImVec2(p.x + sp(7.f), p.y + hh * 0.5f), sp(2.f), f->name, fr.state, ui::PANEL);
        float tx = p.x + sp(10.f), tw = cw - sp(10.f) - sp(21.f);   // room for "Plan a session" on the right
        dl->AddText(ui::F.bold, ui::F.bold->FontSize, ImVec2(tx, p.y + sp(0.75f)), ui::TEXT, ui::ellipsize(ui::F.bold, ui::F.bold->FontSize, f->name, tw).c_str());
        dl->AddText(ui::F.cap, ui::F.cap->FontSize, ImVec2(tx, p.y + sp(0.75f) + ui::F.bold->FontSize * 1.25f), ui::TEXT2,
                    ui::ellipsize(ui::F.cap, ui::F.cap->FontSize, hubui::friend_status_line(fr, now), tw).c_str());
        gn_plan_button(f->uid, ImVec2(p.x + cw - sp(21.f), p.y + sp(1.25f)), sp(3.5f));
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + hh));
        ImGui::Dummy(ImVec2(1, sp(0.5f)));
    }
    gn_plan_popup();
    float input_h = ImGui::GetFrameHeight() + sp(1.f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ui::BG);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, sp(1.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(sp(1.f), sp(1.f)));
    ImGui::BeginChild("##msgs", ImVec2(0, -input_h), ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened);
    ImDrawList* cdl = ImGui::GetWindowDrawList();
    const auto& msgs = fr_conv(FR.chat_uid);
    float aw = ImGui::GetContentRegionAvail().x;
    size_t first_unread = msgs.size() - std::min<size_t>(msgs.size(), (size_t)FR.chat_unread);
    int last_day = -1;
    ImFont* bf = ui::F.body;
    float fs = bf->FontSize, pad = sp(1.25f);
    if (msgs.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui::TEXT3);
        ImGui::TextWrapped("No messages yet. Say hello.");
        ImGui::PopStyleColor();
    }
    for (size_t i = 0; i < msgs.size(); ++i) {
        const hubnet::Message& m = msgs[i];
        ImVec2 c = ImGui::GetCursorScreenPos();
        int day = fr_day(m.at);
        if (day != last_day) {
            last_day = day;
            fr_text_c(cdl, ui::F.cap, ImVec2(c.x + aw * 0.5f, c.y + sp(1.f)), ui::TEXT3, fr_day_label(m.at).c_str());
            ImGui::Dummy(ImVec2(aw, sp(2.f)));
            c = ImGui::GetCursorScreenPos();
        }
        if (!m.mine && i == first_unread && FR.chat_unread > 0) {
            float ly = c.y + sp(1.f);
            std::string lab = "New messages";
            float lw = fr_tw(ui::F.cap, lab) + sp(2.f);
            cdl->AddLine(ImVec2(c.x, ly), ImVec2(c.x + aw * 0.5f - lw * 0.5f, ly), with_alpha(ui::BAD, 0.6f), 1.f);
            cdl->AddLine(ImVec2(c.x + aw * 0.5f + lw * 0.5f, ly), ImVec2(c.x + aw, ly), with_alpha(ui::BAD, 0.6f), 1.f);
            fr_text_c(cdl, ui::F.cap, ImVec2(c.x + aw * 0.5f, ly), ui::BAD, lab.c_str());
            ImGui::Dummy(ImVec2(aw, sp(2.f)));
            c = ImGui::GetCursorScreenPos();
        }
        std::string tm = fr_time(m.at);
        if (m.has_attach) {
            fr_attach_card(m, (int)i, aw, cdl);
            fr_queued_tag(m, aw);
            continue;
        }
        if (!m.card.empty()) {
            hubui::challenge_on_message(m);
            if (hubui::challenge_draw_card(m, aw * 0.94f)) { fr_queued_tag(m, aw); continue; }
        }
        if (m.invite) {
            float cwid = aw * 0.94f, ch = pad * 2 + sp(7.f) + (m.mine ? 0.f : sp(1.f) + sp(3.f));
            float x0 = m.mine ? c.x + aw - cwid : c.x;
            ImVec2 q0(x0, c.y), q1(x0 + cwid, c.y + ch);
            bool expired = hubui::invite_expired(m.inv.expires_at, now);
            cdl->AddRectFilled(q0, q1, ui::PANEL2, sp(1.75f));
            cdl->AddRect(q0, q1, with_alpha(ui::ACCENT, 0.4f), sp(1.75f), 0, 1.f);
            ImVec2 t0 = q0 + ImVec2(pad, pad);
            fr_game_thumb(cdl, m.inv.game_id, m.inv.game_title, t0, t0 + ImVec2(sp(7.f), sp(7.f)), sp(0.75f));
            float tx = t0.x + sp(8.5f), tw2 = q1.x - pad - tx;
            std::string gt = m.inv.game_title.empty() ? "a game" : m.inv.game_title;
            cdl->AddText(ui::F.bold, ui::F.bold->FontSize, ImVec2(tx, t0.y - sp(0.25f)), ui::TEXT, ui::ellipsize(ui::F.bold, ui::F.bold->FontSize, m.mine ? "You sent an invite" : "Room invite", tw2).c_str());
            cdl->AddText(bf, fs, ImVec2(tx, t0.y + ui::F.bold->FontSize * 1.2f), ui::TEXT2, ui::ellipsize(bf, fs, gt, tw2).c_str());
            std::string sub = tm + ", " + (expired ? "expired" : "room " + m.inv.lobby_code);
            cdl->AddText(ui::F.cap, ui::F.cap->FontSize, ImVec2(tx, t0.y + ui::F.bold->FontSize * 1.2f + fs * 1.25f), expired ? ui::BAD : ui::TEXT3, sub.c_str());
            if (!m.mine) {
                ImGui::PushID((int)i);
                ImGui::SetCursorScreenPos(ImVec2(q0.x + pad, q1.y - pad - sp(3.f)));
                if (ui::button("Join", ImVec2(cwid - pad * 2, sp(3.f)), true, !expired))
                    fr_join_lobby(m.inv.lobby_code, m.inv.game_id, m.inv.game_title, (fr_find(m.from) ? fr_find(m.from)->name : std::string()), m.inv.expires_at);
                ImGui::PopID();
            }
            ImGui::SetCursorScreenPos(c);
            ImGui::Dummy(ImVec2(aw, ch + sp(1.f)));
            continue;
        }
        auto lines = ui::wrap_lines(bf, fs, gn_display_text(m.text), aw * 0.78f - pad * 2, 60);
        float tw = fr_tw(ui::F.cap, tm);
        for (auto& l : lines) tw = std::max(tw, fr_tw(bf, l));
        float bw = tw + pad * 2, bh = pad * 2 + lines.size() * fs * 1.2f + ui::F.cap->FontSize + sp(0.25f);
        float x0 = m.mine ? c.x + aw - bw : c.x;
        ImVec2 q0(x0, c.y), q1(x0 + bw, c.y + bh);
        cdl->AddRectFilled(q0, q1, m.mine ? ui::mix(ui::ACCENT, ui::BG, 0.25f) : ui::PANEL2, sp(1.75f));
        float y = q0.y + pad;
        for (auto& l : lines) { cdl->AddText(bf, fs, ImVec2(q0.x + pad, y), m.mine ? IM_COL32_WHITE : ui::TEXT, l.c_str()); y += fs * 1.2f; }
        cdl->AddText(ui::F.cap, ui::F.cap->FontSize, ImVec2(q1.x - pad - fr_tw(ui::F.cap, tm), y + sp(0.125f)), m.mine ? IM_COL32(255, 255, 255, 170) : ui::TEXT3, tm.c_str());
        // reactions: click the bubble to pick one; the tally shows as little chips under it
        std::string lk = fr_line_key(m.from, m.text);
        hub::profile::Tally& tl = FR.reacts[FR.chat_uid + "|" + lk];
        ImGui::PushID((int)i + 100000);
        ImGui::SetCursorScreenPos(q0);
        bool bub_pressed = ImGui::InvisibleButton("bub", ImVec2(bw, bh), ImGuiButtonFlags_EnableNav);   // EnableNav: the D-pad can reach each line
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click to react");
        const bool bub_focus = ImGui::IsItemFocused() && A.pad_mode;
        if (bub_focus) {   // controller: A, X or Y on a focused line opens the reaction picker; D-pad picks, A sends, B closes
            ui::focus_ring(cdl, q0, q1, sp(1.75f));
            float hy = q0.y - (ui::F.cap->FontSize + sp(0.75f)) - sp(0.25f);
            ui::key_hint(cdl, ImVec2(q0.x, hy), true, "X", "", "React");
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) bub_pressed = true;   // left click / A already set it
        if (bub_pressed || (bub_focus && (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false)))) ImGui::OpenPopup("react");
        if (ImGui::BeginPopup("react")) {
            for (size_t ri = 0; ri < 6; ri++) {
                if (ri) ImGui::SameLine();
                bool mine = tl.mine("me", hub::profile::kReactions[ri]);
                if (ui::button(hub::profile::kReactionLabels[ri], ImVec2(sp(5.5f), sp(3.f)), mine, true)) { fr_react_dm(FR.chat_uid, lk, hub::profile::kReactions[ri]); ImGui::CloseCurrentPopup(); }
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();
        float chip_h = 0;
        {
            float cx = x0;
            for (size_t ri = 0; ri < 6; ri++) {
                int n = tl.count(hub::profile::kReactions[ri]);
                if (n <= 0) continue;
                std::string lab = std::string(hub::profile::kReactionLabels[ri]) + (n > 1 ? " " + std::to_string(n) : std::string());
                float w = fr_tw(ui::F.cap, lab) + sp(1.5f);
                chip_h = ui::F.cap->FontSize + sp(0.75f);
                ImVec2 a0(cx, q1.y + sp(0.25f)), a1(cx + w, q1.y + sp(0.25f) + chip_h);
                bool mine = tl.mine("me", hub::profile::kReactions[ri]);
                cdl->AddRectFilled(a0, a1, mine ? ui::mix(ui::ACCENT, ui::BG, 0.45f) : ui::PANEL3, chip_h * 0.5f);
                fr_text_c(cdl, ui::F.cap, (a0 + a1) * 0.5f, ui::TEXT, lab.c_str());
                cx += w + sp(0.4f);
            }
            if (chip_h > 0) chip_h += sp(0.5f);
        }
        ImGui::SetCursorScreenPos(ImVec2(c.x, q1.y));
        ImGui::Dummy(ImVec2(aw, chip_h + sp(0.75f)));
        fr_queued_tag(m, aw);
    }
    if (msgs.size() != FR.chat_seen) { ImGui::SetScrollHereY(1.f); FR.chat_seen = msgs.size(); }
    if (fr_panel_shown() && fr_unread(FR.chat_uid) > 0) fr_mark_read(FR.chat_uid);
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();

    ImGui::SetNextItemWidth(cw - sp(9.f));
    std::string hint = "Message " + f->name;
    bool enter = osk::input("##fmsg", hint.c_str(), FR.chat_buf, 500, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine(0, sp(0.75f));
    bool send = ui::button("Send", ImVec2(sp(8.25f), ImGui::GetFrameHeight()), true, FR.chat_buf[0] != 0);
    if ((enter || send) && FR.chat_buf[0]) {
        std::string t = FR.chat_buf;
        FR.chat_buf[0] = 0;
        if (FR.fake) {
            hubnet::Message m;
            m.id = std::to_string(wall_ms()); m.from = "me"; m.to = FR.chat_uid; m.mine = true; m.text = t; m.at = wall_ms();
            FR.f_conv[FR.chat_uid].push_back(m);
        } else FR.cli.send_message(FR.chat_uid, t);
        if (!A.pad_mode) ImGui::SetKeyboardFocusHere(-1);
    }
}

/* ---- the panel ---- */
/* ---- game night card: its controller entry in the Friends list ----
 * The card (fr_draw_toasts) is a toast in its own window that never takes the focus, so a controller could not reach Host / Join. While
 * it is up, the list shows one focusable row for it (with a focus ring); A or a click opens a small ui::dialog with exactly the card's
 * actions, Host or Join, and Dismiss. B closes that dialog and does nothing. Start keeps its meaning (join an invite / the panel). */
static int g_gn_dlg_notif = 0;      // Notif id whose dialog is up
static bool g_gn_dlg_open = false;

static bool fr_night_card_up(const Notif& n) {
    return hubui::dlg2b::night_card_up(!n.night_id.empty(), n.done, n.toast, ImGui::GetTime() - n.t0);
}

static void fr_night_rows(float lw) {
    bool any = false;
    for (const Notif& n : FR.notifs) {
        if (!fr_night_card_up(n)) continue;
        std::string tt, ss;
        const char* act = "Host";
        if (!gn_card_info(n.night_id, &tt, &ss, &act)) continue;   // over: the toast drops it this frame
        if (!any) { fr_section("GAME NIGHT"); any = true; }
        ImGui::PushID(n.id);
        const float h = sp(6.f);
        const ImVec2 p0 = ImGui::GetCursorScreenPos(), p1(p0.x + lw, p0.y + h);
        const bool hit = ImGui::InvisibleButton("##gnrow", ImVec2(lw, h), ImGuiButtonFlags_EnableNav);
        const bool focus = ImGui::IsItemFocused() && ImGui::GetIO().NavVisible;   // the ring is for D-pad / keyboard focus only
        const bool show = focus || ImGui::IsItemHovered();
        ImDrawList* ldl = ImGui::GetWindowDrawList();
        if (show) ldl->AddRectFilled(p0, p1, ui::PANEL2, sp(1.5f));
        fr_avatar(ldl, ImVec2(p0.x + sp(3.f), p0.y + h * 0.5f), sp(2.f), n.name, hubui::FS_Online, show ? ui::PANEL2 : ui::PANEL);
        ui::icon(ldl, ui::Icon::ChevronR, ImVec2(p1.x - sp(2.f), p0.y + h * 0.5f), sp(2.f), ui::TEXT3);   // opens a choice
        const float tx = p0.x + sp(6.f), tw = std::max(sp(6.f), p1.x - sp(4.f) - tx);
        ldl->AddText(ui::F.bold, ui::F.bold->FontSize, ImVec2(tx, p0.y + sp(0.75f)), ui::TEXT, ui::ellipsize(ui::F.bold, ui::F.bold->FontSize, tt, tw).c_str());
        ldl->AddText(ui::F.cap, ui::F.cap->FontSize, ImVec2(tx, p0.y + sp(0.75f) + ui::F.bold->FontSize * 1.25f), ui::TEXT2, ui::ellipsize(ui::F.cap, ui::F.cap->FontSize, ss, tw).c_str());
        if (focus) {
            ui::focus_ring(ldl, p0, p1, sp(1.5f));
            if (g_headless) shot_trace_once("gn-card-focus", n.night_id);   // QA trace (HUB_SHOT_TRACE)
        }
        if (hit) { g_gn_dlg_notif = n.id; g_gn_dlg_open = true; shot_trace("gn-card-open", n.night_id); }
        ImGui::PopID();
    }
    if (any) ImGui::Dummy(ImVec2(0, sp(0.5f)));
}

/* The small dialog the row opens (drawn inside the Friends panel window, like the other panel dialogs). */
static void fr_night_card_dialog() {
    Notif* n = nullptr;
    std::string tt, ss;
    const char* act = "Host";
    if (g_gn_dlg_open) {
        for (Notif& x : FR.notifs) if (x.id == g_gn_dlg_notif) { n = &x; break; }
        if (!n || !fr_night_card_up(*n) || !gn_card_info(n->night_id, &tt, &ss, &act)) { n = nullptr; g_gn_dlg_open = false; }   // the card went away: close, do nothing
    }
    if (!ui::dialog_begin("gn_card", tt.c_str(), &g_gn_dlg_open, ui::DialogSize::Small)) return;
    if (!n) { g_gn_dlg_open = false; ui::dialog_end(); return; }   // (not reached: no card means the dialog was closed above)
    ImGui::TextWrapped("%s", ss.c_str());
    ui::dialog_buttons();
    const std::string id = n->night_id;
    if (ui::button(act, ImVec2(std::max(sp(14.f), ui::dialog_button_w(act)), sp(5.f)), true)) {   // the card's first button: Host or Join
        shot_trace("gn-card-act", std::string(act) + " " + id);
        n->done = true;   // as the card does (before the action, which may add notifications)
        g_gn_dlg_open = false;
        gn_card_action(id);
    }
    ui::dialog_same_line(std::max(sp(14.f), ui::dialog_button_w("Dismiss")));
    if (ui::button("Dismiss", ImVec2(std::max(sp(14.f), ui::dialog_button_w("Dismiss")), sp(5.f)))) {
        shot_trace("gn-card-dismiss", id);
        n->done = true;
        g_gn_dlg_open = false;
        gn_card_dismiss(id);
    }
    ui::dialog_end();
}

void fr_draw_panel(float disp_w, float disp_h) {
    float pw = fr_panel_w(disp_w);
    float shown = FR.panel_t;
    FR.panel_focused = false;
    if (shown <= 0.002f) return;
    if (FR.want_focus) { ImGui::SetNextWindowFocus(); FR.want_focus = false; }
    ImGui::SetNextWindowPos(ImVec2(disp_w - pw * shown, 0));
    ImGui::SetNextWindowSize(ImVec2(pw, disp_h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(sp(1.75f), sp(2.f)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ui::PANEL);
    bool open = ImGui::Begin("##friends", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    if (!open) { ImGui::End(); return; }
    FR.panel_focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 wp = ImGui::GetWindowPos();
    dl->AddLine(wp, wp + ImVec2(0, disp_h), ui::HAIRLINE, 1.f);
    float cw = ImGui::GetContentRegionAvail().x;
    long long now = wall_ms();

    if (!FR.chat_uid.empty()) {
        fr_chat_view(cw);
    } else {
        // title row
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::PushFont(ui::F.h2);
        dl->AddText(ui::F.h2, ui::F.h2->FontSize, ImVec2(p.x + sp(0.5f), p.y), ui::TEXT, "Friends");
        ImGui::PopFont();
        ImGui::SetCursorScreenPos(ImVec2(p.x + cw - sp(4.f), p.y - sp(0.5f)));
        if (ui::icon_button("fr_close", ui::Icon::Close, sp(4.f), false, "Hide (Esc)")) { A.st.show_friends = false; mark_dirty(); }
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + sp(4.25f)));

        // identity card
        {
            ImVec2 c0 = ImGui::GetCursorScreenPos();
            float ch = sp(9.f);
            dl->AddRectFilled(c0, c0 + ImVec2(cw, ch), ui::PANEL2, sp(1.75f));
            dl->AddRect(c0, c0 + ImVec2(cw, ch), ui::HAIRLINE, sp(1.75f), 0, 1.f);
            fr_avatar(dl, c0 + ImVec2(sp(3.f), ch * 0.5f), sp(2.25f), A.st.name, fr_connected() ? hubui::FS_Online : hubui::FS_Offline, ui::PANEL2);
            ImGui::SetCursorScreenPos(c0 + ImVec2(sp(0.5f), ch * 0.5f - sp(2.5f)));
            if (ImGui::InvisibleButton("myprof", ImVec2(sp(5.f), sp(5.f)), ImGuiButtonFlags_EnableNav)) { shot_trace("myprof-open", ""); fr_view_profile(""); }   // EnableNav: the D-pad reaches your avatar, A opens your profile
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Your profile");
            if (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible) {   // the ring is for D-pad / keyboard focus only (a click also sets focus)
                ui::focus_ring(dl, ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), sp(2.5f));
                if (g_headless) shot_trace_once("myprof-focus", "");   // QA trace (HUB_SHOT_TRACE)
            }
            const float cbw = std::max(sp(7.25f), fr_tw(ui::F.bold, "Copy") + sp(3.5f)), cbx = c0.x + cw - sp(1.25f) - cbw;   // the Copy button is reserved first; text gets what is left
            float tx = c0.x + sp(6.5f), tw = std::max(sp(6.f), cbx - sp(1.f) - tx);
            dl->AddText(ui::F.bold, ui::F.bold->FontSize, ImVec2(tx, c0.y + sp(1.25f)), ui::TEXT, ui::ellipsize(ui::F.bold, ui::F.bold->FontSize, A.st.name, tw).c_str());
            std::string code = fr_my_code().empty() ? "..." : fr_my_code();
            dl->AddText(ui::F.body, ui::F.body->FontSize, ImVec2(tx, c0.y + sp(1.25f) + ui::F.bold->FontSize * 1.25f), ui::mix(ui::ACCENT, ui::HILITE, 0.55f), ui::ellipsize(ui::F.body, ui::F.body->FontSize, code, tw).c_str());
            ImU32 dc = fr_connected() ? ui::GOOD : ui::WARN;
            dl->AddCircleFilled(ImVec2(tx + sp(0.5f), c0.y + ch - sp(1.75f)), sp(0.45f), dc, 10);
            {   const std::string mps = fr_my_profile().status;
                dl->AddText(ui::F.cap, ui::F.cap->FontSize, ImVec2(tx + sp(1.5f), c0.y + ch - sp(1.75f) - ui::F.cap->FontSize * 0.5f), ui::TEXT2,
                            ui::ellipsize(ui::F.cap, ui::F.cap->FontSize, fr_status_text() + (mps.empty() ? std::string() : ", " + mps), tw - sp(1.5f)).c_str()); }
            ImGui::SetCursorScreenPos(ImVec2(cbx, c0.y + (ch - sp(3.5f)) * 0.5f));
            if (ui::button("Copy", ImVec2(cbw, sp(3.5f)), false, !fr_my_code().empty())) {
                SDL_SetClipboardText(fr_my_code().c_str());
                set_toast("Friend code copied.", true, 3.0);
            }
            ImGui::SetCursorScreenPos(ImVec2(c0.x, c0.y + ch + sp(0.75f)));
        }
        ImGui::Dummy(ImVec2(0, sp(0.25f)));

        // a status with no way out on its own: say what to do next
        if (!fr_connected() && (FR.started || g_shot_status)) {
            bool acct = false;
            const std::string next = hubnet::status_next_step(fr_status_text(), &acct);
            if (!next.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, ui::TEXT2);
                ImGui::PushTextWrapPos(0.f);
                ImGui::TextUnformatted(next.c_str());
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();
                if (acct && ui::button("Open account settings", ImVec2(fr_tw(ui::F.bold, "Open account settings") + sp(4.f), sp(3.5f)), true)) settings_open(hubui::ST_Account);
                ImGui::Dummy(ImVec2(0, sp(0.5f)));
            }
        }

        // add friend
        {
            const float abw = std::max(sp(8.f), fr_tw(ui::F.bold, "Add") + sp(4.f));   // the Add button is reserved first; the box gets the rest
            ImGui::SetNextItemWidth(cw - abw - sp(1.f));
            bool enter = osk::input("##addf", "Username or RH-XXXX-XXXX", FR.add_buf, sizeof FR.add_buf, ImGuiInputTextFlags_EnterReturnsTrue, osk::Kind::Text);
            ImGui::SameLine(0, sp(0.75f));
            bool add = ui::button("Add", ImVec2(abw, ImGui::GetFrameHeight()), true, FR.add_buf[0] != 0);
            if ((enter || add) && FR.add_buf[0]) {
                const std::string typed = hubnet::username_trim(FR.add_buf);
                const bool is_code = hubnet::username_looks_like_code(typed);
                std::string code = is_code ? hubui::normalize_friend_code(typed) : std::string();
                if (is_code && code.empty()) { FR.add_msg = "That doesn't look like a friend code (RH-XXXX-XXXX)."; FR.add_msg_until = ImGui::GetTime() + 6; }
                else if (!is_code && !hubnet::username_ok(typed)) { FR.add_msg = "That doesn't look like a username (3-20 characters; letters, numbers, spaces and most symbols) or a friend code."; FR.add_msg_until = ImGui::GetTime() + 6; }
                else if (is_code ? code == fr_my_code() : hubnet::username_fold_key(typed) == hubnet::username_fold_key(A.st.name)) { FR.add_msg = is_code ? "That is your own code." : "That is your own username."; FR.add_msg_until = ImGui::GetTime() + 6; }
                else {
                    if (!FR.fake) { if (is_code) FR.cli.add_friend(code); else FR.cli.add_friend_username(typed); }
                    FR.add_msg = (!FR.fake && !fr_connected()) ? std::string("Offline. Will send when connected.") : "Friend request sent to " + (is_code ? code : typed) + ".";
                    FR.add_msg_until = ImGui::GetTime() + 5;
                    FR.add_buf[0] = 0;
                }
            }
            if (ImGui::GetTime() < FR.add_msg_until) {
                bool bad = FR.add_msg.find("sent") == std::string::npos;
                ImGui::PushStyleColor(ImGuiCol_Text, bad ? ui::BAD : ui::GOOD);
                ImGui::PushTextWrapPos(0.f);
                ImGui::TextUnformatted(FR.add_msg.c_str());
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();
            }
        }
        ImGui::Dummy(ImVec2(0, sp(0.5f)));

        // list
        ImGui::PushStyleColor(ImGuiCol_ChildBg, 0);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::BeginChild("##frlist", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        float lw = ImGui::GetContentRegionAvail().x - sp(0.5f);
        fr_night_rows(lw);   // a game night card that is up: reachable with the D-pad here
        std::vector<hubnet::Request> in = fr_incoming(), out = fr_outgoing();
        if (!in.empty() || !out.empty()) {
            fr_section("REQUESTS " + std::to_string(in.size() + out.size()));
            for (auto& r : in) {
                ImGui::PushID(("in" + r.uid).c_str());
                ImVec2 p0 = ImGui::GetCursorScreenPos();
                float h = sp(6.f);
                ImDrawList* ldl = ImGui::GetWindowDrawList();
                fr_avatar(ldl, ImVec2(p0.x + sp(3.f), p0.y + h * 0.5f), sp(2.f), r.name, hubui::FS_Online, ui::PANEL);
                ldl->AddText(ui::F.bold, ui::F.bold->FontSize, ImVec2(p0.x + sp(6.f), p0.y + sp(0.75f)), ui::TEXT, ui::ellipsize(ui::F.bold, ui::F.bold->FontSize, r.name, lw - sp(22.f)).c_str());
                ldl->AddText(ui::F.cap, ui::F.cap->FontSize, ImVec2(p0.x + sp(6.f), p0.y + sp(0.75f) + ui::F.bold->FontSize * 1.25f), ui::TEXT3, "Friend request");
                float bh = sp(3.f), by = p0.y + (h - bh) * 0.5f, pwid = 0;
                float x = p0.x + lw;
                float w2 = fr_tw(ui::F.bold, "Decline") + sp(2.5f);
                if (fr_pill_button("dec", "Decline", ImVec2(x - w2, by), bh, false, true, &pwid)) { fr_trace("decline", r.uid); if (!FR.fake) FR.cli.decline(r.uid); else FR.f_in.clear(); }
                x -= pwid + sp(0.5f);
                float w3 = fr_tw(ui::F.bold, "Accept") + sp(2.5f);
                if (fr_pill_button("acc", "Accept", ImVec2(x - w3, by), bh, true, true, &pwid)) fr_accept(r.uid, r.name);
                ImGui::SetCursorScreenPos(p0);
                ImGui::Dummy(ImVec2(lw, h));
                ImGui::PopID();
            }
            for (auto& r : out) {
                ImGui::PushID(("out" + r.uid).c_str());
                ImVec2 p0 = ImGui::GetCursorScreenPos();
                float h = sp(6.f);
                ImDrawList* ldl = ImGui::GetWindowDrawList();
                std::string nm = r.name.empty() ? r.code : r.name;
                fr_avatar(ldl, ImVec2(p0.x + sp(3.f), p0.y + h * 0.5f), sp(2.f), nm, hubui::FS_Offline, ui::PANEL);
                ldl->AddText(ui::F.bold, ui::F.bold->FontSize, ImVec2(p0.x + sp(6.f), p0.y + sp(0.75f)), ui::TEXT2, ui::ellipsize(ui::F.bold, ui::F.bold->FontSize, nm, lw - sp(14.f)).c_str());
                ldl->AddText(ui::F.cap, ui::F.cap->FontSize, ImVec2(p0.x + sp(6.f), p0.y + sp(0.75f) + ui::F.bold->FontSize * 1.25f), ui::TEXT3, "request sent");
                float bh = sp(3.f), pwid = 0, w2 = fr_tw(ui::F.bold, "Cancel") + sp(2.5f);
                if (fr_pill_button("can", "Cancel", ImVec2(p0.x + lw - w2, p0.y + (h - bh) * 0.5f), bh, false, true, &pwid)) { if (!FR.fake) FR.cli.cancel(r.uid); else FR.f_out.clear(); }
                ImGui::SetCursorScreenPos(p0);
                ImGui::Dummy(ImVec2(lw, h));
                ImGui::PopID();
            }
            ImGui::Dummy(ImVec2(0, sp(0.5f)));
        }
        std::vector<hubui::FriendRow> rows;
        for (auto& f : fr_friends()) rows.push_back(fr_row(f));
        hubui::FriendGroups g = hubui::group_friends(rows);
        const auto& fl = fr_friends();
        if (!FR.d_stale.empty()) {   // identities the server confirmed were replaced by a newer one
            ImGui::PushStyleColor(ImGuiCol_Text, ui::TEXT3);
            ImGui::PushTextWrapPos(lw);
            std::string names;
            for (auto& f : FR.d_stale) names += (names.empty() ? "" : ", ") + f.name;
            ImGui::TextUnformatted(("These are old accounts of people also listed under a newer one: " + names + ". Merge?").c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
            ImVec2 bp = ImGui::GetCursorScreenPos();
            float bh = sp(3.f), pw = 0;
            if (fr_pill_button("merge", "Merge", bp, bh, true, true, &pw)) {
                for (auto& f : FR.d_stale) {
                    if (FR.fake) { for (size_t i = 0; i < FR.f_friends.size(); ++i) if (FR.f_friends[i].uid == f.uid) { FR.f_friends.erase(FR.f_friends.begin() + i); break; } }
                    else FR.cli.remove_friend(f.uid);
                }
                FR.d_frame = -1;
            }
            if (fr_pill_button("keepboth", "Keep both", ImVec2(bp.x + pw + sp(1.f), bp.y), bh, false, true, nullptr)) { FR.show_dupes = true; FR.d_frame = -1; }
            ImGui::Dummy(ImVec2(0, bh + sp(1.f)));
        }
        if (!FR.d_ask.empty()) {   // guesses only: one person at a time, never a bulk removal
            const hubnet::Friend af = FR.d_ask[0];   // copy: the list is rebuilt when we act
            long long now_ms = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            long long seen_ms = std::max(af.status.updated, af.since);
            ImGui::PushStyleColor(ImGuiCol_Text, ui::TEXT3);
            ImGui::PushTextWrapPos(lw);
            ImGui::TextUnformatted(("Remove the old '" + af.name + "' (last seen " + (seen_ms > 0 ? hubui::format_ago_ms(now_ms, seen_ms) : std::string("a while ago")) +
                                    ")? Another friend with the same name was seen more recently. They may be a different person.").c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
            ImVec2 bp = ImGui::GetCursorScreenPos();
            float bh = sp(3.f), pw = 0;
            if (fr_pill_button("askrm", "Remove", bp, bh, true, true, &pw)) {
                if (FR.fake) { for (size_t i = 0; i < FR.f_friends.size(); ++i) if (FR.f_friends[i].uid == af.uid) { FR.f_friends.erase(FR.f_friends.begin() + i); break; } }
                else FR.cli.remove_friend(af.uid);
                FR.d_frame = -1;
            }
            if (fr_pill_button("askkeep", "Keep", ImVec2(bp.x + pw + sp(1.f), bp.y), bh, false, true, nullptr)) { FR.kept_uids.insert(af.uid); FR.d_frame = -1; }
            ImGui::Dummy(ImVec2(0, bh + sp(1.f)));
        }
        if (!g.online.empty()) {
            fr_section("ONLINE " + std::to_string(g.online.size()));
            for (int i : g.online) fr_friend_row(fl[i], rows[i], lw, now);
        }
        if (!g.offline.empty()) {
            ImGui::Dummy(ImVec2(0, sp(0.5f)));
            fr_section("OFFLINE " + std::to_string(g.offline.size()));
            for (int i : g.offline) fr_friend_row(fl[i], rows[i], lw, now);
        }
        if (fl.empty()) {
            ImGui::Dummy(ImVec2(0, sp(1.f)));
            ImGui::PushStyleColor(ImGuiCol_Text, ui::TEXT3);
            ImGui::PushTextWrapPos(lw);
            ImGui::TextUnformatted("No friends yet. Share your friend code, or paste a friend's code above to send a request. Friends can see when you're online, message you and invite you to their room.");
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
        }
        ImGui::EndChild();
    }

    fr_profile_modal();
    fr_view_modal();

    // remove / block confirmation: a ui::dialog under its old popup name. The first button (Remove / Block) keeps the default focus it
    // always had; B / Esc close it and do nothing.
    static bool conf_open = false;
    if (FR.confirm_open) { conf_open = true; FR.confirm_open = false; }
    ui::DialogOpts co;
    co.keep_id = true;
    if (ui::dialog_begin("Are you sure?##frconf", "Are you sure?", &conf_open, ui::DialogSize::Small, co)) {
        bool block = FR.confirm_kind == "block";
        ImGui::TextWrapped("%s", (std::string(block ? "Block " : "Remove ") + FR.confirm_name + (block ? "? They will be removed from your friends and can't contact you." : " from your friends?")).c_str());
        ui::dialog_buttons();
        if (ui::button(block ? "Block" : "Remove", ImVec2(sp(14.f), sp(5.f)), true)) {
            if (FR.fake) {
                for (size_t i = 0; i < FR.f_friends.size(); ++i) if (FR.f_friends[i].uid == FR.confirm_uid) { FR.f_friends.erase(FR.f_friends.begin() + i); break; }
            } else if (block) FR.cli.block(FR.confirm_uid);
            else FR.cli.remove_friend(FR.confirm_uid);
            if (FR.chat_uid == FR.confirm_uid) FR.chat_uid.clear();
            conf_open = false;
        }
        ui::dialog_same_line(sp(14.f));
        if (ui::button("Cancel", ImVec2(sp(14.f), sp(5.f)))) conf_open = false;
        ui::dialog_end();
    }

    fr_night_card_dialog();
    ImGui::End();
}

/* Back / Esc: chat -> list -> hide. Returns true when consumed. */
bool fr_handle_back() {
    if (!A.st.show_friends || !FR.panel_focused) return false;
    if (!FR.chat_uid.empty()) FR.chat_uid.clear();
    else { A.st.show_friends = false; mark_dirty(); ImGui::SetWindowFocus("##root"); A.nav_seed = true; A.page_focus_req = true; }
    return true;
}

/* ---- invite picker (Play Online room page) ---- */
void fr_invite_button_and_picker(float btn_w, float btn_h, bool icon_only) {
    int online = 0;
    for (auto& f : fr_friends()) if (f.online()) ++online;
    bool can = fr_in_my_room();
    if (ui::button(icon_only ? "##invite_plus" : "Invite friends", ImVec2(icon_only ? btn_h : btn_w, btn_h), true, can, ui::Icon::Plus) || (FR.open_picker && can)) {
        FR.pick.clear();
        ImGui::OpenPopup("Invite friends##picker");
        FR.open_picker = false;
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && !can) ImGui::SetTooltip("Waiting for the room to connect.");
    else if (icon_only && ImGui::IsItemHovered()) ImGui::SetTooltip("Invite friends");
    ImVec2 ds = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(sp(60.f), ds.x * 0.92f), std::min(sp(72.f), ds.y * 0.86f)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(sp(2.5f), sp(2.5f)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, sp(2.5f));
    bool open = ImGui::BeginPopupModal("Invite friends##picker", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
    ImGui::PopStyleVar(2);
    if (!open) return;
    if (ui::modal_back()) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
    hubnet::Invite inv = fr_make_invite();
    float cw = ImGui::GetContentRegionAvail().x;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    {   // game summary
        ImVec2 p = ImGui::GetCursorScreenPos();
        float hh = sp(7.f);
        dl->AddRectFilled(p, p + ImVec2(cw, hh), ui::PANEL2, sp(1.5f));
        fr_game_thumb(dl, inv.game_id, inv.game_title, p + ImVec2(sp(1.f), sp(1.f)), p + ImVec2(sp(6.f), hh - sp(1.f)), sp(0.75f));
        dl->AddText(ui::F.bold, ui::F.bold->FontSize, p + ImVec2(sp(7.5f), sp(1.25f)), ui::TEXT, inv.game_title.empty() ? "No game picked yet" : inv.game_title.c_str());
        dl->AddText(ui::F.cap, ui::F.cap->FontSize, p + ImVec2(sp(7.5f), sp(1.25f) + ui::F.bold->FontSize * 1.3f), ui::TEXT2, ("Room " + A.code + ". Invites expire in 30 min.").c_str());
        ImGui::Dummy(ImVec2(cw, hh + sp(1.f)));
    }
    std::vector<hubui::FriendRow> rows;
    for (auto& f : fr_friends()) rows.push_back(fr_row(f));
    hubui::FriendGroups g = hubui::group_friends(rows);
    const auto& fl = fr_friends();
    float foot = sp(8.f);
    ImGui::BeginChild("##pick", ImVec2(0, -foot), ImGuiChildFlags_NavFlattened);
    ImDrawList* cdl = ImGui::GetWindowDrawList();
    float lw = ImGui::GetContentRegionAvail().x - sp(0.5f);
    if (g.online.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui::TEXT3);
        ImGui::PushTextWrapPos(lw);
        ImGui::TextUnformatted(fl.empty() ? "You have no friends yet. Add some from the friends panel, then invite them here."
                                          : "None of your friends are online right now. Share the room code instead, or invite them later.");
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
    for (int i : g.online) {
        const hubnet::Friend& f = fl[i];
        bool in_room = f.status.lobby_code == A.code;
        ImGui::PushID(f.uid.c_str());
        float h = sp(6.5f);
        ImVec2 p0 = ImGui::GetCursorScreenPos(), p1(p0.x + lw, p0.y + h);
        ImGui::BeginDisabled(in_room);
        bool clicked = ImGui::InvisibleButton("row", ImVec2(lw, h), ImGuiButtonFlags_EnableNav);
        bool hov = ImGui::IsItemHovered(), focus = ImGui::IsItemFocused() && ImGui::GetIO().NavVisible;
        ImGui::EndDisabled();
        bool sel = FR.pick.count(f.uid) > 0;
        if (clicked) { if (sel) FR.pick.erase(f.uid); else FR.pick.insert(f.uid); sel = !sel; }
        cdl->AddRectFilled(p0, p1, sel ? with_alpha(ui::ACCENT, 0.2f) : (hov || focus ? ui::PANEL2 : ui::PANEL), sp(1.5f));
        if (sel) cdl->AddRect(p0, p1, with_alpha(ui::ACCENT, 0.7f), sp(1.5f), 0, 1.5f);
        fr_avatar(cdl, ImVec2(p0.x + sp(3.f), p0.y + h * 0.5f), sp(2.f), f.name, rows[i].state, sel ? ui::PANEL2 : ui::PANEL);
        float tx = p0.x + sp(6.f), tw = lw - sp(11.f);
        cdl->AddText(ui::F.bold, ui::F.bold->FontSize, ImVec2(tx, p0.y + sp(1.25f)), ui::TEXT, ui::ellipsize(ui::F.bold, ui::F.bold->FontSize, f.name, tw).c_str());
        cdl->AddText(ui::F.cap, ui::F.cap->FontSize, ImVec2(tx, p0.y + sp(1.25f) + ui::F.bold->FontSize * 1.25f), in_room ? ui::GOOD : ui::TEXT2,
                     ui::ellipsize(ui::F.cap, ui::F.cap->FontSize, in_room ? "Already in your room" : hubui::friend_status_line(rows[i], wall_ms()), tw).c_str());
        ImVec2 bc(p1.x - sp(3.f), p0.y + h * 0.5f);
        if (in_room) ui::icon(cdl, ui::Icon::Check, bc, sp(2.5f), ui::GOOD);
        else {
            cdl->AddCircle(bc, sp(1.25f), sel ? ui::ACCENT : ui::TEXT3, 20, 2.f);
            if (sel) { cdl->AddCircleFilled(bc, sp(1.25f), ui::ACCENT, 20); ui::icon(cdl, ui::Icon::Check, bc, sp(1.9f), IM_COL32_WHITE); }
        }
        if (focus) ui::focus_ring(cdl, p0, p1, sp(1.5f));
        ImGui::Dummy(ImVec2(0, sp(0.5f)));
        ImGui::PopID();
    }
    int off = (int)g.offline.size();
    if (off > 0 && !g.online.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui::TEXT3);
        ImGui::Text("%d friend%s offline", off, off == 1 ? " is" : "s are");
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();
    ImGui::Dummy(ImVec2(0, sp(0.75f)));
    int n = (int)FR.pick.size();
    std::string lab = n ? "Send invite (" + std::to_string(n) + ")" : "Send invite";
    if (ui::button(lab.c_str(), ImVec2(sp(20.f), sp(5.f)), true, n > 0)) {
        fr_invite_uids(std::vector<std::string>(FR.pick.begin(), FR.pick.end()));
        FR.pick.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ui::button("Cancel", ImVec2(sp(12.f), sp(5.f)))) ImGui::CloseCurrentPopup();
    if (!g.online.empty()) {
        ImGui::SameLine();
        if (ui::button("Select all", ImVec2(sp(12.f), sp(5.f)))) {
            for (int i : g.online) if (fl[i].status.lobby_code != A.code) FR.pick.insert(fl[i].uid);
        }
    }
    ImGui::EndPopup();
}

/* ---- Home: "Friends are playing" ---- */
bool fr_home_shelf(float avail, float tw, float th, float gap, float bleed) {
    if (!fr_connected()) return false;
    std::vector<hubui::FriendRow> rows;
    const auto& fl = fr_friends();
    for (auto& f : fl) rows.push_back(fr_row(f));
    std::vector<int> idx = hubui::friends_playing(rows);
    if (idx.empty()) return false;
    long long now = wall_ms();
    shelf_header("Friends are playing", "", bleed, (int)idx.size(), nullptr, hubui::shelf_max_scroll((int)idx.size(), tw, gap, bleed, avail) > 0);
    shelf_strip("shelf_friends_playing", (int)idx.size(), tw, th, [&](int i, ImVec2 sz) {
        const hubnet::Friend* fp = fr_find(rows[idx[i]].uid);
        const hubui::FriendRow& r = rows[idx[i]];
        TileSpec t;
        t.id = "frplay|" + r.uid;
        t.title = r.game_title;
        hubui::FriendRow nr = r;
        nr.game_title.clear();
        t.subtitle = r.name + " \xC2\xB7 " + hubui::friend_presence_line(nr, now);
        bool join = hubui::friend_can_join(r);
        t.tag = join ? "JOIN" : "ASK TO JOIN";
        t.tag_accent = join;
        t.tag_tip = join ? "Join " + r.name + "'s room" : r.name + "'s game cannot be joined right now - ask them to invite you";
        t.show_star = false;
        game_colors(fp ? fp->status.game_id : std::string(), &t.c0, &t.c1);
        t.art = fr_game_art(fp ? fp->status.game_id : std::string());
        TileResult res = draw_tile(t, sz);
        ImVec2 a0 = ImGui::GetItemRectMin(), a1 = ImGui::GetItemRectMax();
        fr_avatar(ImGui::GetWindowDrawList(), ImVec2(a1.x - sp(2.5f), a0.y + sp(2.5f)), sp(1.9f), r.name, r.state, IM_COL32(6, 7, 12, 255));
        if (res.clicked || res.activated) {
            if (join && fp) fr_join_lobby(fp->status.lobby_code, fp->status.game_id, fp->status.game_title, fp->name);
            else fr_ask_to_join(r.uid);
        }
        return res;
    });
    ImGui::Dummy(ImVec2(0, sp(1.f)));
    return true;
}
