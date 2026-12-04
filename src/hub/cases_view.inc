/* Cases layout: a full-screen 3D carousel of game cases (included into libview_ui.cpp's anonymous namespace; see cases_logic.h for the pure
 * parts and cases_draw.cpp for the drawing). The centre case faces you, the neighbours turn away and pack together like cases on a shelf,
 * everything stands on a glossy floor. Tabs along the top switch console; X flips the centre case to its back, R3 / dragging inspects it. */

struct CasesState {
    hubui::shelf::Spring pos, flip, insp;
    hubui::cases::Mode mode = hubui::cases::Mode::Browse;
    hubui::cases::Spin spin;
    hubui::cases::TabMemory mem;
    std::vector<hubui::cases::Tab> tabs;
    uint32_t tabs_gen = ~0u;
    std::string tabs_filter;
    int focus = -1;
    bool init = false;
    uint64_t sig = ~0ull;
    std::string last_game, last_ghost;        // the selection we last saw (compared without allocating)
    std::string land_key;                     // a tab change: land on this game once the new list is built
    bool land_pending = false;
    float intro = 0.f;                        // fade-in after entering / switching tab
    float hold_t = 0.f; int hold_dir = 0;     // direction held (acceleration)
    float x_t = -1.f; bool x_fav = false;     // X held: tap = flip, hold = favourite
    bool drag_ok = false, dragged = false;
    float wheel_acc = 0.f;
    float fav_flash = 0.f;
    float tab_off = 0.f;
    float title_a = 1.f;
    ImU32 tint0 = 0, tint1 = 0;
    // per-list caches (rebuilt when the Disp changes)
    std::vector<hubui::shelf::Media> media;
    std::vector<unsigned char> sysv;
    // the text under the centre case, recomputed when the focus changes
    int text_focus = -2, text_tick = -1; uint64_t text_sig = 0; float text_w = 0;
    std::string title_txt, sub_txt, tint_sys;
    // back cover
    std::string back_key, b_desc, b_genre, b_maker, b_pub, b_age, b_label, b_label_own;
    shelfdraw::CaseBack back;
    SDL_Texture* back_tex[3] = {nullptr, nullptr, nullptr};   // the player's own screenshots / save thumbnails (owned: destroyed on release)
    shelfdraw::CaseShot own[3];                                // the same, as (texture, size)
    int own_n = 0;
    SDL_Texture* lr_tex[2] = {nullptr, nullptr};               // the game's libretro Title / Snap screenshots (owned by the art cache)
    bool lr_have = false;
    uint64_t back_gen = ~0ull;                                 // gameinfo_generation() the description was read at
    int back_idx = -1;
    int pf_focus = -2; uint64_t pf_sig = ~0ull; double pf_t = 0.0;   // description prefetch: the focus it was last issued for
    SDL_Texture* shot_full = nullptr; int shot_full_w = 0, shot_full_h = 0; bool shot_full_tried = false;   // HUB_SHOT_FULLCOVER (screenshots only)
    SDL_Texture* shot_icon = nullptr; int shot_icon_w = 0, shot_icon_h = 0; bool shot_icon_tried = false;   // HUB_SHOT_ICON: a square Switch icon for every Switch case (screenshots only)
    std::string shot_mode;
    bool shot_applied = false, no_art = false;
    bool menu_open = false, menu_focus_req = false;   // the slide-down menu overlay (the toolbar the immersive view hides)
    float menu_t = 0.f, menu_h = 0.f;
    float pending_shuffle = -1.f;
    static constexpr int kSw2Slot = 31;         // sysv / sc0 slot of Switch 2 games (the System enum stays below it)
    ImU32 sc0[32] = {}, sc1[32] = {};
    bool sc_have[32] = {};
    // car-stage: ambient colour from the focused cover, idle motion, the title block, the sliding tab highlight
    SDL_Texture* col_tex = nullptr; std::string col_key; bool col_have = false; hubui::cases::Rgb8 col_rgb;   // dominant colour of the focused cover (computed once per texture)
    double clock = 0.0;                         // seconds, for the idle float and the light motes
    hubui::shelf::Spring settle;                // a small bounce of the centre case when the carousel comes to rest
    bool was_moving = false;
    float tab_dir = 0.f;                        // -1 / +1: the direction the last console change came from (the cases slide in from there)
    float tl_a = 1.f;                           // title block fade (restarts when the focus changes)
    float tl_slide = 0.f;                       // and its small upward slide
    int tl_focus = -2;
    std::string key_next, played_clamp;
    int key_idx = -2; uint64_t key_sig = ~0ull;  // the cover-colour key is rebuilt only when the focused item (or the list) changes
    std::string meta_txt, played_txt, chip_txt; // "2001 - 1-4 players - Racing", "Last played 3 days ago - 14 h total", "GameCube" / "Switch 2"
    ImU32 chip_col = 0;
    float chip_font = 0.f;
    ImU32 sc_art0 = 0, sc_art1 = 0;             // the stage tint pair taken from the focused cover (0 = use the console colours)
    float hl_x0 = -1.f, hl_x1 = -1.f; ImU32 hl_col = 0;   // the tab bar's sliding highlight
    std::unordered_map<SDL_Texture*, std::array<uint32_t, 64>> fake_blur;  // HUB_SHOT_ICON: its 8x8 blur colours (headless screenshots only)
    std::unordered_map<SDL_Texture*, uint32_t> fake_cols;  // HUB_SHOT_FAKE_ART textures: their colours are registered when they are made
} CS;

/* The dominant colour of a cover texture: the art cache keeps one per slot; the screenshot fakes register theirs. 0 = none (grey art, not loaded). */
uint32_t cases_art_rgb(SDL_Texture* t) {
    if (!t) return 0;
    auto it = CS.fake_cols.find(t);
    if (it != CS.fake_cols.end()) return it->second;
    return hubart::average_color(t);
}

/* The 8x8 blur colours of a cover texture (null = none): the art cache keeps them per slot; the screenshot fake registers its own. */
const uint32_t* cases_art_blur(SDL_Texture* t) {
    if (!t) return nullptr;
    auto it = CS.fake_blur.find(t);
    if (it != CS.fake_blur.end()) return it->second.data();
    return hubart::blur_colors(t);
}

bool cases_on() { return lib_layout() == LibLayout::Cases; }

const char* sys_short_c(hub::System s) {
    switch (s) {
        case hub::System::N64: return "N64"; case hub::System::GBA: return "GBA"; case hub::System::GB: return "GB"; case hub::System::GBC: return "GBC";
        case hub::System::GC: return "GC"; case hub::System::Wii: return "Wii"; case hub::System::N3DS: return "3DS"; case hub::System::WiiU: return "Wii U"; case hub::System::NDS: return "DS";
        case hub::System::PS1: return "PS1"; case hub::System::PS2: return "PS2"; case hub::System::NES: return "NES"; case hub::System::SNES: return "SNES";
        case hub::System::PSP: return "PSP"; case hub::System::Switch: return "SWITCH"; case hub::System::Xbox: return "XBOX"; default: return "?";
    }
}
hub::System sys_of(int idx) { return is_ghost(idx) ? hub::system_from_short(ghost_of(idx).sys) : A.lib[(size_t)idx].system; }
const char* title_c(int idx) { return is_ghost(idx) ? ghost_of(idx).title.c_str() : A.lib[(size_t)idx].title.c_str(); }
uint32_t item_hash(int idx) { return is_ghost(idx) ? hubui::shelf::hash32(ghost_of(idx).id) ^ 0x9e3779b9u : hubui::shelf::hash32(A.lib[(size_t)idx].key); }
bool item_fav(int idx) { return !is_ghost(idx) && gstate(A.lib[(size_t)idx].key).favorite; }

void cases_remember(int idx) {
    const std::string sys = item_sys(idx);
    CS.mem.remember(A.sys_filter, sys, item_key(idx));
}

/* Makes `pos` the selected case. snap_far: a long way glides in from a few cases off instead of racing through them. */
void cases_goto(const Disp& D, int pos, bool glide_from_afar, bool set_nav) {
    const int n = (int)D.flat.size();
    if (n == 0) return;
    pos = hubui::cases::clamp_index(pos, n);
    const bool moved = pos != CS.focus;
    CS.focus = pos;
    if (glide_from_afar) CS.pos.x = hubui::cases::jump_start(CS.pos.x, pos, 9.f);
    select_item(D.flat[(size_t)pos]);
    CS.last_game = A.sel_game; CS.last_ghost = A.sel_ghost;
    cases_remember(D.flat[(size_t)pos]);
    if (moved) CS.mode = hubui::cases::on_move(CS.mode);
    if (set_nav) { G.focus_key = item_key(D.flat[(size_t)pos]); G.focus_quiet = !A.pad_mode; }
}

void cases_switch_tab(const std::string& sys) {
    if (sys == A.sys_filter) return;
    {   // the cases slide in from the side the new console sits on
        const int a = hubui::cases::tab_index(CS.tabs, A.sys_filter), b = hubui::cases::tab_index(CS.tabs, sys);
        CS.tab_dir = b > a ? 1.f : b < a ? -1.f : 0.f;
    }
    A.sys_filter = sys;
    A.vis_dirty = true;
    CS.land_key = CS.mem.recall(sys);
    CS.land_pending = true;
    CS.mode = hubui::cases::Mode::Browse;
    CS.intro = 0.f;
    shot_trace("cases-tab", sys.empty() ? std::string("all") : sys);
}

/* ---- the back cover: description, genre, year, players, the player's own pictures (collected once when the case flips) ---- */
SDL_Texture* cases_load_tex(const std::string& path, int* w, int* h) {
    SDL_Renderer* ren = A.win ? SDL_GetRenderer(A.win) : nullptr;
    if (!ren) return nullptr;
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (bytes.empty()) return nullptr;
    SDL_Texture* t = nullptr;
    if (path.size() > 4 && _stricmp(path.c_str() + path.size() - 4, ".bmp") == 0) {
        SDL_RWops* rw = SDL_RWFromConstMem(bytes.data(), (int)bytes.size());
        SDL_Surface* s = rw ? SDL_LoadBMP_RW(rw, 1) : nullptr;
        if (s) { t = SDL_CreateTextureFromSurface(ren, s); *w = s->w; *h = s->h; SDL_FreeSurface(s); }
    } else {
        int iw = 0, ih = 0, comp = 0;
        unsigned char* px = stbi_load_from_memory((const unsigned char*)bytes.data(), (int)bytes.size(), &iw, &ih, &comp, 4);
        if (px) {
            t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, iw, ih);
            if (t) { SDL_UpdateTexture(t, nullptr, px, iw * 4); SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND); *w = iw; *h = ih; }
            stbi_image_free(px);
        }
    }
    return t;
}
/* The consoles whose covers have a full scan (GameTDB coverfull): GameCube, Wii U, DS, 3DS. */
bool cases_has_full(hub::System s) { return s == hub::System::GC || s == hub::System::Wii || s == hub::System::WiiU || s == hub::System::NDS || s == hub::System::N3DS; }
/* HUB_SHOT_FULLCOVER=<png>: a synthetic full cover (back | spine | front) for headless screenshots; nullptr otherwise. */
SDL_Texture* cases_shot_full(int* w, int* h) {
    if (!g_headless) return nullptr;
    if (!CS.shot_full_tried) {
        CS.shot_full_tried = true;
        if (const char* fp = std::getenv("HUB_SHOT_FULLCOVER")) CS.shot_full = cases_load_tex(fp, &CS.shot_full_w, &CS.shot_full_h);
    }
    *w = CS.shot_full_w; *h = CS.shot_full_h;
    return CS.shot_full;
}
SDL_Texture* cases_shot_icon(int* w, int* h) {
    if (!g_headless) return nullptr;
    if (!CS.shot_icon_tried) {
        CS.shot_icon_tried = true;
        if (const char* fp = std::getenv("HUB_SHOT_ICON")) {
            CS.shot_icon = cases_load_tex(fp, &CS.shot_icon_w, &CS.shot_icon_h);
            int iw = 0, ih = 0, comp = 0;   // its average colour, as the art cache would report it
            std::ifstream ifs(std::filesystem::u8path(fp), std::ios::binary);
            const std::string bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            if (unsigned char* px = CS.shot_icon && !bytes.empty() ? stbi_load_from_memory((const unsigned char*)bytes.data(), (int)bytes.size(), &iw, &ih, &comp, 4) : nullptr) {
                unsigned long long r = 0, g = 0, b = 0, n = 0;
                for (int i = 0; i < iw * ih; ++i) if (px[i * 4 + 3] > 127) { r += px[i * 4]; g += px[i * 4 + 1]; b += px[i * 4 + 2]; ++n; }
                if (n) CS.fake_cols[CS.shot_icon] = IM_COL32((int)(r / n), (int)(g / n), (int)(b / n), 255);
                if (CS.shot_icon) hubart::blur8(px, iw, ih, (unsigned char*)CS.fake_blur[CS.shot_icon].data());
                stbi_image_free(px);
            }
        }
    }
    *w = CS.shot_icon_w; *h = CS.shot_icon_h;
    return CS.shot_icon;
}
bool cases_fake_lib() { static const bool v = std::getenv("HUB_SHOT_FAKE_LIB") != nullptr || std::getenv("HUB_SHOT_FAKE_ART") != nullptr; return v; }
void cases_release_back() {
    for (SDL_Texture*& t : CS.back_tex) if (t) { SDL_DestroyTexture(t); t = nullptr; }
    CS.back = shelfdraw::CaseBack();
    CS.back_key.clear();
    CS.own_n = 0; CS.lr_tex[0] = CS.lr_tex[1] = nullptr; CS.lr_have = false; CS.back_gen = ~0ull; CS.back_idx = -1;
}
SDL_Texture* cases_fake_pic(int i, int* w, int* h) {   // HUB_SHOT_CASES=flip: three made-up pictures so the back cover shows its strip
    SDL_Renderer* ren = A.win ? SDL_GetRenderer(A.win) : nullptr;
    if (!ren) return nullptr;
    SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, 320, 200, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!s) return nullptr;
    for (int y = 0; y < 200; ++y)
        for (int x = 0; x < 320; ++x) {
            const float k = (float)y / 200.f;
            Uint8 r = (Uint8)(40 + i * 50 + 60 * k), g = (Uint8)(120 - i * 25 + 40 * k), b = (Uint8)(210 - i * 40 - 70 * k);
            if (x > 40 + i * 50 && x < 110 + i * 50 && y > 90 && y < 170) { r = 250; g = 210; b = 70; }
            ((uint32_t*)s->pixels)[y * s->pitch / 4 + x] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
        }
    SDL_Texture* t = SDL_CreateTextureFromSurface(ren, s);
    *w = s->w; *h = s->h;
    SDL_FreeSurface(s);
    return t;
}
/* The text of the back (description, genre, year, players, developer, publisher, age): read when the case flips and again whenever an online
 * lookup lands (gameinfo_generation() changes). Never touches the pictures. */
