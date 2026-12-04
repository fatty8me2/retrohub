#pragma once

/* app.h - shared state, types and declarations of the hub UI. Every src/hub/*.cpp UI file includes only this. */

#define SDL_MAIN_HANDLED
#define IMGUI_DEFINE_MATH_OPERATORS
#include <SDL.h>
#include "changelog.h"
#include "runner_ctl.h"
#include <SDL_syswm.h>
#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"
#include "imgui_internal.h"

#include "plat/plat.h"
#if RH_WIN
#include <windows.h>
#include <shobjidl.h>
#include <winhttp.h>
#include <shellapi.h>
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "art.h"
#include "dupes_logic.h"
#include "real_boot.h"
#include "updater.h"
#include "update_apply.h"
#include "games.h"
#include "emulators.h"
#include "pcsx2.h"
#include "controls.h"
#include "netplay_dolphin.h"
#include "library.h"
#include "osk.h"
#include "friend_games.h"
#include "logic.h"
#include "settings_tabs.h"
#include "lockout_logic.h"
#include "tv_mode.h"
#include "savestore.h"
#include "history.h"
#include "playstats.h"
#include "cloud.h"
#include "cloud_engine.h"
#include "cloud_ui_logic.h"
#include "shell_integration.h"
#include "invite.h"
#include "session.h"
#include "netplay_3ds_run.h"
#include "ui_kit.h"
#include "game_settings.h"
#include "launch_settings.h"
#include "kanto.h"
#include "results.h"

#include "hub_version.h"

using hub::GameInfo;
using hub::RomFile;

using ui::button;
using ui::chip;
using ui::gradient_round_rect;
using ui::mix;
using ui::pill;
using ui::pill_at;
using ui::sp;
using ui::with_alpha;


/* shared constants (internal linkage: every file gets its own copy) */
static float& S = ui::S;  // DPI scale (lives in ui_kit)
static const ImU32& COL_ACCENT = ui::ACCENT;
static const ImU32& COL_GOOD = ui::GOOD;
static const ImU32& COL_BAD = ui::BAD;
static const ImU32& COL_WARN = ui::WARN;
static const ImU32& COL_PANEL = ui::PANEL;
static const ImU32& COL_PANEL2 = ui::PANEL2;
static const char* kNativeKey = "native:smash64";
static const float kTileAspect = 1.3f;   // tile width / height, shared by shelves, grid and hero art
static const ImU32 COL_REMIX = IM_COL32(250, 150, 40, 255);


/* ============================ types ============================ */

enum class Page { Library, Discover /* recommended games per console */, Online, Saves, Controllers, Settings, About /* the "Updates" page: version, update button, patch notes */, Admin /* owner only: accounts, bans, approvals */ };

enum class LibView { Home, All };

/* A transient message (bottom right). */
struct Toast {
    std::string text;
    ImU32 col = 0;
    double t0 = 0, until = 0;
    bool top = false;   // stacks from the top edge instead of the bottom (keeps the chat input clear)
    std::string action_label;      // optional clickable action ("Play"); runs on a click on the toast
    std::function<void()> action;
    bool confirm = false;          // the action leaves a room or cannot be undone ("Leave and join"): Y takes it only after a longer look (padspots_logic.h)
};

/* Smooth horizontal scroll state of one shelf. */
struct ShelfState {
    float scroll = 0, target = 0;
    int focus_idx = -1;
    bool pressed = false, dragging = false;     // click-and-drag panning
    float press_x = 0, press_y = 0, press_scroll = 0;
    hubui::FRect rect;                          // visible screen rect of the row (for wheel routing)
    float max_scroll = 0, tw = 0, gap = 0;
    int frame = -100;                           // frame this row was last drawn
};

struct RoomProf { std::string avatar, game, status; };   // a room member's tiny profile (kind "prof")
struct ChatLine {
    std::string who, text;
    int slot = -1;                          // sender slot (-1 = system line)
    int seq = 0;                            // sender-side line number (0 = old client: cannot be reacted to)
    std::map<std::string, std::string> rx;  // reactor name -> reaction code (common/profile.h)
};

/* Native handles the UI state holds (docs/MACOS.md). On Windows they are the Win32 types, unchanged. On macOS:
 * - NativeWindow: the hub's NSWindow* (from SDL_GetWindowWMInfo), or another app's window id; never dereferenced in shared code.
 * - ProcHandle: the running game / emulator process. Shared code only tests and clears it (`if (A.proc)`, `A.proc != nullptr`,
 *   `A.proc = nullptr`); waiting, exit codes and killing go through hubproc (proc_spawn.h), which reads the pid / group here. */
#if RH_WIN
using NativeWindow = HWND;
using ProcHandle = HANDLE;
#else
using NativeWindow = void*;
struct ProcHandle {
    int pid = 0;
    int pgid = 0;                 // process group (== pid when started in its own group, the job-object equivalent)
    uint64_t start_time_us = 0;   // pairs with pid to detect pid reuse
    ProcHandle() = default;
    ProcHandle(std::nullptr_t) {}
    explicit operator bool() const { return pid > 0; }
    bool operator==(std::nullptr_t) const { return pid <= 0; }
    bool operator!=(std::nullptr_t) const { return pid > 0; }
    bool operator==(const ProcHandle& o) const { return pid == o.pid && start_time_us == o.start_time_us; }
    bool operator!=(const ProcHandle& o) const { return !(*this == o); }
};
#endif

/* The game currently running as a child process. */
struct RunInfo {
    std::string key, system_short, title;
    uint64_t start_unix = 0;
    unsigned long long start_tick = 0;   // GetTickCount64 / plat::tick_ms
    bool track = true;      // record play time / touch the save vault (false for the native Smash port)
    bool online = false;
    bool room = false;                  // started by the room's launch message (host-synced session): ends when the host leaves
    bool dropin = false;                // retrorun --dropin joiner: exit codes 9/10/11 mean "full / friend must update / transfer failed"
    std::string left_name;              // set when the host left mid-game: the exit notice names them
    bool pad_exit = false;              // RetroHub watches the pads for Back+Start (1 s) and closes this game gracefully
    std::function<void()> pad_exit_fn;  // custom graceful close (Kanto Together); default: WM_CLOSE to the game's windows
    std::string o2r_prep;   // native Smash only: BattleShip.o2r path, shown as "Preparing" while it is missing ("" otherwise)
    std::function<void()> after_exit;   // runs once when the process ended (3DS/Wii U: copy the emulator save folder into the vault)
    std::string ctl_path, shot_dir;     // runner control file (src/common/runner_ctl.h) and screenshots folder; empty = runner has no control channel
    bool remote_play = false;           // Wii U remote play: this process is streamrun --guest (exit codes follow docs/REMOTE_PLAY.md)
    int dsu_players = 0;                // Wii U remote play HOST: guests' pads (Cemu players 2..1+n) are DSU slots 0..n-1 in the Cemu profiles; 0 = every normal launch
    std::string result_file;            // native Smash online: SSB64_RESULT_FILE the game writes the finished match to (rivalries)
    std::string controls_path, controls_sys;   // built-in runner started with --controls <file>: the file the hub rewrites + the profile system ("n64","retro","ps1","nes","snes"); empty = nothing to reload
    int emu_kind = -1;                  // external emulator session: hubemu::Kind (crash note); -1 = not an external emulator
    std::string emu_exe, emu_dir;       // its exe path and folder (crash note)
    bool cloud_started = false;         // cloud_game_started() was called for this session (set by spawn); exit pushes the game
};

/* Background save job (sync / export / import). */
struct SaveJob {
    enum Kind { None, Sync, Export, Import, Status } kind = None;   // Status: cloud_status probe only
    std::thread th;
    std::atomic<bool> running{false}, done{false};
    hub::saves::SyncReport report;
    bool export_ok = false;
    std::string export_err, path;
    bool include_states = false, manual = false;
    bool cloud = false;                              // also sync through the RetroHub account
    bool cloud_skipped = false;                      // cloud unavailable or unregistered: no transfer attempted
    hub::saves::CloudConfig cloud_cfg;
    hub::saves::CloudStatus cloud_stat;              // filled by Status jobs and by Sync jobs with cloud on
};

/* Cloud saves pre-launch gate (docs/CLOUD_SAVES_V2.md 4.3). Play runs cloud_prelaunch on a worker thread (<= 4 s manifest, <= 15 s pull),
 * then continues the launch on the UI thread. A conflict or "open on another PC" answer waits for a choice: the UI lane's dialogs read
 * phase / game / res and call cloud_gate_choose_*; with on_ask unset the defaults apply (newest wins, play anyway). Never blocks play. */
struct CloudGate {
    enum Phase { Idle, Running, AskConflict, AskLease } phase = Idle;
    std::thread th;
    std::atomic<bool> done{false};
    hub::saves::GameId game;
    std::string title;
    hub::saves::SyncMode mode = hub::saves::SyncMode::ReadWrite;
    hub::saves::PrelaunchResult res;                    // last answer (conflicts / held_by for the dialogs)
    std::function<void()> proceed;                      // continues the launch (UI thread)
    std::string pass_key;                               // the gate for this game already ran: the re-entered play_entry skips it
    std::function<void()> on_ask;                       // UI lane: called once when a decision is needed (optional)
    std::atomic<bool> cancel{false};                    // user Cancel / app exit: the gate thread stops waiting for a busy game
    std::atomic<bool> waiting{false};                   // the gate thread is waiting for a background cloud job (Cancel is offered)
    std::atomic<int> abort_why{0};                      // 1 = cancelled, 2 = the wait timed out (set by the gate thread)
};

struct VaultRow { hubui::VaultMeta m; };

struct App {
    SDL_Window* win = nullptr;
    NativeWindow hwnd = nullptr;
    hubui::Settings st;
    std::string settings_path;
    bool dirty = false;