void cases_back_info(int idx) {
    CS.back_gen = gameinfo_generation();
    CS.b_desc.clear(); CS.b_genre.clear(); CS.b_maker.clear(); CS.b_pub.clear(); CS.b_age.clear();
    int year = 0, players = item_players(idx);
    CS.back.desc_generated = false;
    if (!is_ghost(idx)) {
        const hub::GameEntry& e = A.lib[(size_t)idx];
        const GameInfo* cat = catalog_for(e);
        CaseInfo ci;
        gameinfo_case_info(e, cat ? cat->title : std::string(), true, &ci);
        /* The shown text is the generated placeholder only when it is the generated one and the blurb did not take over. */
        const std::string blurb = cat ? cat->blurb : std::string();
        CS.b_desc = hubui::cases::case_back_description(ci.desc, ci.desc_generated, blurb);
        CS.back.desc_generated = ci.desc_generated && !ci.desc.empty() && CS.b_desc == ci.desc;
        CS.b_genre = !ci.genre.empty() ? ci.genre : (cat ? cat->genre : std::string());
        CS.b_maker = ci.maker;
        CS.b_pub = ci.publisher;
        CS.b_age = ci.age;
        year = ci.year > 0 ? ci.year : (cat ? cat->year : 0);
        if (ci.players > 0) players = ci.players;
        else if (cat && cat->max_players > 0) players = cat->max_players;
        if (g_headless && CS.shot_mode == "flip" && cases_fake_lib()) {   // screenshot aid: a description, only for the fake library (a real library shows its real data)
            if (CS.b_desc.empty()) CS.b_desc = "Race, battle and trade across a colourful world. Collect every cup, unlock hidden tracks and challenge friends in split-screen for up to four players. A story mode adds a grand adventure with new characters to meet along the way.";
            if (CS.b_genre.empty()) CS.b_genre = "Racing";
            if (year == 0) year = 2001;
        }
        /* The shown text is the generated placeholder when it is what case_back_description picked from the generated source (the real
         * text or the blurb took over otherwise). Single assignment, after CS.b_desc is final. */
        CS.back.desc_generated = ci.desc_generated && !ci.desc.empty() && CS.b_desc == ci.desc;
    }
    CS.back.desc = CS.b_desc.c_str();
    CS.back.genre = CS.b_genre.c_str();
    CS.back.maker = CS.b_maker.c_str();
    CS.back.publisher = CS.b_pub.c_str();
    CS.back.age = CS.b_age.c_str();
    CS.back.year = year;
    CS.back.players = players;
    CS.back.lines_w = -1.f;   // the wrapped lines are rebuilt
}
/* The picture strip of the back: the game's real libretro screenshots (title screen, then in game), topped up with the player's own
 * screenshots / save thumbnails when the game has fewer than two. The libretro ones arrive asynchronously, so this is polled while flipped
 * (a few hash lookups; the strip is rebuilt only when a picture arrives). */
void cases_back_pics(int idx) {
    SDL_Texture* lt[2] = {nullptr, nullptr};
    int lw[2] = {0, 0}, lh[2] = {0, 0};
    if (!is_ghost(idx) && !CS.no_art) {
        const hub::GameEntry& e = A.lib[(size_t)idx];
        lt[0] = hubart::get(e, hubart::Kind::Title, &lw[0], &lh[0]);
        lt[1] = hubart::get(e, hubart::Kind::Snap, &lw[1], &lh[1]);
    }
    if (CS.lr_have && lt[0] == CS.lr_tex[0] && lt[1] == CS.lr_tex[1]) return;
    CS.lr_have = true; CS.lr_tex[0] = lt[0]; CS.lr_tex[1] = lt[1];
    int k = 0, nlr = 0;
    for (int i = 0; i < 2; ++i) if (lt[i] && lw[i] > 0 && lh[i] > 0) { CS.back.shots[k++] = {lt[i], lw[i], lh[i]}; ++nlr; }
    if (nlr < 2) for (int i = 0; i < CS.own_n && k < 3; ++i) CS.back.shots[k++] = CS.own[i];
    CS.back.nshots = k;
    CS.b_label = nlr > 0 ? "SCREENSHOTS" : CS.b_label_own;
    CS.back.shots_label = CS.b_label.c_str();
}
void cases_collect_back(int idx) {
    cases_release_back();
    CS.back_key = item_key(idx);
    CS.back_idx = idx;
    CS.b_label.clear(); CS.b_label_own.clear();
    CS.own_n = 0;
    if (!is_ghost(idx)) {
        const hub::GameEntry& e = A.lib[(size_t)idx];
        // the player's own screenshots, newest first; else save-state thumbnails
        std::vector<std::string> pics;
        if (!is_native(e)) {
            std::string dir = hub::saves::game_dir(sys_short(e), e.key);
            while (!dir.empty() && (dir.back() == '\\' || dir.back() == '/')) dir.pop_back();
            std::error_code ec;
            std::vector<std::string> names;
            for (auto& it : std::filesystem::directory_iterator(std::filesystem::u8path(dir + "\\shots"), ec)) {
                if (!it.is_regular_file(ec)) continue;
                const std::string nm = it.path().filename().u8string();
                if (nm.size() > 4 && (_stricmp(nm.c_str() + nm.size() - 4, ".png") == 0 || _stricmp(nm.c_str() + nm.size() - 4, ".bmp") == 0)) names.push_back(nm);
            }
            std::sort(names.begin(), names.end(), std::greater<std::string>());
            for (size_t i = 0; i < names.size() && i < 3; ++i) pics.push_back(dir + "\\shots\\" + names[i]);
            CS.b_label_own = "YOUR SCREENSHOTS";
            if (pics.empty()) {
                for (const hubui::StateSlot& s : hubui::list_states(hub::saves::states_dir(sys_short(e), e.key)))
                    if (s.present && !s.thumb_path.empty() && pics.size() < 3) pics.push_back(s.thumb_path);
                CS.b_label_own = "YOUR SAVES";
            }
        }
        for (const std::string& p : pics) {
            int w = 0, h = 0;
            SDL_Texture* t = cases_load_tex(p, &w, &h);
            if (!t) continue;
            CS.back_tex[CS.own_n] = t;
            CS.own[CS.own_n] = {t, w, h};
            if (++CS.own_n >= 3) break;
        }
        if (g_headless && CS.shot_mode == "flip" && cases_fake_lib() && CS.own_n == 0) {   // screenshot aid: three pictures for the fake library (used when the game has no real ones)
            for (int i = 0; i < 3; ++i) { int w = 0, h = 0; CS.back_tex[i] = cases_fake_pic(i, &w, &h); CS.own[i] = {CS.back_tex[i], w, h}; }
            CS.own_n = 3;
            CS.b_label_own = "YOUR SCREENSHOTS";
        }
    }
    cases_back_info(idx);
    cases_back_pics(idx);
}
/* Every frame while a case is flipped: the pictures arriving, the description arriving. A blank description, or one that is still the
 * generated placeholder, is re-read at most once a second as well, so a lookup that finished without ticking the generation (or a game
 * whose lookup was never started: offline / throttled) still recovers. */
void cases_back_poll() {
    if (CS.back_key.empty() || CS.back_idx < 0) return;
    cases_back_pics(CS.back_idx);
    const uint64_t gen = gameinfo_generation();
    static double next_try = 0;
    const bool weak = CS.back.desc_generated || std::string(CS.back.desc).empty();
    const bool due = weak && ImGui::GetTime() >= next_try;
    if (weak && due) next_try = ImGui::GetTime() + 1.0;   // at most one retry per second while the text is weak
    else if (!weak) next_try = 0;
    if (gen != CS.back_gen || due) cases_back_info(CS.back_idx);
}

/* ---- hits ---- */
struct CHit { bool hovered = false, focused = false, clicked = false, activated = false, details = false, pressed = false; };
CHit cases_hit(uint32_t id, ImVec2 p0, ImVec2 p1, bool is_focus_item) {
    CHit h;
    ImGuiIO& io = ImGui::GetIO();
    ImGui::PushID((int)id);
    ImGui::SetCursorScreenPos(p0);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, 0);   // the case itself shows the selection; no focus box over it
    ImGui::InvisibleButton("c", ImVec2(std::max(2.f, p1.x - p0.x), std::max(2.f, p1.y - p0.y)), ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    if (is_focus_item && A.view == LibView::All) seed_nav_here();
    h.hovered = ImGui::IsItemHovered();
    h.focused = ImGui::IsItemFocused();
    h.pressed = ImGui::IsItemActive();
    if (ImGui::IsItemDeactivated() && h.hovered && !g_suppress_click && ImGui::IsMouseReleased(0)) h.clicked = true;
    if (ImGui::IsItemClicked(1)) { h.clicked = true; h.details = true; }
    if (h.hovered && ImGui::IsMouseDoubleClicked(0)) h.activated = true;
    if (h.focused && A.focused && !io.WantTextInput && !A.proc && is_focus_item) {
        if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false)) h.activated = true;
    }
    ImGui::PopID();
    return h;
}

float key_analog(ImGuiKey k) { const ImGuiKeyData* d = ImGui::GetKeyData(k); return d ? d->AnalogValue : 0.f; }

#include "cases_info.inc"   // Coverflow state, background colours, the info panel (cases_info.inc)
#include "cases_nav.inc"   // sort chip + picker, scrubber, section jumps, quick-jump overlay, section bubble