    bool update_prompt_dismissed = false;   // "Later" / "Skip" pressed this run
    bool update_check_requested = false;    // the player pressed "Check for updates"
    Page page = Page::Library;

    // library scan
    std::thread scan_th;
    std::atomic<bool> scanning{false}, scan_ready{false};
    std::atomic<int> scan_done{0}, scan_total{0};
    std::vector<hub::GameEntry> scan_result;
    std::vector<hub::GameEntry> lib;              // scanned games (+ native Smash entry first)
    hubdupes::Dupes dupes;                        // key -> every path found (only games with 2+ copies); lib keeps one
    std::map<std::string, int> lib_index;         // key -> index in lib
    std::map<std::string, hub::GameState> lib_state;   // cached game_state per key
    std::string sys_filter;                       // "" = all, else system short
    bool friends_chip = true;                     // Library top-bar "Friends' games" chip: session-only view filter (never saved); ghosts show when this AND Settings show_friend_games
    bool online_only = false;                     // All Games: only games that are fun online
    std::vector<hubui::ConsoleSection> secs;     // All Games sections (cached by rebuild_vis)
    std::map<std::string, int> chip_counts;      // per-console counts under the current search + Online toggle
    int chip_total = 0;
    std::map<std::string, int> genre_counts;     // All Games Genre chip: genre -> games (after search / Online / Favorites; "Other" = no genre)
    bool lib_pg = false;                         // the All Games body has the pad focus and pages itself (LT/RT): main.cpp does not send PageUp/PageDown
    uint32_t vis_gen = 0;                        // bumped by every rebuild_vis (All Games layouts cache on it)
    bool grid_scroll_top = false;                // reset the All Games scroll on the next frame
    bool picks_open = false;                      // Home: "Top picks you don't have yet" expanded
    char search_buf[64] = {0};
    std::string vis_filter, vis_query;            // last inputs used to build `vis`
    std::vector<int> vis;                         // filtered + sorted indices into lib
    std::vector<hubui::fg::Ghost> ghosts;         // friends' games you do not own (rebuild_vis); item index >= lib.size() means ghosts[index - lib.size()]
    std::vector<hubui::ShelfGame> sg;             // parallel to `lib`, input of the shelf composition
    std::vector<hubui::Shelf> shelves;            // Home screen shelves (indices into lib)
    std::vector<int> pick_idx;                    // "Top Picks you don't have": indices into hub::catalog()
    bool vis_dirty = true;
    bool scanned_once = false;

    // save info for the selected game
    std::string info_key;
    int info_battery_files = 0, info_state_files = 0;
    uint64_t info_battery_bytes = 0;
    bool info_auto_state = false;
    double info_at = -100;
    std::vector<hubui::StateSlot> info_states;   // slots of the selected game (the game page), refreshed with the save info
    std::string info_states_key;
    int state_sel = -3;                          // slot highlighted in the strip (-1 = Auto)
    int state_confirm = -2;                      // slot awaiting a second Delete press
    std::string resume_key, resume_state;        // set by resume_entry(): the next launch of resume_key passes --load-state resume_state
    std::string fresh_key;                       // set by the Home hero's "Start fresh": the next spawn of this game drops --resume (starts from the battery save)
    hubui::SortMode sort_mode = hubui::SortMode::Title;
    bool sort_rev = false, sort_favs = false;   // reverse order / favorites first (saved: library_sort_rev, library_favs_first)

    // saves
    SaveJob job;
    CloudGate cloud_gate;
    std::function<void()> after_job;              // run once the current job finishes (e.g. a queued launch)
    hubui::SyncGate sync_gate;                    // a sync was requested while a job or a game was running
    bool gc_write_save = false;                   // GameCube room option (host only, local): keep this session's memory-card changes
    bool room_turbo = false;                      // room option (host-controlled): turbo buttons allowed online for everyone (default off)
    bool share_host_save = true;                  // room option (host-controlled): all PCs use the host's N64 save
    int my_locals = 1;                            // local controllers I play with online (1-2)
    std::map<int, int> locals;                    // other members' local counts by lobby slot
    std::map<int, hubui::MemberPick> picks;       // other members' fighter picks by lobby slot (Smash match picker)
    hubui::MemberPick my_pick;                    // my fighter/costume (+ 2nd local player's)
    hubui::MatchRules rules;                      // stage + stocks: the host's choice, mirrored on guests
    int pick_edit = 0;                            // which local player the picker edits (0/1)
    std::string run_fighter;                      // my fighter in the running match ("" = none), for friends presence
    std::string sync_result;                      // last result summary (Saves page)
    bool sync_result_ok = true;
    hub::saves::CloudStatus cloud_stat;           // last cloud status (Saves page line)
    bool cloud_stat_known = false;                // a probe has answered since the toggle went on
    bool cloud_probed = false;                    // a probe was started for the current toggle state
    bool sync_error_toasted = false;              // a real sync error toast was shown this session
    std::string export_result, import_result;
    bool export_ok = true, import_ok = true;
    std::vector<VaultRow> vault_rows;
    bool vault_dirty = true;

    std::vector<Toast> toasts;

    // running game
    RunInfo run;

    // lobby
    hubnet::LobbyClient lobby;
    bool in_room = false;
    std::string code;
    bool room_role_host = false;                 // role we (re)connect with: lets "Rejoin" keep the room code
    bool entering_room = false;                  // enter_room() connect still in flight
    std::string prev_code; bool prev_host = false;   // room we left to enter another one: restored if the new one fails
    std::string join_buf;
    std::map<int, hubui::PeerInfo> peers;
    std::map<int, bool> ready;
    std::map<int, bool> ingame;     // room members whose game (Smash lobby etc.) is running right now
    bool prev_proc = false;         // A.proc seen last tick (edge detect for the in-game notice)
    std::vector<int> last_slots;
    bool hello_dirty = false, was_connected = false;
    hubui::PingBook pings;                 // room RTT per slot (rping/rpong over the room socket)
    std::map<int, long long> ping_at;      // wall ms of the last sample per slot (stale after 25 s)
    std::map<int, bool> ping_relay;        // member announced relay-only networking
    bool room_update_pending = false;   // guest pressed "Update now": waiting for the release check
    bool room_update_none = false;      // that check finished with no newer release
    bool my_ready = false;
    std::string selected_game;   // room's chosen game (room id: catalog id or library key)
    std::string pending_room_game;   // preselect when hosting from the library
    int launch_counter = 0;
    std::vector<ChatLine> chat;
    int chat_seq = 0;                                       // my own chat line counter (reaction target)
    std::map<int, RoomProf> room_prof;                      // slot -> that member's tiny profile
    char chat_buf[256] = {0};
    bool chat_scroll = false;

    // child process
    ProcHandle proc = nullptr;
    ProcHandle job_h = nullptr;     // job object holding an external emulator and anything it starts (3DS / Wii U)
    std::string proc_title;

    // ui
    std::string sel_game;        // library selection (game key)
    bool show_ghost = false;     // open the friend-game view (draw_ghost_modal)
    std::string sel_ghost;       // library selection when it is a friend's game you do not own (Ghost::id); sel_game is empty then
    bool focus_search = false;
    LibView view = LibView::Home;
    std::string env_select;      // HUB_SELECT_GAME
    std::string pending_play;    // --play <key> (own command line or forwarded by a second launch): started once the library has loaded
    std::string hero_key;        // game the hero header currently shows (for the fade-in)
    float hero_t = 1.f;
    bool show_details = false;   // request to open the selected game's page (draw_details_modal: the desk pane or the full-window page)
    std::map<std::string, ShelfState> shelf_state;
    std::map<std::string, double> art_seen;   // first time art was requested per game (for the loading shimmer)
    bool page_scrollable = false;             // the Home shelves overflow vertically (plain wheel then scrolls the page)
    bool focused = true;                      // hub window has input focus
    bool popup_last_frame = false;            // a popup/modal was open at the end of the previous frame
    bool page_focus_req = false;              // page just changed: focus its first item
    bool pad_first = false;                   // first pad input after keyboard/mouse (main loop seeds a focus)
    bool pad_mode = false;                    // last input came from a gamepad (footer shows controller glyphs)
    float side_w = 0;                         // animated sidebar width
    bool nav_seed = true;                     // put the (invisible) keyboard/gamepad focus on the hero Play / selected tile
    std::vector<ImGuiID> side_ids, side_ids_prev;   // sidebar item ids (this / last frame): tells which zone has the D-pad focus
    int zone_req = 0;                         // 1 = move focus to the sidebar, 2 = back to the content (set when a D-pad move found nothing)
    bool seed_side = false;
    Page last_page = Page::Library;
    LibView last_view = LibView::Home;

    // controllers
    std::vector<SDL_GameController*> pads;
    int pad_sel = 0;
};

struct SyncSuggestion { std::string label, path; };

/* Explicit, confirmed unpacking of a zipped 3DS image (Azahar cannot open .zip files). */
struct UnzipJob {
    enum State { Idle, Asking, Working, Failed } state = Idle;
    std::thread th;
    std::atomic<bool> done{false}, ok{false}, cancel{false};
    bool quiet = false;   // unpacked for a room (GameCube netplay): do not start the game afterwards
    std::atomic<uint64_t> got{0}, total{0};
    std::string key, error;
    std::mutex mu;
};

/* ---------- GameCube online: Dolphin's own NetPlay, started and joined by RetroHub (netplay_dolphin.h) ----------
 * Dolphin's ENet/UDP goes through the room like 3DS: the host's Dolphin hosts on 127.0.0.1:<port>, every guest's Dolphin
 * connects (direct mode) to a loopback forwarder, and hubnp3ds::Runner carries the datagrams through hubnet::Session
 * (hole punch, relay fallback). No traversal server, no port forwarding. */
struct GcOnline {
    gcnp::Run run;
    hubnp3ds::Runner fw;
    bool active = false, host = false, ready_sent = false, guest_wait = false, host_ready = false, checked = true, go_sent = false;
    gcnp::Spec spec;                 // host: what we announce; guest: what the host announced
    hub::GameEntry entry;
    int launch_no = 0, port = 0;
    std::string launch_body;         // guest: the host's launch message (its cheats list is applied to this PC's Dolphin too)
    std::string left_name;           // guest: the host left mid-game, Dolphin is being closed
    size_t status_seen = 0;          // bytes of the driver's status file already scanned for error:/desync: lines
    bool desync_told = false;
    unsigned long long host_gone_at = 0;     // guest: tick count when the room host vanished (0 = host present)
    bool host_gone_told = false, fw_dead = false;
    unsigned long long close_deadline = 0;   // guest: Dolphin was asked to close (forwarder lost); terminate only if it ignores that for 20 s
    std::string fp_path, fp_sha;     // disc fingerprint (computed once per path on a worker thread)
    uint64_t fp_size = 0;
    std::atomic<bool> fp_done{false};
    std::thread fp_th;
};

struct ArtRef {
    SDL_Texture* tex = nullptr;
    int w = 0, h = 0;
    bool loading = false;   // show a gentle shimmer for a few seconds while the fetch is in flight
};

struct TileSpec {
    std::string id, title, subtitle, badge;   // badge: system pill (empty inside a console section)
    std::string cloud;                        // cloud status pill ("" = none)
    ImU32 cloud_col = 0;
    std::string tag, tag_tip;                 // subtle state tag ("ZIP", "NATIVE", ...) + hover explanation
    bool tag_warn = false;                    // tint the tag as a warning (needs keys / encrypted)
    bool tag_accent = false;                  // solid accent badge with white text (readable on any cover)
    ImU32 c0 = 0, c1 = 0;
    ArtRef art;
    bool favorite = false, online = false, selected = false, owned = true, show_star = true;
    const char* cta = nullptr;   // hover caption for catalog tiles ("Add ROM")
    const hubui::fg::Ghost* ghost = nullptr;   // a friend's game you do not own: greyed cover, friend avatars, art fetched only while visible
};

struct TileResult {
    bool visible = false, hovered = false, focused = false, clicked = false, activated = false, star = false, details = false;
};

struct Hint { const char* pad; const char* key; const char* label; };


/* Headless screenshot driver state (HUB_SCREENSHOT / HUB_SHOT_* knobs; shot.cpp). */
struct ShotDriver {
    const char* path = nullptr;
    bool update = false;                  // HUB_SHOT_UPDATE: also draw the update prompt
    double secs = 4.0;                    // HUB_SHOT_SECS
    std::vector<ImGuiKey> keys;           // HUB_SHOT_KEYS
    unsigned long long t0 = 0;
    double el = 0;                        // seconds since start (set by pre_frame)
    float wx = 0, wy = 0, wn = 0;         // HUB_SHOT_WHEEL=x,y,notches (notches > 0 scrolls right/down)
    bool wheel = false;
    int wheel_stage = 0;                  // 0 pending, 1 pointer placed, 2 wheel sent
    double wheel_t = 0;
    struct Click { float x, y; int btn; };
    std::vector<Click> clicks;            // HUB_SHOT_CLICK=x,y;rx,y;... (r prefix = right click), window pixels, injected as real mouse events
    size_t click_i = 0; int click_stage = 0; double click_t = 0;
    bool hover = false;                   // HUB_SHOT_HOVER=x,y: park the virtual mouse there (window pixels) and wait for the tooltip delay
    float hx = 0, hy = 0;
    double hover_t = 0;                   // when the pointer was first placed (0 = not yet)
    size_t key_i = 0;
    bool key_down = false;
    /* HUB_SHOT_PAD=down,down,right,a,shot:name,... gamepad injection (d-pad up/down/left/right, a b x y, lb rb lt rt, start, back, wait,
     * shot:<name> saves <HUB_SCREENSHOT stem>-<name>.bmp). A bare "1"/"0" only forces the controller glyphs in the footer. */
    std::vector<std::string> pad_seq;
    size_t pad_i = 0;
    ImGuiKey pad_key = ImGuiKey_None;     // key currently held down
    double pad_hold_until = 0;            // hold:<secs>:<button>: released once el reaches this
    double pad_t = 0;
    std::string pad_last;                 // token just sent, traced once the nav result has settled
    std::string pending_shot;             // shot:<name> waiting for the end of the frame
    void pad_trace(const std::string& tok);
    double last_key = 0;
    std::string details_key;              // HUB_SHOT_DETAILS: the game page that must open (missing key -> fail)
    unsigned frames = 0;                  // frames driven so far
    bool fail = false;                    // a requested aid could not be honoured: exit non-zero, no screenshot
    bool room_hook_done = false;
    void init(const char* shot_path);
    void pre_frame(ImGuiIO& io);
    bool ready() const;
};
extern ShotDriver SH;
void shot_init_ui();
extern std::string g_details_shown;   // game key whose details page was drawn this frame (empty = none); the shot report reads it
void shot_trace(const char* what, const std::string& arg = std::string());   // HUB_SHOT_TRACE action line
void shot_trace_once(const char* what, const std::string& arg);               // same, but an identical line is written once (per-frame UI state)
void guest_apply_launch(const std::string& body);                               // lobby.cpp: a guest handles the host's "launch" message (HUB_SHOT_GUEST_MSG drives it headless)

/* ============================ globals ============================ */

/* app.cpp */
extern App A;
/* theme_ui.cpp: runtime palette + picker (Settings > General). Choice lives in the synced prefs `theme` field. */
void theme_init();                     // after ImGui setup: load the saved choice (HUB_THEME=<id>[+cover] overrides it in screenshots)
void theme_tick();                     // once per frame: applies preview / accent animation
void theme_hero_art(SDL_Texture* tex); // the Home hero's cover, feeds "Accent from cover"
void theme_settings_row();             // the picker with live preview
extern std::atomic<bool> g_io_shutdown;   // set in main() teardown: detached disk workers (vault scan, save info, Wii U details, added dates) bail out
extern bool g_headless;   // HUB_SCREENSHOT run: never launch games or touch the lobby

/* launch.cpp */
extern hubemu::Installer EMU;   // download-on-demand job + its dialog state (also the in-place update of an outdated Lichii: EMU.updating)
extern bool EMU_UPDATE_SKIP[8];   // per hubemu::Kind, this session: the player said "not now" or the update failed, so Play just uses the installed build
extern UnzipJob UNZ;
extern hubnp3ds::Runner NP3;                 // 3DS local-wireless forwarder (np_3ds)
extern std::string NP3_mp;                    // "-m ..." for Azahar once NP3 is ready
extern hub::GameEntry NP3_game;
extern bool NP3_pending;

/* launch_online.cpp */
extern GcOnline GCO;

/* lobby.cpp */
extern bool g_fake_room;
extern bool g_fake_other_host;   // HUB_SHOT_HOSTCHANGE=other: Mia (slot 0) is the host, we are slot 1

/* tiles.cpp */
extern bool g_suppress_click;   // set by shelf_strip while a drag-pan is in progress / just ended


/* ============================ functions (grouped by the file that defines them) ============================ */


/* ---- util.cpp ---- */
std::wstring W(const std::string& s);
std::string U(const std::wstring& w);
bool file_exists(const std::string& p);
std::string dir_of(const std::string& p);
std::string file_name(const std::string& p);
bool picker_focus_ok();   // a file / folder dialog may open only while the hub window has input focus (headless: always); never over a game
std::string pick_path(NativeWindow owner, bool folder, const wchar_t* filter_name, const wchar_t* filter_spec);
std::string pick_save_path(NativeWindow owner, const wchar_t* default_name, const wchar_t* filter_name,
                                  const wchar_t* filter_spec, const wchar_t* default_ext);
bool dir_exists(const std::string& p);
std::string read_text_file(const std::string& p);
void make_dirs(const std::string& p);
std::string with_slash(std::string p);
std::string find_upward(const std::string& rel);
std::string env_var(const wchar_t* name);
void count_files(const std::string& dir, int* files, uint64_t* bytes);
void remove_tree(const std::string& dir);
std::string fmt_time(uint64_t unix_s);
uint64_t unix_now();
std::string fmt_ago(uint64_t unix_s);
void game_colors(const std::string& id, ImU32* a, ImU32* b);
const char* short_name(const std::string& id);
void system_colors(hub::System s, ImU32* a, ImU32* b);
const char* sys_badge(hub::System s);
void console_colors(const std::string& console, ImU32* a, ImU32* b);   // like system_colors for a library.h console id ("switch2" has its own colours)
const char* console_badge(const std::string& console);                 // like sys_badge for a console id ("Switch 2")
const char* sys_badge(const hub::GameEntry& e);   // like sys_badge(System) but a Switch 2 game reads "Switch 2"
void entry_colors(const hub::GameEntry& e, ImU32* a, ImU32* b);


/* ---- app.cpp ---- */
void push_toast(const std::string& s, ImU32 col, double secs = 6.0, bool top = false);
void push_toast_action(const std::string& s, ImU32 col, const std::string& label, std::function<void()> action, double secs = 12.0, bool confirm = false);   // a toast with a clickable action; confirm = it leaves a room or cannot be undone
void set_notice(const std::string& s, double secs = 8.0);
void mark_dirty();
std::string server_url();
std::string smash_exe_path();
std::string n64run_path();