/* ---- the tab bar ---- a pill strip: one highlight slides to the active console (in its colour), every console has its colour dot and a small game count ---- */
void cases_tabs(ImDrawList* dl, ImVec2 org, float W, float y, float h, int active, bool can_pad) {
    using hubui::cases::Tab;
    ImGuiIO& io = ImGui::GetIO();
    ImFont* f = ui::F.bold ? ui::F.bold : ui::F.body;
    ImFont* cf = ui::F.cap;
    const float fs = f->FontSize, cfs = cf->FontSize;
    float pad_x = sp(1.35f);
    const float gap = sp(0.2f), ph = h - sp(0.7f), dot_r = sp(0.3f), cnt_gap = sp(0.45f);
    const size_t nt = std::min<size_t>(CS.tabs.size(), 40);
    if (nt == 0) return;
    active = std::max(0, std::min(active, (int)nt - 1));
    float total = 0.f;
    float wv[40], lw[40], cwid[40], xo[40];
    char cnt[40][12];
    const char* lb_k = "[";
    const float hint_w = ui::key_hint_width(A.pad_mode, "LB", lb_k, "") + sp(1.f);
    const float left_min = org.x + sp(1.4f) + h + sp(1.f) + hint_w, right_max = org.x + W - nav_side_w() - hint_w;   // clear of the menu button and of the Sort chip at the right end
    const float room = std::max(sp(10.f), right_max - left_min) - sp(1.f);
    bool show_counts = true;
    for (size_t i = 0; i < nt; ++i) {
        std::snprintf(cnt[i], sizeof cnt[i], "%d", CS.tabs[i].count);
        lw[i] = f->CalcTextSizeA(fs, FLT_MAX, 0.f, CS.tabs[i].label.c_str()).x;
        cwid[i] = cf->CalcTextSizeA(cfs, FLT_MAX, 0.f, cnt[i]).x;
    }
    auto layout = [&]() {   // too wide for the room: drop the small counts first, then tighten the padding; only then does the strip scroll
        total = 0.f;
        for (size_t i = 0; i < nt; ++i) {
            wv[i] = pad_x * 2.f + lw[i] + (show_counts ? cnt_gap + cwid[i] : 0.f) + (CS.tabs[i].sys.empty() ? 0.f : dot_r * 2.f + sp(0.45f));
            xo[i] = total;
            total += wv[i] + gap;
        }
        total -= gap;
    };
    layout();
    if (total > room) { show_counts = false; layout(); }
    if (total > room) { pad_x = sp(0.8f); layout(); }
    const float cw = std::min(std::max(sp(10.f), right_max - left_min), total + sp(1.f));
    const float cx0 = std::max(left_min, std::min(org.x + (W - cw) * 0.5f, right_max - cw));
    const ImVec2 c0(cx0, y), c1(cx0 + cw, y + h);
    dl->AddRectFilled(ImVec2(c0.x + 2.f, c0.y + 4.f), ImVec2(c1.x + 2.f, c1.y + 4.f), IM_COL32(0, 0, 0, 70), h * 0.5f);
    dl->AddRectFilled(c0, c1, ui::with_alpha(ui::PANEL, 0.84f), h * 0.5f);
    dl->AddRect(c0, c1, ui::HAIRLINE, h * 0.5f, 0, 1.f);
    const float inner = cw - sp(1.f);
    float off_t = 0.f;
    if (total > inner) {   // scroll: centre the active tab, snapped so the first visible tab starts at the left edge and the active tab is always whole
        const float want = std::max(0.f, std::min(total - inner, xo[active] + wv[active] * 0.5f - inner * 0.5f));
        off_t = want;
        for (size_t i = 0; i < nt; ++i) if (xo[i] >= want - 1.f) { off_t = xo[i]; break; }
        if (off_t > total - inner) off_t = total - inner;
        if (off_t + inner < xo[active] + wv[active] + sp(0.6f)) for (size_t i = 0; i < nt; ++i) if (xo[i] + inner >= xo[active] + wv[active] + sp(0.6f)) { off_t = xo[i]; break; }
        if (off_t > xo[active]) off_t = xo[active];
    }
    const bool snap = reduced_motion();
    ui::anim(CS.tab_off, off_t, 12.f);
    if (snap) CS.tab_off = off_t;
    // the sliding highlight (strip coordinates) and its colour
    ImU32 acol = ui::ACCENT, b2;
    if (!CS.tabs[(size_t)active].sys.empty()) console_colors(CS.tabs[(size_t)active].sys, &acol, &b2);   // a tab's sys is a console id
    if (CS.hl_x0 < 0.f || snap) { CS.hl_x0 = xo[active]; CS.hl_x1 = xo[active] + wv[active]; CS.hl_col = acol; }
    ui::anim(CS.hl_x0, xo[active], 14.f); ui::anim(CS.hl_x1, xo[active] + wv[active], 11.f);   // the trailing edge lags: the pill stretches as it moves
    CS.hl_col = ui::mix(CS.hl_col ? CS.hl_col : acol, acol, snap ? 1.f : 1.f - std::exp(-io.DeltaTime * 12.f));
    // LB / RB hints at both ends
    const float hy = y + (h - (ui::F.cap->FontSize + sp(0.75f))) * 0.5f;
    ui::key_hint(dl, ImVec2(c0.x - hint_w + sp(0.3f), hy), A.pad_mode, "LB", "[", "");
    ui::key_hint(dl, ImVec2(c1.x + sp(0.7f), hy), A.pad_mode, "RB", "]", "");
    ImGui::PushClipRect(ImVec2(c0.x + sp(0.5f), c0.y), ImVec2(c1.x - sp(0.5f), c1.y), true);
    const float x0s = c0.x + sp(0.5f) - CS.tab_off;
    const float py0 = y + (h - ph) * 0.5f, py1 = y + (h + ph) * 0.5f;
    {   // highlight: the console colour, a soft glow under it and a gloss on top
        const ImVec2 a(x0s + CS.hl_x0, py0), b(x0s + CS.hl_x1, py1);
        dl->AddRectFilled(ImVec2(a.x - 2.f, a.y + 2.f), ImVec2(b.x + 2.f, b.y + 3.f), ui::with_alpha(CS.hl_col, 0.28f), ph * 0.5f + 2.f);
        dl->AddRectFilled(a, b, CS.hl_col, ph * 0.5f);
        dl->AddRectFilledMultiColor(ImVec2(a.x + ph * 0.3f, a.y), ImVec2(b.x - ph * 0.3f, a.y + ph * 0.5f), IM_COL32(255, 255, 255, 52), IM_COL32(255, 255, 255, 52), IM_COL32(255, 255, 255, 0), IM_COL32(255, 255, 255, 0));
    }
    ImGui::PushID("casetabs");
    for (size_t i = 0; i < nt; ++i) {
        const Tab& t = CS.tabs[i];
        const ImVec2 p0(x0s + xo[i], py0), p1(x0s + xo[i] + wv[i], py1);
        ImGui::PushID((int)i);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        ImGui::SetCursorScreenPos(p0);
        const bool pressed = ImGui::InvisibleButton("t", p1 - p0);
        ImGui::PopItemFlag();
        const bool hov = ImGui::IsItemHovered();
        const bool on = (int)i == active;
        ImU32 col = ui::ACCENT, b3;
        if (!t.sys.empty()) console_colors(t.sys, &col, &b3);
        if (hov && !on) dl->AddRectFilled(p0, p1, ui::FRAME_HOV, ph * 0.5f);
        const float hl_on = on ? 1.f : 0.f;
        const bool light = on && ((0.2126f * (CS.hl_col & 0xFF) + 0.7152f * ((CS.hl_col >> 8) & 0xFF) + 0.0722f * ((CS.hl_col >> 16) & 0xFF)) / 255.f) > 0.72f;
        const ImU32 ink = hl_on > 0.f ? (light ? IM_COL32(20, 22, 30, 255) : IM_COL32_WHITE) : hov ? ui::TEXT : ui::TEXT2;
        float tx = p0.x + pad_x;
        const bool whole = p0.x >= c0.x + sp(0.5f) - 1.f && p1.x <= c1.x - sp(0.5f) + 1.f;   // a label is drawn whole or not at all
        if (!t.sys.empty() && (whole || total <= inner)) {   // the console's colour dot (on the active tab it becomes the ink colour: the pill already is that colour)
            dl->AddCircleFilled(ImVec2(tx + dot_r, (p0.y + p1.y) * 0.5f), dot_r, on ? ui::scale_alpha(ink, 0.9f) : col, 12);
            tx += dot_r * 2.f + sp(0.45f);
        }
        if (whole || total <= inner) {
            const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0.f, t.label.c_str());
            dl->AddText(f, fs, ImVec2(tx, (p0.y + p1.y - ts.y) * 0.5f), ink, t.label.c_str());
            if (show_counts) {
                const ImVec2 cs = cf->CalcTextSizeA(cfs, FLT_MAX, 0.f, cnt[i]);
                dl->AddText(cf, cfs, ImVec2(tx + lw[i] + cnt_gap, (p0.y + p1.y - cs.y) * 0.5f + 1.f), on ? ui::scale_alpha(ink, 0.72f) : ui::TEXT3, cnt[i]);
            }
        }
        if (hov) ImGui::SetTooltip("%s: %d game%s", t.label.c_str(), t.count, t.count == 1 ? "" : "s");
        if (pressed) cases_switch_tab(t.sys);
        ImGui::PopID();
    }
    ImGui::PopID();
    ImGui::PopClipRect();
    if (total > inner) {   // fade the strip out at both ends
        const ImU32 pc = ui::with_alpha(ui::PANEL, 0.9f), pc0 = ui::with_alpha(ui::PANEL, 0.f);
        dl->AddRectFilledMultiColor(ImVec2(c0.x + sp(0.4f), c0.y + 1.f), ImVec2(c0.x + sp(2.8f), c1.y - 1.f), pc, pc0, pc0, pc);
        dl->AddRectFilledMultiColor(ImVec2(c1.x - sp(2.8f), c0.y + 1.f), ImVec2(c1.x - sp(0.4f), c1.y - 1.f), pc0, pc, pc, pc0);
    }
    (void)can_pad;
}

/* ---- first run: no games of your own yet but friends' / shared-pack games fill the carousel: a banner under the tabs opens the "Add your own
 * games" dialog (a fully empty library shows the welcome card instead, see frame.cpp). ---- */
bool cases_own_empty() {
    for (const hub::GameEntry& e : A.lib) if (e.key != kNativeKey) return false;
    return !A.scanning;
}
bool cases_add_banner(ImDrawList* dl, ImVec2 org, float W, float y, bool nav_ok) {
    ImFont* hf = ui::F.h2 ? ui::F.h2 : ui::F.body;
    const float fs = hf->FontSize, cs = ui::F.cap->FontSize;
    const char* t1 = "Add your own games";
    const char* t2 = "Drop ROM files on this window, or click to choose";
    const float ir = sp(1.7f), pad_x = sp(2.f);
    const float w1 = hf->CalcTextSizeA(fs, FLT_MAX, 0.f, t1).x;
    float w = ir * 2.f + pad_x * 3.f + std::max(w1, ui::F.cap->CalcTextSizeA(cs, FLT_MAX, 0.f, t2).x);
    w = std::min(w, W - sp(4.f));
    const float h = sp(5.2f);
    const ImVec2 p0(org.x + (W - w) * 0.5f, y), p1(p0.x + w, y + h);
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::SetCursorScreenPos(p0);
    const bool pressed = ImGui::InvisibleButton("##casesaddbanner", ImVec2(w, h));
    ImGui::PopItemFlag();
    const bool hot = ImGui::IsItemHovered();
    (void)nav_ok;
    dl->AddRectFilled(p0, p1, ui::mix(ui::PANEL, ui::ACCENT, hot ? 0.30f : 0.16f), h * 0.5f);
    dl->AddRect(p0, p1, ui::with_alpha(ui::ACCENT, hot ? 1.f : 0.7f), h * 0.5f, 0, hot ? 2.f : 1.5f);
    const ImVec2 c(p0.x + pad_x + ir, (p0.y + p1.y) * 0.5f);
    dl->AddCircleFilled(c, ir, ui::with_alpha(ui::ACCENT, 0.35f), 32);
    ui::icon(dl, ui::Icon::Plus, c, ir * 1.1f, ui::mix(ui::ACCENT, IM_COL32_WHITE, 0.6f));
    const float tx = c.x + ir + pad_x * 0.8f;
    dl->PushClipRect(ImVec2(tx, p0.y), ImVec2(p1.x - sp(1.f), p1.y), true);
    dl->AddText(hf, fs, ImVec2(tx, c.y - fs * 0.95f), ui::TEXT, t1);
    dl->AddText(ui::F.cap, cs, ImVec2(tx, c.y + sp(0.15f)), ui::TEXT2, t2);
    dl->PopClipRect();
    if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    return pressed;
}