/* ---- lib_state.cpp ---- */
bool is_native(const hub::GameEntry& e);
std::string sys_short(const hub::GameEntry& e);
std::string no_slash(std::string p);
void start_scan(bool user_requested = false);   // user_requested: the player asked for it (Rescan, folder added / removed): its result is announced; automatic scans stay silent
const hub::GameState& gstate(const std::string& key);
void refresh_state(const std::string& key);
const hub::GameEntry* find_entry(const std::string& key);
void apply_scan();
const GameInfo* catalog_for(const hub::GameEntry& e);
int lib_year_of(int idx);   // release year of a library item (index into lib / ghosts as in Disp); 0 unknown. Memoized, cheap for thousands of games
unsigned long long lib_added_unix(const std::string& path);   // when the game file was added (cached; 0 until known)
void sort_changed();         // after A.st.library_sort / _rev / _favs_first change: save, rebuild the list, scroll to top
std::string genre_of_entry(const hub::GameEntry& e);   // first genre from the bundled game info ("Other" when unknown); cached per game key
void rebuild_vis();
bool added_stamps_changed();   // true once when background "recently added" stats landed (rebuild the list)
bool supports_online(const hub::GameEntry& e);
bool entry_online(const hub::GameEntry& e);   // is_native || supports_online, memoized (per-frame callers)
void lib_lookup_cache_clear();                // drop the catalog / online memos (every rescan)
bool online_untested(const hub::GameEntry& e);
std::string online_block_reason(const hub::GameEntry& e);   // why a game cannot be played in a room ("" = it can)
std::string player_limit_note(const hub::GameEntry& e);     // why the room cap is below 4 ("" = nothing to explain)
std::string player_limit_why(const hub::GameEntry& e);      // the same, but "" when it would only repeat the "(max N)" number
/* picker_ui.cpp: room game picker (host) and the selected-game hero card (everyone) */
void room_picker_set_query(const char* q);
void room_game_hero(const hub::GameEntry* rg, bool host);
void room_picker(bool host, float width, const std::vector<hubui::PeerInfo>& peers);
int max_players_for(const hub::GameEntry& e);
int local_players_for(const hub::GameEntry& e);
std::string room_id(const hub::GameEntry& e);
const hub::GameEntry* find_room_entry(const std::string& id);   // also a stand-in entry for remote-play catalog games the guest does not own
bool is_remote_stand_in(const hub::GameEntry& e);               // stand-in from find_room_entry (no local copy)
bool remote_play_entry(const hub::GameEntry& e);                // Wii U remote play: host runs it, guests stream
std::string upper(std::string s);
void my_games(std::map<std::string, std::string>* games, std::vector<std::string>* keys);


/* ---- save_jobs.cpp ---- */
void set_toast(const std::string& s, bool good = true, double secs = 6.0);
void start_job(SaveJob::Kind k, const std::string& path, bool manual);
const std::vector<SyncSuggestion>& sync_suggestions();
void start_sync(bool manual);
bool sync_enabled();                 // a sync folder is set or cloud saves are on
void start_cloud_probe();            // Status job: refresh the cloud status line
void run_pending_sync();
void auto_sync();
std::string report_summary(const hub::saves::SyncReport& r, const char* sent_word, const char* got_word);
void poll_job();
/* cloud saves v2 engine glue (save_jobs.cpp) */
void cloud_boot();                                      // start the engine (hub start); no-op in screenshot mode or with RETROHUB_NO_CLOUD=1
void cloud_shutdown();                                  // stop the engine (hub exit)
bool cloud_active();                                    // engine running
hub::saves::GameId cloud_id_for(const hub::GameEntry& e);
bool cloud_gate_begin(const hub::GameEntry& e, std::function<void()> proceed);   // true = the gate took over, caller must return
/* Tracked background cloud work (HTTP never runs on the frame thread). gkey = GameId::gkey() of the game it touches. */
bool cloud_bg_run(const std::string& gkey, std::function<void()> fn);   // false (not run) while shutting down
bool cloud_bg_busy(const std::string& gkey);            // gkey "" = any job
int  cloud_bg_generation();                             // bumps whenever a job finished (UI refreshes engine state)
void cloud_bg_poll();                                   // every frame (UI thread): reclaims finished threads
void cloud_bg_join_all();                               // before the engine stops
void cloud_gate_cancel();                               // stop waiting for a busy game (user Cancel / app exit)
void cloud_gate_tick();                                 // every frame (UI thread)
void cloud_gate_choose_conflict(hub::saves::ConflictChoice c);
void cloud_gate_choose_lease(hub::saves::LeaseChoice c);
void cloud_account_changed();                           // another account is now on this PC (link code / recovery code): the engine switches and pulls its saves
void cloud_host_pull(const hub::GameEntry& e);          // online host: freshest vault save before it is shared (bounded, never blocks long)
void cloud_run_started();                               // spawn(): lease heartbeat / read-only marking
hub::saves::CloudStatus cloud_status_now();             // legacy status struct filled from the engine (Saves page line)


/* ---- launch.cpp ---- */
bool spawn(const std::string& exe, const std::string& args, const std::string& cwd,
                  const std::vector<std::pair<std::string, std::string>>& env, const RunInfo& ri);
void poll_process();
void ppsspp_send_state(bool save);   // launch.cpp: PPSSPP quick save (F2) / load (F4) state key for the quick menu; no-op unless a PSP game runs
void pad_exit_watch();   // launch.cpp: Back+Start combo while an external game runs
void focus_hub();
void* running_game_hwnd();                 // launch.cpp: main window of the running game (HWND), nullptr if none
std::vector<unsigned long> running_game_pids();   // launch.cpp: every process of the running game (job object)
void focus_game();       // launch.cpp: bring the running game's window to the front (after the quick menu)
std::string find_core(const std::string& name);
std::string quote(const std::string& s);
std::string title_arg(const std::string& game_title);
std::string save_stem_arg(const hub::GameEntry& e);
std::vector<std::pair<std::string, std::string>> smash_env(const std::string& exe);
RunInfo run_info_for(const hub::GameEntry& e, bool online);
uint64_t unpacked_size(const hub::GameEntry& e);
std::string launch_path_for(const hub::GameEntry& e);
/* Cemu's player 1 for this game with this install (hubemu::cemu_player1 with the hub's settings): the ONE decision the launch writes into
 * controller0.xml and the game page describes. `wiiu_tid` = hubemu::wiiu_title_id_for(e, launch_path_for(e)). */
hubemu::CemuP1 cemu_player1_for(const hub::GameEntry& e, const hubemu::Install& inst, uint64_t wiiu_tid);
void launch_external(const hub::GameEntry& e, const RunInfo& ri, const std::string& battery, const std::string& mp_arg = "");
void start_unzip(const hub::GameEntry& e);
void play_entry(const hub::GameEntry& e);
/* boot_flow.cpp: start animation, then `launch` (default play_entry). quick = short version (hero / resume). */
void play_entry_anim(const hub::GameEntry& e, bool quick = false, std::function<void(const hub::GameEntry&)> launch = nullptr);
void boot_sync_options();   // Settings -> bootanim::options()
void boot_settings_ui();
/* real_boot_ui.cpp: "Real console startup" (the player's own IPL / BIOS / boot ROM; see common/real_boot.h) */
struct RealBootPlan { bool supported = false, enabled = false, have = false, use = false; hub::realboot::Stage stage; };
RealBootPlan real_boot_plan(const hub::GameEntry& e);
bool real_boot_will_use(const hub::GameEntry& e);
std::string real_boot_retro_args(const hub::GameEntry& e, const RealBootPlan& p, bool* drop_resume);   // " --system-dir .. --opt .."
void real_boot_dolphin_apply(const std::string& install_dir, const RealBootPlan& p);
void real_boot_pcsx2_apply(const std::string& install_dir, const RealBootPlan& p);
void real_boot_settings_ui();    // Settings page: "Game start animation" group
void boot_shot_tick();      // HUB_SHOT_BOOTANIM aid
void boot_draw_overlay();
void add_game_shortcut(const hub::GameEntry& e);   // "Add to desktop": .lnk to RetroHub.exe --play <key> (shell_shortcut_dir())
void flash_taskbar();                              // FlashWindowEx on the hub window; never takes focus; no-op while a game is active
/* window_guard.cpp: the one place that may raise/restore/show the hub window (popup_guard.h has the policy). */
bool game_active();          // ANY session (A.proc, GC NetPlay, remote play, Kanto, 3DS room...) or another full-screen / busy app owns the screen
/* lockout.cpp: the whole-app lock (docs/ADMIN.md). A pending / banned account, or a new install the server has not yet confirmed, sees only a lock screen. */
void lockout_init(bool had_account, const std::string& uid);   // once at startup, after fr_start(); had_account = an identity existed before this run
void icon_refresh_tick();                                      // icon_refresh.cpp: once per version, background, idle only
void lockout_tick();                                           // every loop iteration, after fr_tick()
void lockout_invite_link(const std::string& code);   // retrohub://invite/XXXX-XXXX: fill (and submit) the waiting screen's code field; ignored when not waiting
void lockout_invite_result(bool ok, const std::string& reason);   // the server's answer to the code
void lockout_shot(const std::string& mode);                    // HUB_SHOT_ACCESS: pending | unavailable | setup | setup-offline
hublock::Lock lockout_kind();
bool app_locked();                                             // true = show the lock screen and refuse every launch
bool launch_blocked(const char* what);                         // every launch entry point asks this first (true = refuse, silently)
void draw_lock_screen();
bool session_active();       // like game_active() but only sessions the hub knows about (no OS full-screen guess)
bool rplay_session_alive();  // launch_online.cpp: remote-play host streamrun running or attach pending
bool kt_session_active();    // kanto_ui.cpp: a Kanto Together session object is active
bool hub_has_focus();
bool prompt_allowed();       // update prompt / what's new / join prompts: no game AND the hub already focused
bool hub_surface();          // restore+raise the hub; refused (returns false, nothing shown) while a game is active
void hub_show_noactivate();  // show minimised without activation (startup / relaunch while a game is up)


/* ---- launch_online.cpp ---- */
bool gc_needs_unpack(const hub::GameEntry& e);
bool gc_fingerprint_ready(const std::string& path);
bool gc_process_alive();
void gc_kill(const char* why = "unspecified");
void online_log(const std::string& line);   // persistent userdata\logs\online.log (rotated, ~1 MB cap) for real online runs
void gc_host_guest_failed(const std::string& why);
void gc_prefetch(const hub::GameEntry& e);
bool gc_host_spec(const hub::GameEntry& e, int players, gcnp::Spec* out);
bool gc_begin(const hub::GameEntry& e, bool host, int slot, int port);
void gc_stop_all(const char* why = "unspecified");
void gc_tick();
void online_host_left(const std::string& gone);   // the room host left mid-game: end peer-hosted emulator sessions gracefully (launch_online.cpp)
void request_game_close();       // graceful close of the running game (launch.cpp): custom close hook or WM_CLOSE to its windows
void close_pid_windows(unsigned long pid);   // WM_CLOSE to a process's visible windows
void online_cancel_pending();   // drop a launch that is still being prepared (GC forwarder / 3DS link / unpack resume)
void room_session_ended();      // a game from this room ended: ready flags back to off so the next game starts clean
extern std::string g_shot_rejoin_why;
extern bool g_shot_rejoin;      // screenshot aid: draw the disconnected "Rejoin room" strip
void gc_guest_prepare(const hub::GameEntry& e, const gcnp::Spec& s, int launch_no);
void gc_guest_poll();
void host_launch_selected();   // the Launch button's body (page_online.cpp); the autotest hook calls it too
bool shot_net();               // shot.cpp: headless run that may talk to a LOCAL (loopback) server: HUB_SHOT_NET=1 (qa\\username_flows.ps1)
void userflow_tick();          // userflow.cpp: HUB_USERFLOW scripted username / account / friends flows (headless QA, no-op when unset)
bool userflow_active();
bool userflow_done();
std::string userflow_take_shot();   // intermediate screenshot name requested by the script ("" = none)
void autotest_tick();          // autotest.cpp: RETROHUB_AUTOTEST room driver (no-op when unset)
bool autotest_active();
void autotest_log(const std::string& line);
void launch_online_3ds(const hub::GameEntry& e, int launch_no, bool is_host, const hubui::Json* msg, const hubnp3ds::Plan* resumed = nullptr);
void poll_np3ds();
void poll_rplay();                    // Wii U remote play (host): attach streamrun to Cemu once its window exists; follow it
void launch_online_wiiu(const hub::GameEntry& e, int launch_no, bool is_host);
bool rplay_precheck();                     // host, before Launch: direct-UDP probe to every guest (true = already verified, go ahead)
void rplay_probe_guest(const std::string& room, int pcs);   // guest: join the host's reachability probe (lobby "rplay_probe")
std::string rplay_block_reason();          // "" or why Launch is blocked (a guest cannot be reached directly / probe running)
std::string rplay_status_line();           // host: "streaming to Mickey - 12 Mbps - 48 ms" ("" when not streaming)
void rplay_quit_current_guest();           // guest leaving the room: ask the streamrun viewer to quit cleanly (bye -> host drops the pad)
bool game_window_pid(unsigned long* pid);   // launch.cpp: owner PID of the running game's main window (false until it exists)
std::string streamrun_path();
void launch_online(const hub::GameEntry& e, int launch_no, int delay, bool is_host, const std::string& core_in, bool share_save,
                          const hubui::PortPlan* host_plan = nullptr, const hubui::Json* launch_msg = nullptr,
                          const hubui::MatchSpec* host_match = nullptr, const std::string* launch_body = nullptr);

/* ---- kanto_ui.cpp: Kanto Together (friend's FireRed co-op hack) ---- */
bool is_kanto(const hub::GameEntry& e);
void kt_scan_append(std::vector<hub::GameEntry>* out, const std::vector<std::string>& folders);   // scan thread
void kt_play(const hub::GameEntry& e);                  // library Play: install + build, then point to a room (it is online only)
void kt_tick();                                         // every frame: prep, host/guest session, code relay
std::string kt_launch_block(const hub::GameEntry& e);   // "" = the host may press Launch, else the reason
void kt_launch(const hub::GameEntry& e, int launch_no, bool is_host);   // launch_online hook
void kt_on_code(const std::string& code, int launch_no, const std::string& pkg_id);                // lobby np_kt message (guest); "" = the host's session ended
void kt_on_ver(int slot, const std::string& id, const std::string& built);   // lobby np_kt_ver: that player's installed package build
void kt_on_peer_fail(int slot, const std::string& reason);              // lobby np_kt_fail (host)
void kt_on_request(int slot);                                           // lobby np_kt_req (host): a guest wants the code again
void kt_room_panel(float width, bool early);   // early=true: drawn above the member cards while a session is live; false: below the game picker otherwise                        // status + trade panel in the room page
void kt_draw_modals();                                  // install progress, "How to play" sheet, first-session note
void kt_open_howto();
void kt_leave_room();
void kt_shot_init();                                    // HUB_SHOT_KT screenshot aid

/* ---- Plan 4 Wave 1 hooks. Stubs from the seams commit; each lane replaces its file. ---- */
/* party_ui.cpp: Party mode (party_logic.h). lobby.cpp routes every "pt_*" kind here. The finished-match watcher (results.h) lives in
 * party_tick: it feeds rivals_ingest_text, the party state and bracket_on_result. */
void party_on_msg(int from_slot, const hubui::Json& j);
void party_tick();                                      // every frame, at the top of lobby_tick (also outside a room: couch party)
void party_on_session_end();                            // room_session_ended(): a game ended (rooms and couch)
void party_room_panel(float width);                     // room page section (the party lane places the call in page_online.cpp)
void party_draw();                                      // draw_overlays()
void party_shot_init();                                 // HUB_SHOT_PARTY aid
/* bracket_ui.cpp: Brackets + friends ladder (Plan 4 P7-P8). lobby.cpp routes every "bk_*" kind here. */
void bracket_open();                                    // the tournament page (room page / couch party entry points)
void bracket_on_msg(int from_slot, const hubui::Json& j);
void bracket_on_result(const hubui::results::RoundResult& r);   // from the match watcher (party_tick)
void bracket_tick();                                    // every frame, at the top of lobby_tick
void bracket_draw();                                    // draw_overlays()
void bracket_shot_init();                               // HUB_SHOT_BRACKET aid
/* hack_ui.cpp: ROM hacks and translations (hack_logic.h, common/patcher.h). */
inline bool is_hack(const hub::GameEntry& e) { return !e.hack_patch.empty(); }
void hack_scan_append(std::vector<hub::GameEntry>* out, const std::vector<std::string>& folders);   // scan thread, after the folder scan
bool hack_ensure_rom(const hub::GameEntry& e, std::string* patched_path);   // true = ready (*patched_path); false = preparing (shown, Play resumes) or failed (notice)
void hack_draw();                                       // draw_overlays(): add-a-hack dialogs, prepare progress
void hack_shot_init();                                  // HUB_SHOT_HACKS aid
/* qm_party.cpp: emote wheel messages from the room, shown on the running game's OSD (Plan 4 P5). lobby.cpp routes kind "emote". */
void qm_emote_incoming(int from_slot, const std::string& code);

/* settings_games_ui.cpp: per-game settings (vault: _settings\game_settings.json) */
extern hub::gs::Store GSTORE;
void gs_load();   // after the vault dir is known
void gs_cloud_sync_tick();   // every frame: reloads the per-game settings and cheat choices when the cloud engine merged another PC's into the vault
void cheats_reload_from_vault();
hubemu::Kind nx_planned_emulator(const hub::GameEntry& e, bool online_or_room);   // the Switch program Play really starts (Lichii or Fritchii): launch, the Fritchii option rows and "Plays with" all call this
hub::gs::Values gs_values_for(const hub::GameEntry& e);   // resolved incl. the global fullscreen default
bool gs_set_game_value(const hub::GameEntry& e, const std::string& key, const std::string& value);   // the per-game override, saved (same path as the Settings rows)
bool gs_set_system_value(hub::System sys, const std::string& key, const std::string& value);   // the system default (e.g. Switch "switch.runner"), saved
bool gs_has_game_section(const hub::GameEntry& e);
void gs_draw_game_section(const hub::GameEntry& e);       // game page, Settings tab
bool gamepage_pane_short();                               // game_page_view.cpp: the desk pane being drawn is short (a 1024x600 window, 150 % on 1280x720)
void gs_draw_defaults_area();                              // Settings page


/* ---- cheats_ui.cpp: per-game cheats (vault: _settings\cheats.json), runner file, room strip ---- */
bool cheats_supported(const hub::GameEntry& e);                 // N64 / GB / GBC / GBA ROMs (not the native port)
int cheats_enabled_count(const hub::GameEntry& e);
void cheats_open(const hub::GameEntry& e);                      // the Cheats panel
void cheats_open_live();                                        // in-game overlay: panel for the running game
void cheats_pad_watch();                                        // View + Y while a game runs
void dolphin_send_speed_keys(const std::vector<int>& vks, std::function<void(int)> done_cb);   // done_cb(presses completed; -1 = nothing sent), on the worker thread
void qm_log(const std::string& line);                          // userdata\logs\quickmenu.log (focus + menu open/close + speed evidence)
std::string qm_describe_window(void* hwnd);
bool hub_is_foreground();
void qm_dolphin_reset();                                       // emergency: View+LB held 1 s -> Dolphin back to 1x       // Dolphin: press the speed hotkeys (Ctrl+Shift+<scancode> each) once Dolphin is foreground; background thread
void wiiu_toggle_gamepad_screen();                              // Wii U: send Cemu's "toggle pad screen" hotkey (Ctrl+Tab); pad combo View + RB and the quick menu
void wiiu_pad_watch();
int cheats_apply_dolphin(const hub::GameEntry& e, const std::string& dolphin_user_dir, bool online, bool is_host, const std::string* launch_body);   // GameCube: enabled cheats -> User\\GameSettings\\<GAMEID>.ini before Dolphin starts
std::string cheats_launch_args(const hub::GameEntry& e, bool online, bool is_host, const std::string* launch_body);   // " --cheats <file>" or ""
std::string cheats_launch_fragment(const hub::GameEntry& e);    // ,"cheats":{...} for the host's launch message
std::string cheats_launch_block(const hub::GameEntry& e, const std::vector<hubui::PeerInfo>& peers);   // "" or why the host can't launch
void cheats_on_room_msg(const std::string& game, const std::vector<std::string>& names);
void cheats_room_strip(const hub::GameEntry* rg, bool host);
void draw_cheats_modal();