/* ---- the hint bar ---- */
void cases_hints(ImDrawList* dl, ImVec2 org, float W, float y, float h) {
    struct H { const char* pad; const char* key; const char* label; bool tail; };   // tail: dropped first when the bar is too narrow
    const bool pad = A.pad_mode;
    H hs[16];
    int nh = 0;
    hs[nh++] = {"A", "Enter", "Play", false};
    hs[nh++] = {"Y", "I", "Details", false};
    hs[nh++] = {"X", "X", "Flip", false};
    hs[nh++] = {"X", "F", pad ? "Hold: Fav" : "Favorite", true};
    hs[nh++] = {"R3", "R", "Inspect", true};
    hs[nh++] = {"L3", "Z", "Shuffle", true};
    hs[nh++] = {"LB", "[", "", false};
    hs[nh++] = {"RB", "]", "Console", false};
    hs[nh++] = {"LT", "PgUp", "", false};
    hs[nh++] = {"RT", "PgDn", "Section", false};
    hs[nh++] = pad ? H{"RS", "J", "Jump / Sort", false} : H{"", "J", "Jump", false};
    if (!pad) hs[nh++] = {"", "O", "Sort", false};
    hs[nh++] = {"Start", "Esc", "Menu", false};
    if (!pad) { hs[nh++] = {"", "Wheel", "Scroll", true}; hs[nh++] = {"", "Drag", "Inspect", true}; }
    const float gap = sp(2.f);
    auto is_lb = [](const H& h) { return (h.pad[0] == 'L' && (h.pad[1] == 'B' || h.pad[1] == 'T') && !h.pad[2]) ; };   // LB + RB / LT + RT sit close together as a pair
    auto width = [&]() {
        float w = 0;
        for (int i = 0; i < nh; ++i) {
            w += ui::key_hint_width(pad, hs[i].pad[0] ? hs[i].pad : "A", hs[i].key, hs[i].label);
            if (i + 1 < nh) w += is_lb(hs[i]) ? sp(0.5f) : gap;
        }
        return w;
    };
    float tw = width();
    while (tw > W - sp(3.f)) {   // drop the least important hints
        int di = -1;
        for (int i = nh - 1; i >= 0; --i) if (hs[i].tail) { di = i; break; }
        if (di < 0) break;
        for (int i = di; i + 1 < nh; ++i) hs[i] = hs[i + 1];
        --nh;
        tw = width();
    }
    const ImU32 sc = ui::with_alpha(ui::SCRIM, 0.f), sc1 = ui::with_alpha(ui::SCRIM, 0.78f);
    dl->AddRectFilledMultiColor(ImVec2(org.x, y - sp(1.f)), ImVec2(org.x + W, y + h), sc, sc, sc1, sc1);
    float x = org.x + (W - tw) * 0.5f;
    const float fh = ui::F.cap->FontSize + sp(0.75f);
    for (int i = 0; i < nh; ++i) {
        const bool wheel = !hs[i].pad[0];
        x += ui::key_hint(dl, ImVec2(x, y + (h - fh) * 0.5f), wheel ? false : pad, hs[i].pad[0] ? hs[i].pad : "A", hs[i].key, hs[i].label) + (is_lb(hs[i]) ? sp(0.5f) : gap);
    }
}