/* ---- quickmenu.cpp: in-game quick menu (View+Y), runner control channel, screenshots gallery ---- */
struct SDL_Renderer;
void qm_init(SDL_Renderer* ren);
void qm_textures_begin_frame();          // once per loop iteration before any drawing: frees last frame's evicted thumbnails
void state_textures_begin_frame();       // same, state-slot thumbnails (states_ui.cpp)
void challenge_textures_begin_frame();   // same, challenge pictures (challenge_ui.cpp)
void qm_prepare(RunInfo& ri, const hub::GameEntry& e);                                  // run_info_for(): run dir + control file for the built-in runners
std::string qm_args(const RunInfo& ri, const hub::GameEntry& e, bool n64_state_dir);    // " --control ... --game-key ... --shot-dir ..." or ""
bool qm_is_open();                                                                      // quick menu requested or showing (exempt from the pad focus gate)
void qm_chat_incoming(bool dm, const std::string& uid, const std::string& who, const std::string& text);   // room / friend message -> running game's OSD (setting game_chat)
void qm_open_live();
bool qm_game_live();                                                                    // a game runs (or the e2e stand-in)
void qm_pre_newframe();                                                                 // main.cpp, before ImGui::NewFrame: ImGui nav off while the menu owns the input
void hub_menu_topmost(bool on);                                                         // launch.cpp: keep the hub over the game while the quick menu is open
bool qm_e2e_active();                                                                   // qm_e2e.cpp: HUB_QM_E2E headless end-to-end run
void qm_e2e_boot();                                                                     // before SDL_Init
void qm_e2e_start();                                                                    // after the pads are opened
bool qm_e2e_frame();                                                                    // every frame; false = finished (exit code set)
int qm_e2e_exit_code();
void qm_e2e_enable();
unsigned long long qm_now_ms();                      // quickmenu.cpp: wall clock, or the e2e virtual clock
void qm_e2e_advance_clock(unsigned ms);                // e2e only: switches to the virtual clock and advances it
struct QmE2EState { bool open = false; int page = 0; std::string sel; int speed_idx = 0, vol = 0; bool mute = false; std::string close_why; std::vector<std::string> cmds; bool imgui_nav = false; };
QmE2EState qm_e2e_state();                                                                   // View+Y while a game runs
void draw_quick_menu();
int shots_count(const hub::GameEntry& e);
void shots_gallery(const hub::GameEntry& e);                                            // game page, Screenshots tab
/* ---- shot_viewer.cpp: full-size screenshot viewer modal (opened from shots_gallery) ---- */
typedef std::function<SDL_Texture*(const std::string& path, int* w, int* h)> ShotTexFn;
void shot_viewer_open(const hub::GameEntry& e, const std::vector<std::string>& paths, int idx, ShotTexFn tex);
bool shot_viewer_draw();                                  // call every frame where the strip is drawn; true = a picture was deleted
bool shot_copy_to_clipboard(const std::string& path);     // CF_DIB
bool shot_set_cover(const std::string& game_key, const std::string& path);   // prefs covers[key]
bool shot_send_to_friend(const std::string& path);        // opens the friend picker, then uploads the picture and DMs it (false: the file cannot be sent at all)
void qm_seed_gallery(const hub::GameEntry& e);                                          // HUB_SHOT_GALLERY aid

/* ---- lobby.cpp ---- */
bool room_connected();
std::vector<hubnet::Member> room_members();
int room_my_slot();
bool room_ping_of(int slot, int* rtt_ms, bool* relay);   // false for ourselves / no fresh sample
void room_ping_tick();
int locals_of(int slot);
std::vector<hubui::MemberPads> member_pads();
std::string member_name(int slot);
bool match_active();
bool match_remix_roster();
std::map<int, hubui::MemberPick> all_picks();
void send_my_pick();
void send_rules();
void leave_room();
void enter_room(bool host, const std::string& code);
void rejoin_room();   // reconnect to the room we were in (same code and role) after the connection was lost
/* Spectate (spectate_ui.cpp): watch a friend's room as a port-less spectator. Start from the friends list; the game process is n64run /
 * retrorun with --spectate. g_spectate_launch / g_spectate_code are set only while launch_online() builds the spectator's command line. */
/* Drop-in (dropin_ui.cpp): join a friend's running 3-4 port NES/SNES rollback game into a free controller port. g_dropin_launch /
 * g_dropin_code / g_dropin_slot / g_dropin_ports / g_dropin_players are set only while launch_online() builds the joiner's command line. */
extern bool g_dropin_launch;
extern std::string g_dropin_code;
extern int g_dropin_slot, g_dropin_players;
extern std::string g_dropin_ports;
extern bool g_room_dropin;   // HOST side: set by page_online right before launch_online() when the launch advertises drop-in (guests read launch_msg "dropin")
bool dropin_supported(const hub::GameEntry& e);   // NES / SNES (rollback) and N64 party games (n64_dropin_game), not native
void dropin_start(const std::string& code, const std::string& game_id, const std::string& title, const std::string& friend_name);
void dropin_tick();
bool dropin_pending();
extern bool g_spectate_launch;
extern std::string g_spectate_code;
bool spectate_supported(const hub::GameEntry& e);   // N64 (not native Smash), GB/GBC/GBA (no link cable), NES, SNES
void spectate_start(const std::string& code, const std::string& game_id, const std::string& title, const std::string& friend_name);
void spectate_tick();
bool spectate_pending();
void launch_fail(const std::string& why, double secs = 8.0);   // guest couldn't start the host's launch: notice + np_fail to the host
void launch_fail_w(const std::string& shown, const std::string& wire, double secs = 8.0);   // launch_fail with different wire text (older RetroHubs keep reading the old wording)
bool room_launch_busy();                // launch_online.cpp: a room launch is already starting on this PC (async launch states + 5 s after the host's press): disable Launch
std::string room_launch_busy_text();    // launch_online.cpp: "Starting <game>..." while room_launch_busy(), else ""
std::string emulator_online_block();   // "" or why this PC cannot take part in the room game yet (Dolphin / Azahar not installed); lobby_tick un-readies on it
std::string ready_block_reason_now();   // "" or why the guest's "I'm ready" must stay disabled (version mismatch)
bool is_host();
bool allow_version_mismatch();
std::vector<hubui::PeerInfo> peer_list();
void lobby_tick();


/* ---- ui_common.cpp ---- */
void page_header(const char* title, const char* sub);
void begin_panel(const char* id, ImVec2 size = ImVec2(0, 0), ImU32 bg = COL_PANEL);
void end_panel();
void text_wrapped_disabled(const std::string& s);
void add_rom_folder_path(const std::string& p);
void add_rom_folder(bool clicked);   // call every frame with the button result (pad: folder browser, else Windows dialog)
void locate_smash(bool clicked);   // call every frame with the button result


/* ---- tiles.cpp ---- */
void toggle_favorite(const std::string& key);
void section_title(const std::string& t);
void refresh_save_info(const hub::GameEntry& e);
bool refresh_save_info_bg(const hub::GameEntry& e);   // same, but the disk walk runs on a worker; false = one is still running (ask again)
bool save_info_switch(const hub::GameEntry& e);       // the page shows another game: its last numbers, or none yet (reads nothing); true = switched
bool save_info_known(const std::string& key);         // the shown save numbers come from a scan of this game (false: not checked yet this session)
void poll_save_info();                                // UI thread: apply a finished background scan
void resume_entry(const hub::GameEntry& e, int slot);   // slot -1 = auto; loads that state on launch (plain Play when it is missing)
bool has_resume(const hub::GameEntry& e);               // this game can resume from its auto state right now
void cycle_sort(int dir);                               // library sort chip / RT
void draw_state_strip(const hub::GameEntry& e);         // game page, Saves tab: slots 0-9 + auto
void state_textures_clear();
void states_shot_seed();                                // HUB_SHOT_STATES=1 (headless): fake states for screenshots
std::string size_text(uint64_t b);
void open_in_explorer(const std::string& dir);
ArtRef art_lookup(const std::string& seen_key, bool have_name, SDL_Texture* tex, int w, int h);
ArtRef art_for_entry(const hub::GameEntry& e);
ArtRef art_for_pick(const GameInfo& g);
std::string initials(const std::string& t);
void draw_no_art(ImDrawList* dl, const TileSpec& t, ImVec2 p0, ImVec2 p1, float rad, float dim);
TileResult draw_tile(const TileSpec& t, ImVec2 size);
TileSpec spec_for_entry(const hub::GameEntry& e, const char* shelf, bool recent_sub, bool show_sys = true);
void handle_entry_result(const hub::GameEntry& e, const TileSpec& spec, const TileResult& r);


/* ---- shelves.cpp ---- */
float shelf_arrow_size();
float shelf_arrows_w();
void shelf_header(const char* title, const std::string& right, float bleed, int count = -1, bool* link_clicked = nullptr, bool arrows = false);
bool route_wheel(float px, float py, float wx, float wy);
void home_note_page();     // call inside the library page child while drawing Home (wheel routing hit area)
void home_shelves_begin(float width);   // the Home shelves scroll area (eased, thumb over the right edge): takes the rest of the page
void home_shelves_end();
void shelf_strip(const std::string& id, int count, float tw, float th, const std::function<TileResult(int, ImVec2)>& draw_one);


/* ---- customize_ui.cpp: per-game rename + custom cover, custom shelves (synced prefs; logic in customize_logic.h) ---- */
void custom_reset_originals();                                   // after a library rebuild: forget scanned titles, reload prefs, re-apply renames to A.lib
std::string custom_original_title(const hub::GameEntry& e);     // the scanned name (art/genre lookups use it; search matches it too)
bool custom_is_renamed(const std::string& key);
bool custom_cover(const std::string& key, SDL_Texture** tex, int* w, int* h);   // the user's cover picture for this game, if set and readable
bool custom_set_cover(const std::string& key, const std::string& path);   // copies the picture into <vault>/<system>/<key>/cover.png (synced) and stores that path
void custom_open_customize(const std::string& key);            // the game page's More menu: Customize (rename / cover / reset)
void custom_open_picker(const std::string& key, bool from_details);   // "Add to shelf..."
void custom_open_manager();                                      // new / rename / reorder / delete shelves
void custom_draw(int loc);                                       // 0 = overlays (also polls prefs), 1 = from the game page (inside its sheet)
void custom_home_shelves(float avail, float tw, float th, float gap, float bleed);   // Home: user shelves after the built-in ones

/* ---- page_library.cpp ---- */
void go_add_rom(const GameInfo& g);
void home_shelves();
void set_nav_here();
void seed_nav_here();
float action_row(const hub::GameEntry& e, float bh, bool draw, ImVec2 at, bool compact, bool seed_nav = false);
void draw_hero(const hub::GameEntry& e, float h);
void skeleton_home();
void centered_text(ImDrawList* dl, ImFont* f, float cx, float y, ImU32 col, const char* s);
void empty_library_state();
void library_top_bar();
void selected_bar(const hub::GameEntry& e);
void all_games_view();
void draw_details_modal();   // every frame: the game page for A.show_details (the desk pane, or the full-window page) and a friend's game
/* friend_games_ui.cpp: friends' games shown greyed out (metadata only) */
void rebuild_ghosts();                                                    // A.ghosts from the friends' libraries and A.lib (empty when the chip is off)
TileSpec spec_for_ghost(const hubui::fg::Ghost& g, const char* shelf, bool show_sys);
ArtRef art_for_ghost(const hubui::fg::Ghost& g);
void handle_ghost_result(const hubui::fg::Ghost& g, const TileResult& r);
const hubui::fg::Ghost* find_ghost(const std::string& id);
void ghost_tile_progress(ImDrawList* dl, const hubui::fg::Ghost& g, ImVec2 p0, ImVec2 p1);
void ghost_tile_decor(ImDrawList* dl, const hubui::fg::Ghost& g, ImVec2 p0, ImVec2 p1, float hover, std::string* subtitle);
void selected_bar_ghost(const hubui::fg::Ghost& g);
void draw_ghost_modal();
void fg_fake_libs();                                                      // screenshots: fake friends' libraries
void ghost_tick();                                                        // publish my library (debounced) and refresh ghosts when a friend's list changed
void ensure_selection();
void sync_card();
void page_library();


/* ---- match_ui.cpp ---- */
bool match_tile(const char* id, const std::string& label, ImVec2 sz, bool sel, ImU32 tint);
void member_pick_row(int slot);
void match_panel(bool host, float width);
void member_card(const hubui::PeerInfo* p, int slot, ImVec2 size);
void member_roster(const std::map<int, const hubui::PeerInfo*>& by_slot, float width);   // the room's players as compact rows (no match picker)


/* ---- page_online.cpp ---- */
void page_online_home();
void page_online_room();
void page_online();


/* ---- page_controllers.cpp ---- */
void refresh_pads();
void stick(ImDrawList* dl, ImVec2 c, float r, float x, float y, const char* label);
void btn_dot(ImDrawList* dl, ImVec2 c, float r, bool on, const char* label);
void page_controllers();
void open_controls_for(const hub::GameEntry& e);
std::string CTL_game_for_trace();   // QA trace: the game key the Controllers page is scoped to
void open_port_assign();                         // Controllers page in "Assign players"
bool draw_players_strip(int players);            // library details: "Players: 1 2 3 4" strip; true = Reassign clicked
std::string controls_arg(const std::string& system_key, const std::string& game_key);
extern std::pair<std::string, std::string> g_launch_controls;   // controls_arg(): the profile file + system of the launch being built
extern std::string g_controls_test_dir;                      // QA hook (qm_e2e): when set, controls_live_push reads the controls store from this scratch dir instead of the real one
void controls_live_push();                          // after a Controllers-page save: rewrite the running built-in runner's profile + queue runctl ReloadControls (no-op without a running game)
std::string controls_live_note();                   // Controllers page: live / "applies next launch" note while a game runs ("" otherwise)
void qm_send_command(const runctl::Command& c);     // quickmenu.cpp: queue a runner command through the menu's pacer (one command at a time, ack-paced)
hubctl::Profile controls_profile(const std::string& system_key, const std::string& game_key);
hubemu::DolphinPads dolphin_pads_for(const hubctl::Profile& gc_profile);
hubemu::Ps2Pads ps2_pads_for(const hubctl::Profile& ps2_profile, int max_players = 4);   // page_controllers.cpp; max_players: the game's local player count (no multitap for a 2-player game)
hubemu::AzPad azahar_pad_for(const hubctl::Profile& profile_3ds);
hubemu::CemuPads cemu_pads_for(const hubctl::Profile& profile_wiiu);
hubemu::CemuPads cemu_pads_for_own(const hubctl::Profile& profile_wiiu);   // like cemu_pads_for, non-XInput pads become SDL players; used by the managed Cemu too


/* ---- page_saves.cpp ---- */
void refresh_vault();
void result_line(const std::string& s, bool ok);
void page_saves();


/* ---- page_settings.cpp ---- */
void settings_label(const char* title, const char* hint = nullptr);
void page_settings();
void settings_open(int tab);   // deep link: show Settings on that tab (hubui::SettingsTab)
/* achievements_ui.cpp: RetroAchievements (runner writes a local cache; the hub only reads it) */
std::string achievements_launch_args();                           // " --ra-cfg .. --ra-cache .." for offline retrorun launches ("" when off)
void achievements_ui_section(const hub::GameEntry& e);            // game page, About tab: progress + list
bool achievements_home_strip(float avail, float bleed);           // Home "Recent unlocks" (false = nothing to show)
void achievements_account_section();                              // Settings > Account sign-in, hardcore toggle
void draw_account_section();   // account_ui.cpp: Settings > Account (link a PC, export / import)
void account_qa_poll();            // QA hooks (userflow.cpp): the same calls the Account buttons make
void account_qa_make_code();
std::string account_qa_code();
std::string account_qa_err();
bool account_qa_busy();
void account_qa_redeem(const std::string& code);
bool account_redeem_for_wizard();   // setup wizard: code box + sign-in button; true on the frame this PC switched to the other account
void account_redeem_reset();


/* ---- cloud_ui.cpp: cloud saves v2 UI (codes only against cloud_engine.h) ---- */
void cloud_ui_tick();        // every frame: engine events -> toasts, cached status
void cloud_ui_overlays();    // every frame: conflict / lease dialogs, "Getting your save..." strip
int cloud_ui_conflict_count();  // games whose saves differ between this PC and the cloud (Saves nav badge)
void history_ui_open(const std::string& system, const std::string& key);   // Saves page: unified save history of one game
void history_ui_saves_page();
void history_ui_details_section(const hub::GameEntry& e);   // game page, Saves tab: one line + "History..." button
bool gameinfo_ui_section(const hub::GameEntry& e, const std::string& catalog_title, int part = 0);   // game page, About tab: part 0 all, 1 description only (returns whether drawn), 2 facts + ratings
void gameinfo_ui_shot_lib();   // HUB_SHOT_INFO screenshot aid
/* Facts for the back of a game case (Cases library view). Offline facts always; with `with_description` the cached / fetched description too
 * (queues the usual background lookup, never blocks, never touches the network when headless). */
/* desc: the online (Wikipedia) summary when cached; otherwise, once the lookup is known to have no match, a short factual line built
 * from the metadata ("A 2001 racing game for the Nintendo 64 by Rare, for 1-4 players."), desc_generated = true; "" while unknown.
 * publisher / age (e.g. "ESRB E") when known. */
struct CaseInfo { std::string desc, genre, maker, publisher, age; int year = 0, players = 0; bool desc_generated = false; };
void gameinfo_case_info(const hub::GameEntry& e, const std::string& catalog_title, bool with_description, CaseInfo* out);
/* Queue the online description lookup for a game (no-op when cached and fresh, offline, or disabled). urgent = the player is looking at
 * it (front of the queue); otherwise it waits behind other lookups. Rate-limited; never blocks. */
void gameinfo_prefetch(const hub::GameEntry& e, bool urgent);
/* Bumped every time an online lookup result lands; a view that shows descriptions re-reads them when this changes. */
uint64_t gameinfo_generation();
/* The lead image of the game's Wikipedia article (box art or key art; https, raster only: .jpg/.jpeg/.png/.webp, never an SVG logo;
 * Wikipedia serves these from upload.wikimedia.org, but the host is not checked), for the game page. UI THREAD ONLY (it shares the
 * details window's state, unlocked). Never blocks and never touches the disk itself: a game this session already looked up answers from
 * memory; otherwise the worker thread reads its cached record (once per game per session) and this returns "" until it has, then
 * gameinfo_generation() ticks. A game with no cached record, or a stale one, gets
 * the normal lookup queued (online only, as for the player looking at it). "" also for mods / ROM hacks and when the article has no
 * usable image. Fetching the picture itself is the caller's job. */