/* ---- the menu overlay: the toolbar, filters and page buttons that the immersive view hides ---- */
void cases_menu_overlay(ImVec2 org, ImVec2 sz) {
    const bool reduced = reduced_motion();
    ui::anim(CS.menu_t, CS.menu_open ? 1.f : 0.f, 13.f);
    if (reduced) CS.menu_t = CS.menu_open ? 1.f : 0.f;
    if (CS.menu_t < 0.01f) return;
    const float t = CS.menu_t;
    const float h = CS.menu_h > 0.f ? CS.menu_h : sp(24.f);
    ImDrawList* fg = ImGui::GetWindowDrawList();   // the carousel window: drawn before the overlay window, so the dim never covers the menu
    fg->AddRectFilled(org, ImVec2(org.x + sz.x, org.y + sz.y), IM_COL32(0, 0, 0, (int)(120.f * t)));
    ImGui::SetNextWindowPos(ImVec2(org.x, org.y - h * (1.f - t)));
    ImGui::SetNextWindowSizeConstraints(ImVec2(sz.x, 0.f), ImVec2(sz.x, FLT_MAX));
    if (CS.menu_focus_req) { ImGui::SetNextWindowFocus(); CS.menu_focus_req = false; }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));   // the padding is the scroll area's below: the same place on screen
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ui::with_alpha(ui::PANEL, 0.98f));
    ImGui::Begin("##casesmenu", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    bool close = false;
    /* As tall as its content, but never past the carousel's bottom: a short window or a big UI size scrolls it (the thumb floats in the
     * right padding, so the menu looks exactly the same when it fits). */
    ui::scroll_begin("menu_body", ImVec2(0.f, sz.y), ui::ScrollFlags_AutoHeight | ui::ScrollFlags_OverlayBar, ImVec2(sp(3.f), sp(2.f)));
    lib_menu_overlay_body(&close);
    ui::scroll_end();
    CS.menu_h = ImGui::GetWindowHeight();
    const float bottom = ImGui::GetWindowPos().y + CS.menu_h;
    const bool inside = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
    ImDrawList* wd = ImGui::GetWindowDrawList();
    wd->AddLine(ImVec2(org.x, bottom - 1.f), ImVec2(org.x + sz.x, bottom - 1.f), ui::HAIRLINE, 1.f);
    ImGui::End();
    const bool any_popup = ImGui::IsPopupOpen((const char*)nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    if (CS.menu_open && ImGui::IsMouseClicked(0) && !inside && !any_popup && ImGui::GetIO().MousePos.y > bottom) close = true;   // a click on the dimmed carousel closes it
    if (close && CS.menu_open) { CS.menu_open = false; A.nav_seed = true; G.focus_quiet = false; }
}

/* ---- the carousel ---- */
void draw_cases(Disp& D) {
    using namespace hubui::cases;
    ImGuiIO& io = ImGui::GetIO();
    ImGuiContext& gctx = *ImGui::GetCurrentContext();
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const int n = (int)D.flat.size();
    const ImVec2 org = win->Pos, sz = win->Size;
    const float W = sz.x, H = sz.y;
    const float dt = std::min(io.DeltaTime, 0.1f);
    const bool reduced = reduced_motion();
    const bool nav_mine = gctx.NavWindow == win;
    if (g_headless) hubui::cases_audit::tick(A.lib, A.ghosts, A.scanning);   // HUB_CASES_AUDIT=<out.tsv>: cover coverage table (cases_audit.cpp)

    // ---- the list changed under us / first frame ----
    if (CS.sig != D.sig) {
        CS.sig = D.sig;
        CS.media.assign((size_t)n, hubui::shelf::Media::Generic);
        CS.sysv.assign((size_t)n, 0);
        for (int p = 0; p < n; ++p) {
            const int idx = D.flat[(size_t)p];
            const hub::System sy = sys_of(idx);
            const std::string con = item_sys(idx);   // console id: Switch 2 keeps the Switch case media but its own colour slot (CasesState::kSw2Slot)
            CS.media[(size_t)p] = hubui::shelf::media_for(con);
            CS.sysv[(size_t)p] = hub::console_is_switch2(con) ? (unsigned char)CasesState::kSw2Slot : (unsigned char)std::min(CasesState::kSw2Slot - 1, (int)sy);
        }
        CS.text_sig = 0;
        CFX.media.reset();
        if (CS.land_pending) {
            int p = 0;
            if (!CS.land_key.empty()) { auto it = D.pos_of.find(CS.land_key); if (it != D.pos_of.end()) p = it->second; }
            CS.land_pending = false;
            if (n > 0) { CS.focus = p; CS.pos.x = (float)p; CS.pos.v = 0; select_item(D.flat[(size_t)p]); CS.last_game = A.sel_game; CS.last_ghost = A.sel_ghost; cases_remember(D.flat[(size_t)p]); if (A.pad_mode) G.focus_key = item_key(D.flat[(size_t)p]); }
            CS.init = true;
        } else if (CS.init) {
            const int p = selected_pos(D);
            if (p >= 0) { CS.focus = p; CS.pos.x = nav_land_x(CS.pos.x, p); CS.pos.v = 0; } else CS.init = false;
        }
    }
    if (!CS.init || CS.focus < 0 || CS.focus >= n) {
        const int p = selected_pos(D);
        CS.focus = n ? (p >= 0 ? p : 0) : -1;
        CS.pos = hubui::shelf::Spring();
        CS.pos.x = (float)std::max(0, CS.focus);
        CS.init = true;
        CS.intro = reduced ? 1.f : 0.f;
        if (n && p < 0) { select_item(D.flat[(size_t)CS.focus]); CS.last_game = A.sel_game; CS.last_ghost = A.sel_ghost; }
    }
    if (CS.shot_mode.empty()) if (const char* sm = std::getenv("HUB_SHOT_CASES")) if (g_headless) { CS.shot_mode = sm; CS.no_art = CS.shot_mode == "missingart"; }
    // someone else moved the selection (details, search, a friend, pad focus elsewhere): follow it
    if (n && (A.sel_game != CS.last_game || A.sel_ghost != CS.last_ghost)) {
        const int p = selected_pos(D);
        CS.last_game = A.sel_game; CS.last_ghost = A.sel_ghost;
        if (p >= 0 && p != CS.focus) { CS.focus = p; CS.mode = on_move(CS.mode); }
    }
    ui::anim(CS.intro, 1.f, 5.f);
    if (reduced) CS.intro = 1.f;

    // ---- tabs ----
    if (CS.tabs_gen != A.vis_gen || CS.tabs_filter != A.sys_filter) {
        CS.tabs = build_tabs(A.chip_counts, A.chip_total, A.sys_filter);
        CS.tabs_gen = A.vis_gen; CS.tabs_filter = A.sys_filter;
    }
    const int active_tab = tab_index(CS.tabs, A.sys_filter);

    // ---- input ----
    const bool popup = ImGui::IsPopupOpen((const char*)nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    const bool can0 = A.focused && !A.proc && !io.WantTextInput && !popup && !A.show_details && !A.show_ghost && A.page == Page::Library && !CS.menu_open;
    const bool can = can0 && !nav_blocking();   // the sort picker / quick-jump overlay own the keys while open
    const bool act = can && (nav_mine || ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) || !A.pad_mode);
    if (can && !CS.tabs.empty()) {
        int td = 0;
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) || ImGui::IsKeyPressed(ImGuiKey_LeftBracket, false) || (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false))) td = -1;
        else if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) || ImGui::IsKeyPressed(ImGuiKey_RightBracket, false) || (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_RightArrow, false))) td = 1;
        if (td) {
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false)) A.pad_mode = true;
            cases_switch_tab(CS.tabs[(size_t)tab_step(active_tab, td, (int)CS.tabs.size())].sys);
        }
    }
    const int cur_idx = n ? D.flat[(size_t)CS.focus] : -1;
    if (act && n) {
        // X: a tap flips the centre case, holding it toggles the favourite
        const bool x_press = ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false) || ImGui::IsKeyPressed(ImGuiKey_X, false);
        const bool x_down = ImGui::IsKeyDown(ImGuiKey_GamepadFaceLeft) || ImGui::IsKeyDown(ImGuiKey_X);
        if (x_press) { CS.x_t = 0.f; CS.x_fav = false; if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false)) A.pad_mode = true; }
        if (CS.x_t >= 0.f) {
            if (x_down) {
                CS.x_t += dt;
                if (CS.x_t >= kFavHold && !CS.x_fav && !is_ghost(cur_idx)) { CS.x_fav = true; toggle_favorite(A.lib[(size_t)cur_idx].key); CS.fav_flash = 1.f; }
            } else {
                if (!CS.x_fav) {
                    const Mode m = on_flip_tap(CS.mode);
                    if (m == Mode::Flip && !is_ghost(cur_idx)) {
                        gameinfo_prefetch(A.lib[(size_t)cur_idx], true);   // the flipped case's own lookup, urgent, at flip time (the +-2 sweep's o == 0 prefetch is for the settled browse; this covers flipping before it runs / offline retry)
                        cases_collect_back(cur_idx);
                    }
                    CS.mode = m;
                    shot_trace("cases-flip", m == Mode::Flip ? "front->back" : "back->front");
                }
                CS.x_t = -1.f;
            }
        }
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadR3, false) || ImGui::IsKeyPressed(ImGuiKey_R, false)) {
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadR3, false)) A.pad_mode = true;
            CS.mode = on_inspect(CS.mode);
            shot_trace("cases-inspect", CS.mode == Mode::Inspect ? "on" : "off");
        }
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadL3, false) || ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadL3, false)) A.pad_mode = true;
            std::vector<ShuffleCand> cands;
            std::vector<int> posmap;
            cands.reserve((size_t)n);
            for (int p = 0; p < n; ++p) {
                const int idx = D.flat[(size_t)p];
                if (is_ghost(idx)) continue;
                const hub::GameState& gs = gstate(A.lib[(size_t)idx].key);
                cands.push_back({A.lib[(size_t)idx].key, (int64_t)gs.last_played, gs.favorite});
                posmap.push_back(p);
            }
            int curc = -1;
            for (size_t k = 0; k < posmap.size(); ++k) if (posmap[k] == CS.focus) curc = (int)k;
            static uint32_t rng = 2463534242u;
            rng ^= (uint32_t)plat::tick_ms() * 2654435761u; rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
            const int pick = pick_shuffle(cands, curc, (int64_t)std::time(nullptr), (double)(rng % 100000u) / 100000.0);
            if (pick >= 0) { cases_goto(D, posmap[(size_t)pick], true, true); shot_trace("cases-shuffle", cands[(size_t)pick].key); }
        }
        // the wheel scrolls one case per notch
        if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && io.MouseWheel != 0.f) {
            CS.wheel_acc += io.MouseWheel;
            int steps = 0;
            while (CS.wheel_acc >= 1.f) { CS.wheel_acc -= 1.f; --steps; }
            while (CS.wheel_acc <= -1.f) { CS.wheel_acc += 1.f; ++steps; }
            if (steps) { const int st = nav_wheel_steps(steps); cases_goto(D, CS.focus + st, std::abs(st) > 2, true); }   // a fast spin travels further per notch
        }
    }
    if (!act) CS.x_t = -1.f;

    // held direction: boosts the nav repeat the longer it is held
    int held_dir = 0;
    if (act) {
        const bool l = ImGui::IsKeyDown(ImGuiKey_LeftArrow) || ImGui::IsKeyDown(ImGuiKey_GamepadDpadLeft) || ImGui::IsKeyDown(ImGuiKey_GamepadLStickLeft);
        const bool r = ImGui::IsKeyDown(ImGuiKey_RightArrow) || ImGui::IsKeyDown(ImGuiKey_GamepadDpadRight) || ImGui::IsKeyDown(ImGuiKey_GamepadLStickRight);
        held_dir = l && !r ? -1 : r && !l ? 1 : 0;
    }
    if (held_dir != 0 && held_dir == CS.hold_dir) CS.hold_t += dt; else CS.hold_t = 0.f;
    CS.hold_dir = held_dir;
    nav_input(D, can0, act, dt);   // O / J / PageUp / PageDown / Home / End, LT / RT, right stick; the picker and overlay keys
    // jumps from outside
    if (G.jump_pos >= 0 && G.jump_pos < n) { const int jp = G.jump_pos; G.jump_pos = -1; G.jump_center = false; G.jump_top = false; if (jp != CS.focus) { CS.focus = jp; CS.mode = on_move(CS.mode); } if (std::fabs((float)jp - CS.pos.x) > 14.f) CS.pos.x = jump_start(CS.pos.x, jp, 9.f); CS.last_game = A.sel_game; CS.last_ghost = A.sel_ghost; }

    // ---- inspect: spin with the right stick / arrows; a leaving case swings back ----
    if (CS.mode == Mode::Inspect && act) {
        const float sx = key_analog(ImGuiKey_GamepadRStickRight) - key_analog(ImGuiKey_GamepadRStickLeft);
        const float sy = key_analog(ImGuiKey_GamepadRStickDown) - key_analog(ImGuiKey_GamepadRStickUp);
        float kx = 0.f, ky = 0.f;
        if (ImGui::IsKeyDown(ImGuiKey_RightArrow) || ImGui::IsKeyDown(ImGuiKey_GamepadDpadRight)) kx += 1.f;
        if (ImGui::IsKeyDown(ImGuiKey_LeftArrow) || ImGui::IsKeyDown(ImGuiKey_GamepadDpadLeft)) kx -= 1.f;
        if (ImGui::IsKeyDown(ImGuiKey_DownArrow) || ImGui::IsKeyDown(ImGuiKey_GamepadDpadDown)) ky += 1.f;
        if (ImGui::IsKeyDown(ImGuiKey_UpArrow) || ImGui::IsKeyDown(ImGuiKey_GamepadDpadUp)) ky -= 1.f;
        const float ax = std::fabs(sx) > 0.18f ? sx : 0.f, ay = std::fabs(sy) > 0.18f ? sy : 0.f;
        CS.spin = spin_apply(CS.spin, (ax + kx) * dt * 3.4f, (ay + ky) * dt * 1.8f);
    } else if (CS.mode != Mode::Inspect) {
        const float k = reduced ? 1.f : 1.f - std::exp(-dt * 7.f);
        CS.spin.yaw += (spin_home(CS.spin.yaw) - CS.spin.yaw) * k;
        CS.spin.pitch += (0.f - CS.spin.pitch) * k;
    }
    const bool cfm = cases_flow_on();   // Coverflow (default) or the Classic shelf
    {   // switching style at run time starts the other one clean: glide state, media timers, idle loop, background, info text, the settle bounce
        static int prev_style = -1;
        if (prev_style != (cfm ? 1 : 0)) {
            if (prev_style >= 0) {
                CFX.media.reset(); CFX.pos_es = hubui::cases::cf::EaseState(); CFX.pos_es.out = CS.pos.x; CFX.pos_es.to = CS.pos.x;
                CFX.idle_t = 0.0; CFX.idle_w = 0.f; CFX.idle_rest = false; CFX.bg_init = false; CFX.key = hubui::cases::cf::InfoKey();
                CS.pos.v = 0.f; CS.settle = hubui::shelf::Spring(); CS.was_moving = false; CS.tl_a = 1.f; CS.tl_slide = 0.f; CS.text_focus = -2;
            }
            prev_style = cfm ? 1 : 0;
        }
        if (cfm) CS.pos.v = 0.f;   // the glide has its own state; the spring's velocity is not carried
    }
    if (cfm) hubui::cases::cf::ease_step(CS.pos.x, CFX.pos_es, (float)std::max(0, CS.focus), dt, reduced); else pos_step(CS.pos, (float)std::max(0, CS.focus), dt, reduced);
    pos_step(CS.flip, ModeState{CS.mode}.flip_target(), dt, reduced);
    pos_step(CS.insp, CS.mode == Mode::Inspect ? 1.f : 0.f, dt, reduced);
    if (CS.mode != Mode::Flip && CS.flip.x < 0.02f && !CS.back_key.empty() && CS.flip.v == 0.f) cases_release_back();
    else cases_back_poll();   // descriptions / screenshots that arrive while the case is turned
    { static float prev_flash = 0.f; if (CS.fav_flash > prev_flash + 0.5f && !reduced && !cfm) CS.settle.v += 22.f; prev_flash = CS.fav_flash; }   // a favourite pops the case
    ui::anim(CS.fav_flash, 0.f, 2.2f);
    CS.clock += (double)dt;
    {   // a small bounce when the carousel comes to rest, and when a game is favourited
        const bool moving_now = n && std::fabs(CS.pos.x - (float)CS.focus) > 0.02f;
        if (CS.was_moving && !moving_now && !reduced && !cfm) CS.settle.v += 12.f;   // Coverflow settles with no bounce
        CS.was_moving = moving_now;
        if (reduced) { CS.settle.x = 0.f; CS.settle.v = 0.f; }
        else {
            const float k = 260.f, c = 2.f * 0.30f * std::sqrt(k);   // light damping: two soft wobbles
            const float h = std::min(dt, 0.05f);
            CS.settle.v += (k * (0.f - CS.settle.x) - c * CS.settle.v) * h;
            CS.settle.x += CS.settle.v * h;
        }
    }

    if (cfm) {   // Coverflow: the idle loop starts only after the glide has settled; the disc / cartridge comes out after a dwell
        const bool at_rest = n && std::fabs(CS.pos.x - (float)CS.focus) < 0.004f && CS.mode == Mode::Browse;
        if (at_rest && !CFX.idle_rest && CFX.idle_w < 0.02f) CFX.idle_t = 0.0;
        CFX.idle_rest = at_rest;
        CFX.idle_t += (double)dt;
        ui::anim(CFX.idle_w, at_rest ? 1.f : 0.f, at_rest ? 3.f : 9.f);
        // Headless screenshots are taken on a wall-clock timer, but a software-rendered frame can take longer than the 0.1 s step cap, so the 420 ms dwell + 0.85 s slide
        // would still be running when the picture is taken (the library finishing its scan also restarts it): in screenshot mode the media is simply out.
        const bool shot_media_out = cases_shot_instant();
        CFX.media.step(n ? CS.focus : -1, CS.mode == Mode::Browse && !CS.menu_open, dt, reduced || shot_media_out);
    }
    // ---- stage ----
    const bool tight = H < sp(44.f);   // a big UI size in a small window: a smaller title and hint bar so the cases keep their room
    ImFont* tfont = (ui::F.title && !tight) ? ui::F.title : ui::F.h2;
    ImFont* cf = ui::F.cap;
    const float tab_h = sp(3.6f), tab_y = org.y + sp(tight ? 0.8f : 1.2f);
    const float hint_h = sp(tight ? 3.4f : 4.f), hint_y = org.y + H - hint_h;
    const float tsz = tfont->FontSize * (tight ? 1.f : 1.12f);   // a little larger than the heading font
    const float title_h = tsz * 1.34f + cf->FontSize * (tight ? 1.5f : 1.75f) + cf->FontSize * (tight ? 1.3f : 1.45f) + sp(0.5f);   // the title block (title, console chip + facts, played line); it starts below the case and its reflection gap (0.28 Hc)
    const float strip_h = nav_strip_h(tight), strip_y = hint_y - strip_h;   // the scrubber strip right above the hint bar (cases_nav.inc)
    const float avail_top = tab_y + tab_h + sp(1.2f), avail_bot = strip_y - sp(0.3f);
    const float avail = std::max(sp(20.f), avail_bot - avail_top);
    float Hc = std::min((avail - title_h) / 1.34f, W * 0.42f);
    Hc = std::max(sp(12.f), Hc);
    float f0 = avail_top + std::max(0.f, (avail - Hc * 1.34f - title_h) * 0.4f) + Hc * 0.06f + Hc;
    // Coverflow: the info panel takes the bottom-left (above the scrubber), the carousel the room between it and the tabs
    float info_y0 = 0.f, info_y1 = 0.f, band_top = 0.f;
    const bool banner_up = n > 0 && cases_own_empty() && A.sys_filter.empty() && !A.search_buf[0];   // the add banner sits under the tabs
    if (cfm) {
        namespace cf = hubui::cases::cf;
        band_top = std::max(avail_top, banner_up ? tab_y + tab_h + sp(1.5f) + sp(5.2f) + sp(0.4f) : 0.f);   // the stage lives between the top controls and the info panel
        info_y1 = strip_y - sp(0.2f);
        const float room = std::max(1.f, info_y1 - band_top);
        // the panel never takes more than its share: on a tiny window the cases keep at least a third of the band, and the panel shrinks (its own budget drops lines)
        const float info_h = std::min(std::min(sp(tight ? 12.5f : 21.f), H * 0.27f), room * 0.66f);
        info_y0 = info_y1 - info_h;
        const float stage_h = std::max(1.f, info_y0 - band_top);
        Hc = std::max(1.f, std::min(stage_h / 1.40f, W * 0.26f));   // sized to the band, never padded out: the hero, its reflection and its media fit inside it
        const float cy = band_top + std::max(0.f, stage_h - Hc * 1.36f) * 0.5f + Hc * 0.58f;   // the screen y of the case centres at the centre depth
        f0 = cy + cf::kPivot * Hc;
    }
    shelfdraw::CaseScene sc;
    sc.dl = dl; sc.dist = cfm ? hubui::cases::cf::kDist : 6.5f; sc.eye = cfm ? hubui::cases::cf::kEye : 0.55f; sc.U = Hc; sc.cx = org.x + W * 0.5f; sc.hy = f0 - sc.eye * sc.U;
    // tint follows the centre case's console
    ImU32 t0 = ui::ACCENT, t1 = ui::ACCENT;
    if (n) console_colors(item_sys(D.flat[(size_t)CS.focus]), &t0, &t1);
    {   // ...but the focused game's own cover colour wins when it has one (computed once per texture, never from pixels per frame)
        using namespace hubui::cases;
        SDL_Texture* ft = nullptr;
        bool key_changed = false;
        if (n && !CS.no_art) {
            ft = art_of(cur_idx).tex;
            if (CS.key_idx != cur_idx || CS.key_sig != D.sig) { CS.key_idx = cur_idx; CS.key_sig = D.sig; CS.key_next = item_key(cur_idx); key_changed = true; }
        } else if (CS.key_idx != -1) { CS.key_idx = -1; CS.key_next.clear(); key_changed = true; }
        if (ft != CS.col_tex || key_changed) {
            CS.col_tex = ft; CS.col_key = CS.key_next; CS.col_have = false;
            if (ft) {
                const uint32_t c = cases_art_rgb(ft);
                Rgb8 a0, a1;
                if (c && ambient_from_art({(int)(c & 255), (int)((c >> 8) & 255), (int)((c >> 16) & 255)}, &a0, &a1)) {
                    t0 = IM_COL32(a0.r, a0.g, a0.b, 255); t1 = IM_COL32(a1.r, a1.g, a1.b, 255);
                    CS.col_have = true; CS.col_rgb = a0;
                }
            }
            CS.sc_art0 = CS.col_have ? t0 : 0; CS.sc_art1 = CS.col_have ? t1 : 0;
        }
        if (CS.sc_art0) { t0 = CS.sc_art0; t1 = CS.sc_art1; }
    }
    if (!CS.tint0) { CS.tint0 = t0; CS.tint1 = t1; }
    {
        const float k = reduced ? 1.f : 1.f - std::exp(-dt * 3.4f);   // a slow, smooth crossfade as you browse
        CS.tint0 = ui::mix(CS.tint0, t0, k); CS.tint1 = ui::mix(CS.tint1, t1, k);
    }
    sc.time = CS.clock;   // a double: no stall after days of uptime sc.motion = !reduced;
    {
        const float mv = n ? std::min(1.f, std::fabs(CS.pos.x - (float)CS.focus)) : 0.f;
        sc.spot = 1.f - 0.35f * mv;   // the spotlight dips a little while the carousel is moving
        sc.dim = CS.insp.x > 0.f ? std::min(1.f, CS.insp.x) : 0.f;
    }
    const ImVec2 p0 = org, p1(org.x + W, org.y + H);
    dl->PushClipRect(p0, p1, true);
    if (cfm) {   // Coverflow: the selected cover's colours, blurred, with a heavy vignette (cross-fades 1.1 s)
        cf_bg_update(n, n ? D.flat[(size_t)CS.focus] : -1, D.sig, CS.tint0 ? CS.tint0 : ui::ACCENT, CS.tint1 ? CS.tint1 : ui::ACCENT, CS.no_art, dt, reduced);
        shelfdraw::flow_background(sc, p0, p1, CFX.bg_cur, CS.tint0 ? CS.tint0 : ui::ACCENT, 1.f);
    } else shelfdraw::cases_stage_back(sc, p0, p1, CS.tint0, CS.tint1);

    // ---- descriptions: once the focus settles, the focused game and its two neighbours on each side are looked up (the back shows them) ----
    if (n && std::fabs(CS.pos.x - (float)CS.focus) < 0.08f && (CS.pf_focus != CS.focus || CS.pf_sig != D.sig)) {
        CS.pf_focus = CS.focus; CS.pf_sig = D.sig;
        for (int o = -2; o <= 2; ++o) {
            const int i = CS.focus + o;
            if (i < 0 || i >= n) continue;
            const int gi = D.flat[(size_t)i];
            if (!is_ghost(gi)) gameinfo_prefetch(A.lib[(size_t)gi], o == 0);
        }
    }
    // ---- poses ----
    struct Slot { int i; float d; shelfdraw::CasePose ps; shelfdraw::CaseDraw cd; ImVec2 mn, mx; float base; };
    static Slot slots[2 * kWindow + 4];
    int ns = 0;
    int first = 0, last = -1;
    if (n) window(CS.pos.x, n, &first, &last);
    const int ic = n ? std::max(0, std::min(n - 1, (int)std::lround(CS.pos.x))) : 0;
    const bool settled = n && std::fabs(CS.pos.x - (float)CS.focus) < 1.3f;
    const float fl = CS.flip.x, ins = std::max(0.f, std::min(1.f, CS.insp.x));
    const ImU32 fogc = ui::mix(IM_COL32(6, 7, 11, 255), CS.tint0 ? CS.tint0 : ui::ACCENT, 0.22f);
    const bool showing_back = fl > 0.02f && !CS.back_key.empty();
    // how far each side's neighbours must stand out for the centre case's width (blended between the two cases the carousel is between)
    float extra_l = 0.f, extra_r = 0.f;
    if (n > 1) {
        const int lo = std::max(0, std::min(n - 1, (int)std::floor(CS.pos.x))), hi = std::min(n - 1, lo + 1);
        const float fr = std::max(0.f, std::min(1.f, CS.pos.x - (float)lo));
        auto need = [&](int c, int nb) {
            if (nb < 0 || nb >= n) return 0.f;
            const hubui::shelf::Media mc = CS.media[(size_t)c], mn = CS.media[(size_t)nb];
            if (cfm) return hubui::cases::cf::neighbour_extra(case_dims(mc), hubui::cases::cf::display_scale(mc), case_dims(mn), hubui::cases::cf::display_scale(mn), nb > c);
            return std::max(0.f, neighbour_x(case_dims(mc), display_scale(mc), case_dims(mn), display_scale(mn)) - kNeighbourBase);
        };
        extra_r = need(lo, lo + 1) * (1.f - fr) + need(hi, hi + 1) * fr;
        extra_l = need(lo, lo - 1) * (1.f - fr) + need(hi, hi - 1) * fr;
    }
    // flip / inspect: the enlarged, forward centre case is wider on screen, so the neighbours stand out of its way (never intersecting it)
    const hubui::cases::CentreAdj cadj = hubui::cases::centre_adj(fl, ins, CS.settle.x);   // includes the settle bounce, so the push below already accounts for it
    // the enlarged case (any spin / pitch) must stay between the tab bar and the scrubber strip (flip: also above the title block)
    float fit_mul = 1.f;
    if (n && (fl > 0.01f || ins > 0.01f)) {
        const hubui::shelf::Media mc = CS.media[(size_t)ic];
        hubui::cases::FitScene fs;
        fs.U = sc.U; fs.eye = sc.eye; fs.dist = sc.dist; fs.hy = sc.hy;
        const float top_lim = tab_y + tab_h + sp(0.7f);
        const float bot_lim = (cfm ? info_y0 - sp(0.3f) : f0 + Hc * 0.24f) * (1.f - ins) + (strip_y - sp(0.4f)) * ins;
        if (cfm) {
            namespace cf = hubui::cases::cf;
            const float rest = cf::display_scale(mc) * cadj.scale_mul;
            fit_mul = hubui::cases::fit_centre_scale(case_dims(mc), rest, 0.55f * ins, cf::base_lift(case_dims(mc), rest) + 0.05f * ins + 0.025f, cf::kHeroZ + 0.6f * cadj.z, fs, top_lim, bot_lim);
        } else {
            const float rest = slot_pose(0.f).scale * display_scale(mc) * cadj.scale_mul;
            fit_mul = hubui::cases::fit_centre_scale(case_dims(mc), rest, 0.55f * ins, 0.05f * ins + 0.02f, cadj.z, fs, top_lim, bot_lim);
        }
    }
    float push_l = 0.f, push_r = 0.f;
    if (n > 1 && (fl > 0.01f || ins > 0.01f) && CS.focus >= 0 && CS.focus < n) {
        const hubui::shelf::Media mc = CS.media[(size_t)CS.focus];
        const CaseDims dc = case_dims(mc);
        const float sc_rest = cfm ? hubui::cases::cf::display_scale(mc) : display_scale(mc), pitch = std::fabs(CS.spin.pitch) * ins;
        SlotPose s1 = slot_pose(1.f);
        float hx_now = 0.f, hz_now = cadj.z, hx_rest = 0.f, hz_rest = 0.f;   // the selected case's x / z when flipped and at rest
        if (cfm) {
            namespace cf = hubui::cases::cf;
            const cf::Pose c1 = cf::slot(1.f);
            s1.x = c1.x; s1.yaw = c1.yaw; s1.z = c1.z; s1.scale = c1.scale;
            const float fm = std::max(smoothstep01(fl / 3.14159f), ins);
            hx_now = cf::kHeroX * (1.f - fm); hz_now = cf::kHeroZ + 0.6f * cadj.z; hx_rest = cf::kHeroX; hz_rest = cf::kHeroZ;
        }
        auto push_for = [&](int nb, float extra) {
            if (nb < 0 || nb >= n) return 0.f;
            const hubui::shelf::Media mn = CS.media[(size_t)nb];
            const float nsc = s1.scale * (cfm ? hubui::cases::cf::display_scale(mn) : display_scale(mn)), base = s1.x + extra;
            const float now = hubui::cases::flip_push(dc, sc_rest * cadj.scale_mul, hx_now, hz_now, pitch, case_dims(mn), s1.yaw, nsc, s1.z, base, sc.dist);
            const float rest = hubui::cases::flip_push(dc, sc_rest, hx_rest, hz_rest, 0.f, case_dims(mn), s1.yaw, nsc, s1.z, base, sc.dist);
            return std::max(0.f, now - rest);
        };
        push_r = push_for(CS.focus + 1, extra_r);
        push_l = push_for(CS.focus - 1, extra_l);
        // the centre case is also turned (yaw 0.13 at rest, any angle while inspected) - covered by the conservative width bound
    }
    const float tab_slide = reduced ? 0.f : CS.tab_dir * (1.f - smoothstep01(CS.intro)) * 1.5f;
    for (int i = first; i <= last && ns < 2 * kWindow + 4; ++i) {
        Slot& s = slots[ns];
        s.i = i;
        s.d = (float)i - CS.pos.x;
        const SlotPose sp0 = slot_pose(s.d);
        const float ad = std::fabs(s.d);
        const float c = std::max(0.f, 1.f - ad);   // 1 at the centre, 0 one slot away
        shelfdraw::CasePose& ps = s.ps;
        ps = shelfdraw::CasePose();
        if (cfm) {   // ---- Coverflow: a straight row, the selected case turned 22 degrees and to the left of the middle, the rest turned 50 degrees ----
            namespace cf = hubui::cases::cf;
            const cf::Pose cp = cf::slot(s.d);
            const hubui::shelf::Media mm = CS.media[(size_t)i];
            const float fm = std::max(smoothstep01(fl / 3.14159f), ins);   // 0 browsing, 1 flipped / inspected: the selected case comes to the middle, turned square
            ps.x = cp.x + c * (-cf::kHeroX) * fm + (s.d < 0.f ? -neighbour_shift(ad, extra_l, push_l) : neighbour_shift(ad, extra_r, push_r));
            ps.z = cp.z + c * 0.6f * cadj.z;
            ps.yaw = cp.yaw + c * (fl - cf::kHeroYaw * fm);
            ps.pitch = cp.pitch * (1.f - c * fm);
            ps.scale = cp.scale * cf::display_scale(mm) * (1.f + c * (cadj.scale_mul - 1.f)) * (1.f + c * (fit_mul - 1.f));
            ps.alpha = cp.alpha * (0.15f + 0.85f * CS.intro);
            if (tab_slide != 0.f) ps.x += tab_slide;
            ps.lift = cf::base_lift(case_dims(mm), ps.scale) + cp.lift;
            s.base = ps.lift;
            if (c > 0.f && !reduced) {   // idle loop (6 s): a small bob, a slow turn, only once the carousel has settled
                const float calm = (1.f - ins) * (1.f - std::min(1.f, fl / 3.14159f)) * CFX.idle_w;
                const cf::Idle id = cf::idle(CFX.idle_t);
                ps.lift += c * calm * id.lift; ps.yaw += c * calm * id.yaw; ps.pitch += c * calm * id.pitch;
            }
            ps.dim = 1.f - c;
        } else {
            ps.x = sp0.x + (s.d < 0.f ? -neighbour_shift(ad, extra_l, push_l) : neighbour_shift(ad, extra_r, push_r)); ps.z = sp0.z; ps.yaw = sp0.yaw; ps.scale = sp0.scale * display_scale(CS.media[(size_t)i]);
            ps.alpha = sp0.alpha * (0.15f + 0.85f * CS.intro);
            if (tab_slide != 0.f) ps.x += tab_slide;   // a console change: the whole row slides in from the side the new console sits on
            // flip: the centre case turns over, rising toward the viewer; the neighbours stand out of its way (push_l / push_r)
            ps.yaw += c * fl - c * 0.13f;   // the centre case sits turned a touch so its side shows a little depth
            ps.z += c * cadj.z;
            ps.scale *= (1.f + c * (cadj.scale_mul - 1.f)) * (1.f + c * (fit_mul - 1.f));
            if (c > 0.f && !reduced) {   // idle: the case breathes (a slow float and a hint of sway)
                const float calm = (1.f - ins) * (1.f - std::min(1.f, fl / 3.14159f));
                ps.lift += c * calm * hubui::cases::idle_bob(CS.clock);
                ps.yaw += c * calm * hubui::cases::idle_sway(CS.clock);
            }
        }
        // inspect: the case comes forward and turns freely
        if (c > 0.f && ins > 0.001f) {
            ps.lift += c * ins * 0.05f;
            ps.yaw = ps.yaw * (1.f - c * ins) + (CS.spin.yaw) * c * ins;
            ps.pitch = CS.spin.pitch * c * ins;
        }
        ps.fog = fogc;
        ps.refl = c > 0.5f ? 0.34f : 0.28f;
        ps.refl_detail = ad < 1.6f;
        const int idx = D.flat[(size_t)i];
        shelfdraw::CaseDraw& cd = s.cd;
        cd = shelfdraw::CaseDraw();
        cd.media = CS.media[(size_t)i];
        cd.seed = item_hash(idx);
        cd.title = title_c(idx);
        const bool sw2 = CS.sysv[(size_t)i] == CasesState::kSw2Slot;   // a Switch 2 game (System::Switch, nx2)
        const hub::System sy = sw2 ? hub::System::Switch : (hub::System)CS.sysv[(size_t)i];
        cd.sys_name = hub::system_name(sy);
        cd.sys_short = sys_short_c(sy);
        if (sy == hub::System::Switch) {   // Switch 2 games have their own banner; HUB_SHOT_NX2 (screenshots) makes every Switch case one
            static const bool shot_nx2 = g_headless && std::getenv("HUB_SHOT_NX2") != nullptr;
            cd.nx2 = shot_nx2 || sw2;
            if (cd.nx2) { cd.sys_name = "Nintendo Switch 2"; cd.sys_short = "SWITCH 2"; }
        }
        const int si = CS.sysv[(size_t)i];
        if (!CS.sc_have[si]) { if (sw2) console_colors(hub::kConsoleSwitch2, &CS.sc0[si], &CS.sc1[si]); else system_colors(sy, &CS.sc0[si], &CS.sc1[si]); CS.sc_have[si] = true; }
        cd.c0 = CS.sc0[si]; cd.c1 = CS.sc1[si];
        cd.ghost = is_ghost(idx);
        cd.fav = item_fav(idx);
        if (!CS.no_art && (ad <= 2.5f || (settled && ad <= (cfm ? 6.6f : 5.2f)))) {
            const ArtRef art = art_of(idx);
            cd.art = art.tex; cd.art_w = art.w; cd.art_h = art.h;
            if (sy == hub::System::Switch) { int iw = 0, ih = 0; if (SDL_Texture* it = cases_shot_icon(&iw, &ih)) { cd.art = it; cd.art_w = iw; cd.art_h = ih; } }
            if (cd.art && sy == hub::System::Switch && hubui::cases::is_square_art(cd.art_w, cd.art_h)) cd.art_blur = cases_art_blur(cd.art);   // only the square Switch icons use it
            if (cd.art) cd.art_col = cases_art_rgb(cd.art);   // the generated spine / insert colours follow the front art
            if (ad <= 2.5f && cases_has_full(sy)) {   // a full cover scan (back | spine | front): one texture, the faces are uv sub-rects of it
                int fw = 0, fh = 0;
                SDL_Texture* ft = nullptr;
                if (is_ghost(idx)) { const hubui::fg::Ghost& gh = ghost_of(idx); ft = hubart::get_ghost(gh.sys, gh.key, gh.cid, gh.title, hubart::Kind::FullCover, &fw, &fh, gh.hint); }
                else ft = hubart::get(A.lib[(size_t)idx], hubart::Kind::FullCover, &fw, &fh);
                if (!ft) ft = cases_shot_full(&fw, &fh);
                if (ft && fw > 0 && fh > 0) {
                    cd.full = ft; cd.full_w = fw; cd.full_h = fh;
                    hubart::fullcover_split(fw, fh, hubui::cases::nominal_cover_aspect(cd.media), &cd.full_back_x1, &cd.full_front_x0);
                }
            }
        }
        if (c > 0.5f && showing_back && CS.back_key == item_key(idx)) cd.back = &CS.back;   // only the game it was collected for
        shelfdraw::cases_bounds(sc, cd.media, ps, &s.mn, &s.mx);
        {   // cases fade out toward the edges of the screen instead of being cut off by them
            const float ex = 0.5f * (s.mn.x + s.mx.x);
            ps.alpha *= smoothstep01(std::min(ex - p0.x, p1.x - ex) / std::max(1.f, W * 0.13f));
            if (cfm) ps.fog = ui::mix(shelfdraw::flow_grid_at(CFX.bg_cur, std::max(0.f, std::min(1.f, (ex - p0.x) / W)), 0.5f), IM_COL32(0, 0, 0, 255), 0.4f);   // a fading case melts into the background
        }
        ++ns;
    }

    // ---- reflections (far to near), the veil that fades them into the floor, then the floor details ----
    auto each_far_to_near = [&](auto&& fn) {
        for (int k = 0; k < ns; ++k) if (slots[k].i < ic) fn(slots[k]);
        for (int k = ns - 1; k >= 0; --k) if (slots[k].i > ic) fn(slots[k]);
        for (int k = 0; k < ns; ++k) if (slots[k].i == ic) fn(slots[k]);
    };
    if (cfm) {   // Coverflow: a faint glow on the floor, soft shadows under every case, a short faint reflection of the selected one only
        shelfdraw::flow_floor_glow(sc, p0, p1, CS.tint0 ? CS.tint0 : ui::ACCENT, f0);
        for (int k = 0; k < ns; ++k) shelfdraw::flow_shadow(sc, slots[k].cd.media, slots[k].ps, slots[k].base, 1.f);
        for (int k = 0; k < ns; ++k)
            if (slots[k].i == ic && std::fabs(slots[k].d) < 0.5f) shelfdraw::flow_reflection(sc, slots[k].cd, slots[k].ps, (1.f - std::min(1.f, fl / 0.5f)) * (1.f - std::min(1.f, ins * 4.f)) * (1.f - std::fabs(slots[k].d) * 2.f));
    } else {
        each_far_to_near([&](Slot& s) { if (std::fabs(s.d) <= 7.f) shelfdraw::cases_case(sc, s.cd, s.ps, true); });
        shelfdraw::cases_veil(sc, p0, p1, CS.tint0, CS.tint1, 1.f);
        shelfdraw::cases_stage_front(sc, p0, p1, CS.tint0, CS.tint1);
    }

    // ---- hit boxes (left to right; the centre case claims its whole box) ----
    if (n && ns > 0 && !CS.menu_open && !nav_blocking()) {
        int a0 = -1;
        for (int k = 0; k < ns; ++k) if (slots[k].i == ic) a0 = k;
        float xs[2 * kWindow + 5];
        float fy = f0 + Hc * 0.04f, ty = f0 - Hc * (cfm ? 1.25f : 1.08f);
        if (cfm) {   // the tab row, the menu button and the add banner keep their clicks, the info panel keeps its buttons
            ty = std::max(ty, std::max(band_top, tab_y + tab_h + sp(0.4f)));
            fy = std::min(fy, info_y0 - sp(0.2f));   // the info panel's clamp always wins: a hit rect that no longer fits is dropped below
        }
        for (int k = 0; k < ns; ++k) xs[k] = 0.5f * (slots[k].mn.x + slots[k].mx.x);
        float bd[2 * kWindow + 5];   // boundary k sits between slot k-1 and slot k
        bd[0] = xs[0] - sc.U * 0.1f;
        for (int k = 1; k < ns; ++k) bd[k] = 0.5f * (xs[k - 1] + xs[k]);
        bd[ns] = xs[ns - 1] + sc.U * 0.1f;
        if (a0 >= 0) { bd[a0] = std::min(bd[a0], slots[a0].mn.x); bd[a0 + 1] = std::max(bd[a0 + 1], slots[a0].mx.x); }
        int nav_to = -1;
        bool centre_click = false, centre_act = false, centre_det = false, centre_press = false;
        bool centre_hover = false;
        for (int k = 0; k < ns; ++k) {
            const Slot& s = slots[k];
            const int idx = D.flat[(size_t)s.i];
            const ImVec2 q0(std::max(bd[k], p0.x), ty), q1(std::min(bd[k + 1], p1.x), fy);
            if (q1.x - q0.x < 2.f || q1.y - q0.y < 4.f) continue;
            const CHit h = cases_hit(item_hash(idx), q0, q1, s.i == CS.focus);
            if (!G.focus_key.empty() && s.i == CS.focus && G.focus_key == item_key(idx)) { apply_pending_focus(idx); G.focus_quiet = false; }
            if (s.i == CS.focus) { centre_click = h.clicked; centre_act = h.activated; centre_det = h.details; centre_press = h.pressed; centre_hover = h.hovered; }
            else {
                if (h.focused && io.NavVisible && nav_to < 0 && CS.mode != Mode::Inspect) nav_to = s.i;
                if (h.clicked && !h.details && !CS.dragged) { cases_goto(D, s.i, false, true); }
                else if (h.details && !is_ghost(idx)) { A.sel_game = A.lib[(size_t)idx].key; A.show_details = true; }
            }
        }
        if (CS.mode == Mode::Inspect) {   // the arrows spin the case here, so keep the nav focus on it
            if (!G.focus_key.empty()) {} else { G.focus_key = item_key(D.flat[(size_t)CS.focus]); G.focus_quiet = false; }
        }
        if (nav_to >= 0 && nav_to != CS.focus) {
            int target = nav_to;
            if (held_dir != 0 && CS.hold_t > 0.f) {   // holding a direction accelerates
                const int extra = nav_hold_boost(CS.hold_t) - 1;
                target = clamp_index(nav_to + held_dir * extra, n);
                if (extra >= 1) NV.fast_t = std::max(NV.fast_t, 0.35f);
            }
            cases_goto(D, target, target - nav_to >= 4 || nav_to - target >= 4, target != nav_to);
        }
        // a drag on the centre case inspects it; a click plays / opens details
        if (ImGui::IsMouseClicked(0)) { CS.drag_ok = centre_hover && CS.mode != Mode::Flip; CS.dragged = false; }
        if (CS.drag_ok && ImGui::IsMouseDown(0) && ImGui::IsMouseDragging(0, sp(0.6f))) {
            if (CS.mode == Mode::Browse) { CS.mode = Mode::Inspect; shot_trace("cases-inspect", "drag"); }
            CS.dragged = true;
            if (CS.mode == Mode::Inspect) CS.spin = spin_apply(CS.spin, io.MouseDelta.x * 0.011f, io.MouseDelta.y * 0.006f);
        }
        if (ImGui::IsMouseReleased(0)) CS.drag_ok = false;
        if (!CS.dragged) {
            if (centre_det && !is_ghost(cur_idx)) deliver(cur_idx, [] { TileResult r; r.details = true; r.clicked = true; return r; }());
            else if (centre_click && CS.mode == Mode::Flip) { CS.mode = Mode::Browse; }
            else if (centre_click && CS.mode == Mode::Browse) { TileResult r; r.clicked = true; r.hovered = true; deliver(cur_idx, r); }
            else if (centre_act && CS.mode == Mode::Browse) { TileResult r; r.activated = true; r.focused = true; deliver(cur_idx, r); }
        }
        (void)centre_press;
        if (!ImGui::IsMouseDown(0)) CS.dragged = false;
    }

    // ---- the cases, far to near, each with its floor shadow ----
    each_far_to_near([&](Slot& s) {
        if (s.i == ic && ins > 0.01f) dl->AddRectFilled(p0, p1, IM_COL32(0, 0, 0, (int)(170.f * ins)));   // dim the neighbours: a scrim between them and the inspected case
        if (cfm) {   // the disc / cartridge that slid out from behind this case
            namespace cf = hubui::cases::cf;
            const float am = CFX.media.amount(s.i);
            if (am > 0.004f) {
                shelfdraw::MediaDraw md;
                md.media = s.cd.media; md.art = s.cd.art; md.art_w = s.cd.art_w; md.art_h = s.cd.art_h; md.c0 = s.cd.c0; md.c1 = s.cd.c1; md.nx2 = s.cd.nx2;
                md.scale = s.ps.scale; md.x = s.ps.x; md.z = s.ps.z;
                md.centre_y = s.ps.lift + 0.5f * case_dims(s.cd.media).h * s.ps.scale;
                md.item_yaw = (s.d < 0.f ? -cf::kNbYaw : cf::kNbYaw) * std::min(1.f, std::fabs(s.d));
                const int k = (int)(&s - slots);
                if (k + 1 < ns && slots[k + 1].i == s.i + 1) md.far_limit = ((slots[k + 1].mn.x - sc.cx) / sc.U) / (sc.dist / std::max(0.4f, sc.dist + s.ps.z)) - 0.02f;
                md.amount = am; md.alpha = s.ps.alpha; md.time = CS.clock;
                shelfdraw::cases_media(sc, md);
            }
        } else shelfdraw::cases_shadow(sc, s.cd, s.ps);
        shelfdraw::cases_case(sc, s.cd, s.ps, false);
    });

    if (!cfm) shelfdraw::cases_vignette(sc, p0, p1, 0.55f + 0.35f * ins);

    // ---- the title block under the centre case: title + favourite star, a console chip with the facts, and the play history ----
    if (n && cfm) {
        cf_info_panel(dl, org, W, info_y0, info_y1, tight, D.flat[(size_t)CS.focus], can, ins, dt, reduced, n, D.sig);
    } else if (n) {
        const int idx = cur_idx;
        const float maxw = W * 0.78f;
        const int tick = (int)(CS.clock / 5.f);   // the played line ("3 days ago") is refreshed every few seconds
        if (CS.text_focus != CS.focus || CS.text_sig != D.sig || std::fabs(CS.text_w - maxw) > 2.f || CS.chip_font != tsz || CS.text_tick != tick) {
            const bool new_game = CS.text_focus != CS.focus;
            CS.text_focus = CS.focus; CS.text_sig = D.sig; CS.text_w = maxw; CS.chip_font = tsz; CS.text_tick = tick;
            if (new_game) { CS.tl_a = reduced ? 1.f : 0.f; CS.tl_slide = reduced ? 0.f : 1.f; }
            CS.title_txt = ui::ellipsize(tfont, tsz, item_title(idx), maxw);
            int year = 0, players = item_players(idx);
            std::string genre;
            const bool ghost = is_ghost(idx);
            if (!ghost) {
                const hub::GameEntry& e = A.lib[(size_t)idx];
                const GameInfo* cat = catalog_for(e);
                CaseInfo ci;
                gameinfo_case_info(e, cat ? cat->title : std::string(), false, &ci);
                year = ci.year > 0 ? ci.year : (cat ? cat->year : 0);
                if (ci.players > 0) players = ci.players;
                else if (cat && cat->max_players > 0) players = cat->max_players;
                genre = !ci.genre.empty() ? ci.genre : (cat ? cat->genre : std::string());
            }
            CS.sub_txt = subtitle_text(hub::console_name(item_sys(idx)), year, players);
            const char* lab = tab_label(item_sys(idx));
            CS.chip_txt = console_chip(lab ? lab : hub::console_name(item_sys(idx)), false);   // tab_label("switch2") is already "Switch 2"
            ImU32 cc0 = ui::ACCENT, cc1 = ui::ACCENT;
            console_colors(item_sys(idx), &cc0, &cc1);
            CS.chip_col = cc0;
            const std::string dot = "  \xC2\xB7  ";
            std::string m;
            auto add = [&](const std::string& s) { if (!s.empty()) { if (!m.empty()) m += dot; m += s; } };
            if (year > 0) add(std::to_string(year));
            if (players == 1) add("1 player"); else if (players > 1) add("1-" + std::to_string(players) + " players");
            add(genre);
            {   // the facts and the played line never run wider than the stage: ellipsized to the room left beside the chip
                ImFont* bf = ui::F.bold ? ui::F.bold : cf;
                const float cfs = cf->FontSize;
                const float chip_w = bf->CalcTextSizeA(cfs, FLT_MAX, 0.f, CS.chip_txt.c_str()).x + cfs * 1.3f, gap = cfs * 0.7f;
                CS.meta_txt = m.empty() ? m : ui::ellipsize(cf, cfs, m.c_str(), std::max(cfs * 4.f, maxw - chip_w - gap));
            }
            if (ghost) CS.played_txt = "From a friend's library";
            else {
                const hub::GameState& gs = gstate(A.lib[(size_t)idx].key);
                CS.played_txt = cf_played_line(gs, dot);
            }
        }
        if (CS.played_clamp != CS.played_txt) { CS.played_clamp = CS.played_txt; CS.played_txt = ui::ellipsize(cf, cf->FontSize, CS.played_txt.c_str(), maxw); CS.played_clamp = CS.played_txt; }
        ui::anim(CS.tl_a, 1.f, 9.f); ui::anim(CS.tl_slide, 0.f, 9.f);
        if (reduced) { CS.tl_a = 1.f; CS.tl_slide = 0.f; }
        const float moving = std::min(1.f, std::fabs(CS.pos.x - (float)CS.focus) * 0.8f);
        const float ta = (1.f - moving * 0.85f) * (0.2f + 0.8f * CS.intro) * (1.f - 0.5f * ins) * CS.tl_a * (1.f - smoothstep01(NV.jump_t));   // the quick-jump panel sits over the title block: the block steps aside while it is open   // dimmed, never gone, while inspecting
        const float rise = CS.tl_slide * cf->FontSize * 0.7f;
        const ImVec2 ts = tfont->CalcTextSizeA(tsz, FLT_MAX, 0.f, CS.title_txt.c_str());
        const float ty = f0 + Hc * 0.28f + rise;
        const float tx = sc.cx - ts.x * 0.5f;
        shelfdraw::glow_text(dl, tfont, tsz, ImVec2(tx, ty), ui::scale_alpha(IM_COL32(255, 255, 255, 255), ta), CS.tint1 ? ui::mix(CS.tint0, IM_COL32_WHITE, 0.35f) : ui::ACCENT, ta, CS.title_txt.c_str());
        // row 2: the console chip and the facts
        {
            ImFont* bf = ui::F.bold ? ui::F.bold : cf;
            const float cfs = cf->FontSize;
            const ImVec2 cts = bf->CalcTextSizeA(cfs, FLT_MAX, 0.f, CS.chip_txt.c_str());
            const ImVec2 mts = CS.meta_txt.empty() ? ImVec2(0, 0) : cf->CalcTextSizeA(cfs, FLT_MAX, 0.f, CS.meta_txt.c_str());
            const float ch = cfs * 1.42f, cw = cts.x + cfs * 1.3f, gap = CS.meta_txt.empty() ? 0.f : cfs * 0.7f;
            const float rx0 = sc.cx - (cw + gap + mts.x) * 0.5f, ry = ty + tsz * 1.22f + sp(0.1f);
            const ImVec2 c0p(rx0, ry), c1p(rx0 + cw, ry + ch);
            const ImU32 chip = ui::scale_alpha(CS.chip_col, ta);
            dl->AddRectFilled(c0p, c1p, chip, ch * 0.5f);
            dl->AddRectFilledMultiColor(ImVec2(c0p.x + ch * 0.4f, c0p.y + 1.f), ImVec2(c1p.x - ch * 0.4f, c0p.y + ch * 0.5f), IM_COL32(255, 255, 255, (int)(52 * ta)), IM_COL32(255, 255, 255, (int)(52 * ta)), IM_COL32(255, 255, 255, 0), IM_COL32(255, 255, 255, 0));
            const float luma = (0.2126f * (CS.chip_col & 255) + 0.7152f * ((CS.chip_col >> 8) & 255) + 0.0722f * ((CS.chip_col >> 16) & 255)) / 255.f;
            dl->AddText(bf, cfs, ImVec2(c0p.x + (cw - cts.x) * 0.5f, ry + (ch - cts.y) * 0.5f), ui::scale_alpha(chip_wants_dark_ink(luma) ? IM_COL32(18, 20, 28, 255) : IM_COL32_WHITE, ta), CS.chip_txt.c_str());
            if (!CS.meta_txt.empty()) dl->AddText(cf, cfs, ImVec2(c1p.x + gap, ry + (ch - mts.y) * 0.5f), ui::scale_alpha(ui::TEXT, ta * 0.86f), CS.meta_txt.c_str());
            // row 3: last played and total time
            const ImVec2 pts = cf->CalcTextSizeA(cfs, FLT_MAX, 0.f, CS.played_txt.c_str());
            dl->AddText(cf, cfs, ImVec2(sc.cx - pts.x * 0.5f, ry + ch + sp(0.3f)), ui::scale_alpha(ui::TEXT3, ta), CS.played_txt.c_str());
        }
        // favourite star beside the title (it pops with a burst of sparks when toggled); a ring fills while X is held down
        const bool fav = item_fav(idx);
        const float sr = tsz * 0.62f;
        const ImVec2 sc_pos(tx + ts.x + sr * 1.4f, ty + tsz * 0.55f);
        const float pop = (CS.fav_flash > 0.01f && !reduced) ? 1.f + 0.7f * std::sin(3.14159f * std::min(1.f, (1.f - CS.fav_flash) * 1.6f)) : 1.f;
        if (fav) ui::icon(dl, ui::Icon::StarFilled, sc_pos, sr * 2.f * pop, ui::scale_alpha(IM_COL32(255, 214, 70, 255), ta));
        if (CS.x_t > 0.12f && !CS.x_fav) {
            const float pr = std::min(1.f, CS.x_t / kFavHold);
            ui::icon(dl, ui::Icon::Star, sc_pos, sr * 2.f, IM_COL32(255, 214, 70, 200));
            dl->PathArcTo(sc_pos, sr * 1.35f, -1.5708f, -1.5708f + 6.2831f * pr, 28);
            dl->PathStroke(IM_COL32(255, 214, 70, 230), 0, sp(0.25f));
        }
        if (CS.fav_flash > 0.01f) {
            const float k = 1.f - CS.fav_flash;
            dl->AddCircle(sc_pos, sr * (1.4f + 2.2f * k), IM_COL32(255, 214, 70, (int)(200 * CS.fav_flash)), 28, sp(0.25f));
            for (int i = 0; i < 8 && !reduced; ++i) {   // sparks
                const float an = 6.2831853f * ((float)i + 0.5f) / 8.f;
                const float r0 = sr * (1.5f + 2.0f * k), r1 = r0 + sr * (0.5f + 0.5f * (1.f - k));
                dl->AddLine(ImVec2(sc_pos.x + std::cos(an) * r0, sc_pos.y + std::sin(an) * r0), ImVec2(sc_pos.x + std::cos(an) * r1, sc_pos.y + std::sin(an) * r1), IM_COL32(255, 224, 120, (int)(230 * CS.fav_flash)), sp(0.2f));
            }
        }
    } else {
        const char* m1 = A.search_buf[0] ? "No games match your search" : "No games in this console yet";
        const ImVec2 ms = tfont->CalcTextSizeA(tfont->FontSize, FLT_MAX, 0.f, m1);
        dl->AddText(tfont, tfont->FontSize, ImVec2(sc.cx - ms.x * 0.5f, f0 - Hc * 0.6f), ui::TEXT, m1);
        const char* m2 = "Pick another console with LB / RB, or change the search.";
        const ImVec2 m2s = cf->CalcTextSizeA(cf->FontSize, FLT_MAX, 0.f, m2);
        dl->AddText(cf, cf->FontSize, ImVec2(sc.cx - m2s.x * 0.5f, f0 - Hc * 0.6f + tfont->FontSize * 1.3f), ui::TEXT2, m2);
    }

    cases_tabs(dl, org, W, tab_y, tab_h, active_tab, can);
    {   // the menu affordance in the top-left corner: a small round button with three bars
        const float bs = tab_h;
        const ImVec2 b0(org.x + sp(1.4f), tab_y), b1(b0.x + bs, b0.y + bs);
        ImGui::PushID("casesmenubtn");
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);   // the pad reaches the menu with Start
        ImGui::SetCursorScreenPos(b0);
        const bool pressed = ImGui::InvisibleButton("m", ImVec2(bs, bs));
        ImGui::PopItemFlag();
        const bool hov = ImGui::IsItemHovered();
        const ImVec2 c((b0.x + b1.x) * 0.5f, (b0.y + b1.y) * 0.5f);
        dl->AddCircleFilled(c, bs * 0.5f, ui::with_alpha(ui::PANEL, hov || CS.menu_open ? 0.95f : 0.62f), 32);
        dl->AddCircle(c, bs * 0.5f, ui::HAIRLINE, 32, 1.f);
        for (int i = -1; i <= 1; ++i) dl->AddRectFilled(ImVec2(c.x - bs * 0.2f, c.y + (float)i * bs * 0.13f - 1.f), ImVec2(c.x + bs * 0.2f, c.y + (float)i * bs * 0.13f + 1.5f), hov || CS.menu_open ? ui::TEXT : ui::TEXT2, 1.f);
        if (hov) ImGui::SetTooltip("Menu  (Start or Esc)");
        if (pressed) lib_cases_menu_toggle();
        ImGui::PopID();
    }
    if (n > 0 && cases_own_empty() && A.sys_filter.empty() && !A.search_buf[0] && CS.insp.x < 0.05f && CS.flip.x < 0.05f)   // only friends' / shared games so far: still point at Add games
        if (cases_add_banner(dl, org, W, tab_y + tab_h + sp(1.5f), can)) add_games_open();
    cases_hints(dl, org, W, hint_y, hint_h);
    nav_draw(dl, org, sz, tab_y, tab_h, strip_y, strip_h, ImVec2(sc.cx, f0 - Hc * 0.5f), Hc, D);
    dl->PopClipRect();

    // ---- screenshot aids (HUB_SHOT_CASES=browse|flip|inspect|cartridge|missingart) ----
    if (!CS.shot_applied && n > 0 && !CS.shot_mode.empty() && A.scanned_once) {
        CS.shot_applied = true;
        int target = std::min(n - 1, std::max(0, n / 5));
        bool by_index = false;
        if (const char* si = std::getenv("HUB_SHOT_CASES_INDEX")) { target = std::min(n - 1, std::max(0, std::atoi(si))); by_index = true; }   // screenshots: the Nth case of the shown list (a console tab's own order)
        cases_goto(D, by_index ? target : CS.focus > 0 ? CS.focus : target, false, false);
        CS.pos.x = (float)CS.focus;
        nav_shot_apply(CS.shot_mode, D);
        if (CS.shot_mode == "flip") { CS.mode = Mode::Flip; if (!is_ghost(D.flat[(size_t)CS.focus])) cases_collect_back(D.flat[(size_t)CS.focus]); CS.flip.x = 3.14159f; CS.flip.v = 0; }
        else if (CS.shot_mode == "inspect") {
            CS.mode = Mode::Inspect; CS.spin.yaw = 0.62f; CS.spin.pitch = -0.2f; CS.insp.x = 1.f;
            if (const char* sp_ = std::getenv("HUB_SHOT_SPIN")) std::sscanf(sp_, "%f,%f", &CS.spin.yaw, &CS.spin.pitch);   // screenshots: "yaw,pitch" in radians (e.g. 1.2,0 shows the spine)
        }
        CS.intro = 1.f;
    }
    ImGui::SetCursorScreenPos(org);
    ImGui::Dummy(sz);
    cases_menu_overlay(org, sz);
}