std::string gameinfo_image_url(const hub::GameEntry& e);
void stats_ui_card();                                       // Home: "Your stats"
void cloud_ui_saves_page();  // Saves page: account status, quota, per-game rows, history
void cloud_ui_shot_init();   // HUB_SHOT_CLOUD_* seeds (screenshots only, no network)
std::string cloud_ui_pill(const hub::GameEntry& e, ImU32* col);   // tile pill text ("" = none) + colour
void cloud_ui_game_line(const hub::GameEntry& e);                  // game page, Saves tab: status chip + line
void cloud_ui_wizard_body(float w);                                // setup wizard "backed up automatically" step
/* Launch plumbing (called by the Play path once Lane C wires cloud_prelaunch): */
void cloud_ui_checking(const std::string& title, bool on);         // "Getting your save from the cloud..."
void cloud_ui_prelaunch_notice(const hub::saves::PrelaunchResult& r);
void cloud_ui_ask_conflict(const hub::saves::GameId& g, const std::string& title, const std::vector<hub::saves::ConflictItem>& items,
                           std::function<void(hub::saves::ConflictChoice)> done);
void cloud_ui_ask_lease(const hub::saves::GameId& g, const std::string& title, const std::string& held_by, int64_t since,
                        std::function<void(hub::saves::LeaseChoice)> done);

/* ---- find_games_ui.cpp ---- */
void find_games_open();   // start the scan + checklist modal (first run, Settings > ROM folders)
void settings_cache_shutdown();   // page_settings.cpp: join the ROM-cache measure / clear / trim threads (app exit)
void find_games_shutdown();   // cancel + join a running scan (call at app exit)
void draw_find_games();   // call every frame
void wizard_open();   // first-run setup wizard (Welcome, Controller, Games, Name); Settings > Run setup again
int wizard_state();   // HUB_SHOT_TRACE: -1 closed, -2 away on the Controllers page, else the step index
void draw_wizard();   // call every frame; also decides the first-run auto-open

/* ---- add_games_ui.cpp: upload your own ROMs (copied into the games folder, sorted by console) ---- */
void add_games_open();                                        // open the "Add your own games" dialog
void add_games_drop(const std::string& path);                 // SDL_DROPFILE: a file or folder dropped on the window
void add_games_paths(const std::vector<std::string>& paths);  // files are copied, folders added in place
float add_games_header_width(float bh);
void add_games_header_button(float bh);                       // "+ Add games" next to the library search
TileResult add_games_tile(ImVec2 size);                       // leads the first Home shelf
void add_games_banner();                                      // top of All Games
void draw_add_games();                                        // call every frame
void add_games_shutdown();                                    // app exit: cancel + join the copy job


/* ---- emu_dialogs.cpp ---- */
void poll_emulators();
bool ps1_swap_disc(const std::string& key);        // ps1_ui.cpp: ask the running PlayStation game for its next disc
bool ps1_swap_available(const std::string& key);   // ps1_ui.cpp: the running game is a PlayStation game started with a disc-swap channel
void ps1_play(const hub::GameEntry& e, const RunInfo& ri, const std::string& battery, const std::string& states);   // ps1_ui.cpp
bool ps1_online_args(const hub::GameEntry& e, const std::string& net, const std::string& ports, const std::string& tmp_dir, bool share_save,
                     hub::gs::Values gsv, std::string* args, std::string* err);   // ps1_ui.cpp: retrorun args for a PlayStation room
std::string ps1_online_block();   // ps1_ui.cpp: "" or why this PC cannot play PS1 online (no BIOS/core)
std::string ps2_online_block(const hub::GameEntry& e);   // ps1_ui.cpp: "" or why this PC cannot play this PS2 game online (core download, BIOS, unpack)
bool ps2_online_args(const hub::GameEntry& e, const std::string& net, const std::string& tmp_dir, bool share_save, bool is_host_card,
                     std::string* args, std::string* err);   // ps1_ui.cpp: retrorun args for a PS2 room (LRPS2 lockstep)
void draw_ps1_dialogs();
/* libcopies_ui.cpp: missing ROM popup at Play, duplicate copies in the details About tab, prefs-backed scan choices */
bool rom_missing(const hub::GameEntry& e);
void missing_rom_ask(const std::string& key);
void missing_rom_ask_shot();
bool missing_rom_open();   // QA: is the "Can't find game" popup requested
void draw_missing_rom_dialog();
void hidden_games_row();         // Settings > General: "Hidden games (N)" -> Unhide list
void hidden_games_open_shot();
void dupes_details_section(const hub::GameEntry& e);
std::string library_folder_status_line(const std::string& folder);   // Settings > General: "" or a short note under a ROM folder
std::map<std::string, std::string> preferred_copies();
std::set<std::string> hidden_game_keys();
void apply_located_paths(std::vector<hub::GameEntry>* lib, const std::map<std::string, std::string>& preferred);
void ps1_bios_ask_shot();   // screenshot aid
void ps2_bios_ask(const std::string& key);   // ps1_ui.cpp: "PlayStation 2 BIOS" prompt (pad-friendly folder choice)
bool switch_ready_or_ask(const hub::GameEntry& e, const std::string& install_dir, hubemu::Kind kind = hubemu::Kind::Lichii);   // switch_ui.cpp: keys + firmware present (else the prompt opens for the game)
void switch_setup_ask_shot();      // switch_ui.cpp: the prompt without a game (screenshots)
void draw_switch_dialogs();        // switch_ui.cpp
void hookshot_av1_ask(const hub::GameEntry& e);   // hookshot_run_ui.cpp: "movies need Microsoft's AV1 Video Extension" prompt before Hookshot starts
void hookshot_missing_ask_shot(int flavor);        // same prompt as hookshot_missing_ask, without a game (screenshots)
void hookshot_av1_ask_shot();                      // same, without a game (screenshots)
void hookshot_lichii_once_clear();                 // the pending launch was cancelled (save_jobs.cpp, the cloud check): drop the one-shot
bool hookshot_lichii_once_consume(const std::string& key);   // one-shot: "Play with Lichii this time" was chosen for this game
void draw_hookshot_run_dialogs();
bool hookshot_running();                           // launch.cpp: the running game is a native build, Hookshot or Longshot (no emulator)
const char* hookshot_running_name();               // "Hookshot" | "Longshot" while hookshot_running()
void hookshot_missing_ask(const hub::GameEntry& e, int flavor, const std::string& why);   // hookshot_run_ui.cpp: Play chose a native build (hookshot::Flavor) that is not built on this PC
void switch_settings_ui();         // switch_ui.cpp: Settings > Playing block (Lichii, keys, firmware)
namespace hubemu { struct SdlBinds; }
bool lichii_pad_for(const hubctl::Profile& prof, std::string* guid, int* port, hubemu::SdlBinds* binds);   // page_controllers.cpp: player 1's pad + raw SDL binds
void lichii_hang_watch();          // launch.cpp: Lichii (builds 88-95) can hang on exit after its window closed (known fence-worker race)
void ps1_settings_ui();
void emu_modal_begin(const char* name, bool* open_flag);
void emu_modal_begin(const char* name, bool* open_flag);
void draw_emulator_dialogs();
bool nxprep_gate(const hub::GameEntry& e, const std::string& fritchii_dir);   // nx_prep_ui.cpp: Fritchii's one-time copy of keys / firmware / shaders from Lichii; true = launch waits for the job
void poll_nxprep();
void draw_nxprep_dialog();
bool fritchii_running();   // launch.cpp: the running Switch game is Fritchii (not Lichii / Hookshot)

std::vector<hubui::fg::Owned> owned_snapshot();   // friend_games_ui.cpp: what this library owns (sys, key, catalog id, title; clean-name and pack aliases too)
void page_discover();   // page_discover.cpp
void discover_shot_console(const std::string& sys);   // screenshots: preselect a console chip

/* ---- gamepack (friend_games_ui.cpp): install a greyed-out friend game from the shared Drive folder ---- */
void poll_gamepack();
void draw_gamepack_pill();   // after the root window (frame.cpp): the install progress pill
void gamepack_shutdown();
void gamepack_enqueue(const std::string& sys, const std::string& title, const std::string& ghost_id);   // install queue (friend_games_ui.cpp)
void gamepack_cancel(const std::string& ghost_id);
int gamepack_state_for(const std::string& ghost_id, float* frac, std::string* label);   // 0 idle, 1 queued, 2 installing
bool gamepack_busy();
bool gamepack_owns(const hub::GameEntry& e);          // lives in RetroHub's managed gamepack folder
void gamepack_uninstall(const hub::GameEntry& e);
bool gamepack_uninstall_ui(const hub::GameEntry& e, float bh);   // button + confirm popup
void gamepack_merge_added(std::vector<hub::GameEntry>* lib);     // apply_scan(): games installed this session
extern bool g_ghost_popup_open;   // app exit: cancel + join the install job


/* ---- page_about.cpp ---- */
void draw_overlays();
void page_about();
void page_admin();   // page_admin.cpp: only ever reachable when fr_is_admin()
void draw_changelog_list();    // page_changelog.cpp: the patch notes list (drawn inside the Updates page)
const std::vector<hubui::changelog::Entry>& changelog_entries();   // page_changelog.cpp: data/changelog.json, loaded once
void draw_welcome();    // welcome_ui.cpp, every frame: the one-time "Welcome back" card after an update


/* ---- frame.cpp ---- */
void draw_update_popup();
void draw_crash_note();   // crash_note_ui.cpp: the "<Emulator> stopped unexpectedly" card (opens only when prompt_allowed())
void crash_note_session_ended(int emu_kind, const std::string& exe_path, const std::string& emu_dir, const std::string& game, unsigned long pid, unsigned long exit_code, long long start_unix, long long session_secs);
float draw_toasts(float bottom, float right, float top);   // returns the height the bottom stack used
bool nav_item(Page pg, const char* label, ui::Icon ic, float w, float expand, ImU32 badge);
void draw_footer(float h);
void global_input();
void draw_frame();


/* ---- shot.cpp ---- */
void save_screenshot(SDL_Renderer* ren, const char* path);
ImGuiKey shot_key(const std::string& n);


#include "friends_ui.h"
#include "group_ui.h"

void bootart_shot_draw(SDL_Renderer* ren);   // boot_art_shot.cpp: HUB_SHOT_BOOTART=<system|all|shelf>
