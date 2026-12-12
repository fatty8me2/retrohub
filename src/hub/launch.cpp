/* RetroHub.exe - the launcher front door.
 *
 * Layout: full-window custom UI (no floating windows): left sidebar nav + content pages
 * (Library, Play Online, Saves, Controllers, Settings, About). Drawn with Dear ImGui on SDL_Renderer.
 *
 * Launch contracts:
 *  - N64 (emulated):  n64run.exe --rom <path> --game <id|unknown> --save-dir <battery dir>
 *                     [--net <server> --room <CODE>-<launch> --slot <lobby slot> --players <n>
 *                      --ports <p0,p1,p2,p3> --delay <d>]
 *  - GBA/GB/GBC/DS:   retrorun.exe --core <x_libretro.dll> --rom <path> --system <gba|gb|gbc|nds>
 *                     --save-dir <battery dir> --state-dir <states dir> --resume [--fullscreen]
 *                     [--net ... same flags as n64run; online uses a fresh temp save dir, no --resume]
 *  - GameCube:        Dolphin (RetroHub download, portable) -b -e <game>; see hubemu::dolphin_args
 *  - 3DS:             <data>\emulators\azahar\azahar.exe -f <game>   (src/hub/emulators.cpp; downloaded on demand)
 *  - Wii U:           Cemu.exe -g <game> -f  (an existing install, else <data>\emulators\cemu with a portable folder)
 *  - Smash (native):  BattleShip.exe --from-hub --no-update-check
 *                     (ALWAYS passed: skips handing back to the hub, and RetroHub's updater is the only one)
 *                     Online, environment variables:
 *                       SSB64_LOBBY_HOST=<server>  (host)   or  SSB64_LOBBY_JOIN=<server> (joiners)
 *                       SSB64_LOBBY_CODE=<CODE>             (BattleShip joins/hosts this exact code;
 *                                                           players pick fighter/stage in its Online window)
 *                       (no autostart: the host presses Start match in Smash)
 */
#include "winutil.h"
#include "pcsx2.h"
#include "ps2.h"
#include "ppsspp.h"
#include "lichii.h"
#include "nx_runner.h"
#include "wiiu_meta.h"
#include "invite.h"
#include "dolphin_speed.h"
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#include "third_party/stb_image.h"
#include "app.h"
#include "launch_guard_logic.h"
#include "synth_input_lock.h"
#include "launch_logic.h"
#include "hang_watch_logic.h"
#include "exit_combo.h"
#include "remote_play.h"
#include "hint_popup.h"
#include "controls_sdl.h"
#include "qm_logic.h"
#include "resume_logic.h"
#include "online_caps.h"
#include "wave3_hooks.h"
#include "resume_more.h"
#include "hookshot.h"
#include "xbox_game.h"
#include "hookshot_build.h"
#include "nup_repair.h"
#include "hub_log.h"
#include "env_scope.h"
#include "proc_spawn.h"
#include "session_journal.h"
#include <mutex>
#include <thread>
#if RH_WIN
#include <xinput.h>
#else
#include <errno.h>
#include <libproc.h>
#include <mach/mach_time.h>
#include <signal.h>
#include "dialogs_mac.h"
#include "plat/plat_proc.h"
#endif

/* Our own runner programs: ".exe" only on Windows. */
static const std::string kRetrorunExe = std::string("retrorun") + plat::kExeSuffix;
static const std::string kN64runExe = std::string("n64run") + plat::kExeSuffix;
static const std::string kStreamrunExe = std::string("streamrun") + plat::kExeSuffix;

hubemu::Installer EMU;   // download-on-demand job + its dialog state
bool EMU_UPDATE_SKIP[8] = {};
UnzipJob UNZ;
hubnp3ds::Runner NP3;                 // 3DS local-wireless forwarder (np_3ds)
std::string NP3_mp;                    // "-m ..." for Azahar once NP3 is ready
hub::GameEntry NP3_game;
bool NP3_pending = false;

/* ---------- process launching ---------- */

#if RH_MAC
/* ---- macOS process helpers (file-local). ProcHandle is {pid, pgid, start_time_us}; the job object of Windows is the process group. ---- */
static plat::proc::Child child_of(const ProcHandle& h) {
    plat::proc::Child c;
    c.pid = h.pid;
    c.pgid = h.pgid;
    c.start_time_us = h.start_time_us;
    return c;
}
static bool is_own_pid(int pid) { return pid == (int)getpid(); }   // QA's fake "running game" is the hub itself: never signal it
static std::vector<int> pgrp_pids(int pgid) {
    std::vector<int> v;
    if (pgid <= 1 || pgid == (int)getpgrp()) return v;   // never the hub's own group
    pid_t buf[512];
    const int bytes = proc_listpgrppids((pid_t)pgid, buf, (int)sizeof buf);
    for (int i = 0; i < bytes / (int)sizeof(pid_t); ++i) if (buf[i] > 0) v.push_back((int)buf[i]);
    return v;
}
static bool group_alive(int pgid) {   // the whole "job": any process left in the emulator's group
    if (pgid <= 1 || pgid == (int)getpgrp()) return false;
    return ::kill(-pgid, 0) == 0 || errno == EPERM;
}
/* POSIX-shell-like split of the argument string the launch code builds (quote() on macOS single-quotes; "..." and backslash escapes also work). No expansion. */
static std::vector<std::string> split_args(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    bool have = false;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '\'') { have = true; for (++i; i < s.size() && s[i] != '\''; ++i) cur += s[i]; }
        else if (c == '"') {
            have = true;
            for (++i; i < s.size() && s[i] != '"'; ++i) {
                if (s[i] == '\\' && i + 1 < s.size() && (s[i + 1] == '"' || s[i + 1] == '\\')) ++i;
                cur += s[i];
            }
        }
        else if (c == '\\' && i + 1 < s.size()) { have = true; cur += s[++i]; }
        else if (c == ' ' || c == '\t' || c == '\n') { if (have) { out.push_back(cur); cur.clear(); have = false; } }
        else { have = true; cur += c; }
    }
    if (have) out.push_back(cur);
    return out;
}
#endif

static starthint::Popup g_hint;

/* The pending-session journal of the launch in progress (session_journal.h): launch_external / launch_hookshot set it just before spawn(),
 * spawn() records the process id in it while the child is still suspended, the caller clears it again. */
static std::shared_ptr<hubjournal::Entry> g_journal_next;
static std::string journal_dir() { return hubjournal::pending_dir(hub::data_dir()); }

bool spawn(const std::string& exe, const std::string& args_in, const std::string& cwd,
                  const std::vector<std::pair<std::string, std::string>>& env, const RunInfo& ri) {
    if (launch_blocked("spawn")) return false;
    std::string args = args_in;
    if (!A.fresh_key.empty()) {   // Home hero "Start fresh": one launch without the auto resume
        if (A.fresh_key == ri.key) { size_t k = args.find(" --resume"); if (k != std::string::npos) args.erase(k, 9); }
        A.fresh_key.clear();
    }
    if (!A.resume_key.empty()) {   // "Resume": one-shot --load-state for exactly this game on a retrorun launch (Lane 2 runners; docs/RUNNER_CTL)
        if (A.resume_key == ri.key && (file_name(exe) == kRetrorunExe || file_name(exe) == kN64runExe) && !A.resume_state.empty()) args += " --load-state " + quote(A.resume_state);
        A.resume_key.clear();
        A.resume_state.clear();
    }
    if (file_name(exe) == kRetrorunExe && args.find(" --net") == std::string::npos && args.find("--net ") != 0)
        args += achievements_launch_args();   // RetroAchievements: offline runs only (never online/rollback/DS wireless)
    if (g_headless) {
        std::string ev;
        for (auto& kv : env) ev += " " + kv.first + "=" + (kv.first == "SSB64_CONTROLS" ? std::string("<profile>") : kv.second);
        shot_trace("spawn", file_name(exe) + " | " + args + (ev.empty() ? "" : " |env" + ev));
        set_notice("Headless test run: launch skipped.");
        return false;
    }
    if (!hubui::launch_allowed(A.proc != nullptr, session_active(), /*system_launch=*/true)) { set_notice(hubui::launch_busy_reason(true)); return false; }   // rooms start their own game inside their own session: only A.proc refuses
    if (!file_exists(exe)) { set_notice("Cannot find " + file_name(exe) + " (" + exe + ")"); return false; }
    std::vector<std::pair<std::string, std::string>> env_all = env;   // + the instant-replay switch for n64run (set below, put back after the spawn)
    if (file_name(exe) == kN64runExe) for (auto& kv : hubui::n64_clips_env(A.st.n64_clips)) env_all.push_back(kv);
    std::vector<std::pair<std::wstring, std::wstring>> wenv;   // the child inherits these; a variable the player already had is given back with its own value afterwards, not removed
    if (!A.st.start_hint) wenv.push_back({L"RETROHUB_START_HINT", L"0"});   // retrorun / n64run read it
    for (auto& e : env_all) wenv.push_back({W(e.first), W(e.second)});
#if RH_WIN
    std::wstring cmd = L"\"" + W(exe) + L"\" " + W(args);
#endif
    const std::vector<hubenv::Saved> env_saved = hubenv::apply(wenv);
    const std::string exe_name = file_name(exe);
    const bool own_runner = exe_name == kRetrorunExe || exe_name == kN64runExe || exe_name == kStreamrunExe || exe == smash_exe_path();   // our own processes that open /hub: they prove the account (strict rooms); emulators never get it
    if (own_runner) fr_ident_env(true);
    /* CREATE_NO_WINDOW: n64run / retrorun are console-subsystem programs (they log to files). Without the flag Windows gives them a
     * console, which on PCs where Windows Terminal is the default console host opens a visible terminal window over the game.
     * GUI emulators (Dolphin, PCSX2, Azahar, Cemu) ignore the flag.
     * The child starts suspended and joins its job (external emulators: follow every process it starts, so a relaunch / hand-off keeps the
     * session open) before it runs its first instruction, so nothing it spawns early can escape the job. */
    const bool want_job = ri.after_exit != nullptr;
#if RH_WIN
    hubproc::SpawnResult sr;
    const bool ok = hubproc::spawn(W(exe), cmd, W(cwd), CREATE_NO_WINDOW, want_job, [](const hubproc::SpawnResult& r) {
        if (!g_journal_next) return;   // record which process this session's after-exit work waits for (still suspended: it cannot have written anything yet)
        g_journal_next->pid = r.pid;
        g_journal_next->created = r.created;
        hubjournal::update(journal_dir(), *g_journal_next);
    }, &sr);
    const unsigned long err = sr.error;
#else
    /* posix_spawn into its own process group (hubproc): the group is the job. The env set above is inherited. The pid is journaled right after the spawn. */
    plat::proc::SpawnOptions so;
    so.exe = exe;
    so.args = split_args(args);
    so.cwd = cwd;
    so.own_group = true;
    /* A RetroHub-managed emulator: point it at its own data folder inside the install (the .app is signed, so nothing is written into the bundle);
     * see hubemu::mac_launch_extra. Cemu is x86_64 only: refuse without Rosetta 2, whoever installed it. */
    for (hubemu::Kind k : {hubemu::Kind::Azahar, hubemu::Kind::Cemu, hubemu::Kind::Dolphin, hubemu::Kind::Pcsx2, hubemu::Kind::Ppsspp,
                           hubemu::Kind::Lichii, hubemu::Kind::Fritchii}) {
        const std::string dir = hubemu::managed_dir(k);
        const std::string under = plat::join(dir, "");   // "<root>/dolphin/": never matches a sibling such as "<root>/dolphin-old"
        if (dir.empty() || exe.compare(0, under.size(), under) != 0) continue;
        const hubemu::MacLaunchExtra x = hubemu::mac_launch_extra(k, dir);
        if (!x.cwd.empty()) so.cwd = x.cwd;
        so.args.insert(so.args.begin(), x.args.begin(), x.args.end());
        so.env_set.insert(so.env_set.end(), x.env.begin(), x.env.end());
        break;
    }
    if (exe.find("/Cemu.app/") != std::string::npos) {
        std::string why;
        if (!hubemu::cemu_rosetta_ok(&why)) { hubenv::restore(env_saved); if (own_runner) fr_ident_env(false); set_notice(why); return false; }
    }
    hubproc::Spawned sr;
    const bool ok = hubproc::spawn(so, [](const hubproc::Spawned& r) {
        if (!g_journal_next) return;
        g_journal_next->pid = (unsigned long)r.pid();
        g_journal_next->created = r.created;
        hubjournal::update(journal_dir(), *g_journal_next);
    }, &sr);
    const unsigned long err = (unsigned long)sr.error;
#endif
    hubenv::restore(env_saved);
    if (own_runner) fr_ident_env(false);
    if (!ok) { set_notice("Could not start " + file_name(exe) + " (error " + std::to_string(err) + ")"); return false; }
#if RH_WIN
    if (want_job) A.job_h = sr.job;
    A.proc = sr.process;
#else
    A.proc.pid = sr.child.pid;
    A.proc.pgid = sr.child.pgid;
    A.proc.start_time_us = sr.child.start_time_us;
    if (want_job) A.job_h = A.proc;   // the process group stands in for the job object
#endif
    A.proc_title = ri.title;
    A.run = ri;
    A.run.controls_path.clear();
    A.run.controls_sys.clear();
    if (args.find("--controls ") != std::string::npos && !g_launch_controls.first.empty()) { A.run.controls_path = g_launch_controls.first; A.run.controls_sys = g_launch_controls.second; }
    g_launch_controls = {};
    A.run.cloud_started = false;
    A.run.pad_exit = ri.after_exit != nullptr || !ri.o2r_prep.empty();   // external emulators and the native Smash port; n64run / retrorun handle the combo themselves
    A.run.start_unix = unix_now();
    A.run.start_tick = plat::tick_ms();
    g_hint = starthint::Popup();   // fresh 5 s controller-tips card for this game (external emulators; the runners draw their own)
    cloud_run_started();
    return true;
}

void sync_smash_prep();

/* ---------- universal leave-game combo for games RetroHub does not own (Dolphin / Azahar / Cemu / mGBA / BattleShip) ---------- */

static bool any_pad_combo() {
    if (autotest_active()) {   // QA only: RETROHUB_AUTOTEST_COMBO_AFTER=<seconds> holds Back+Start virtually once the game has run that long
        static const char* after = std::getenv("RETROHUB_AUTOTEST_COMBO_AFTER");
        if (after && A.proc && plat::tick_ms() - A.run.start_tick >= (unsigned long long)(std::atof(after) * 1000.0)) {
            static bool logged = false;
            if (!logged) { logged = true; autotest_log("virtual exit combo (Back+Start) held"); }
            return true;
        }
    }
#if RH_WIN
    for (DWORD i = 0; i < 4; ++i) {
        XINPUT_STATE xs{};
        if (XInputGetState(i, &xs) == ERROR_SUCCESS && hubctl::xinput_combo_down(xs.Gamepad.wButtons)) return true;
    }
#endif
    SDL_GameControllerUpdate();
    for (auto* c : A.pads) {
        hubctl::PadState st;
        hubctl::read_state(c, &st);
        if (hubctl::exit_combo_down(st)) return true;
    }
    return false;
}

#if RH_WIN
static std::vector<DWORD> game_pids() {
    std::vector<DWORD> v;
    if (A.job_h) {
        char buf[sizeof(JOBOBJECT_BASIC_PROCESS_ID_LIST) + 64 * sizeof(ULONG_PTR)];
        auto* l = (JOBOBJECT_BASIC_PROCESS_ID_LIST*)buf;
        if (QueryInformationJobObject(A.job_h, JobObjectBasicProcessIdList, l, sizeof buf, nullptr))
            for (DWORD i = 0; i < l->NumberOfAssignedProcesses; ++i) v.push_back((DWORD)l->ProcessIdList[i]);
    } else if (A.proc) v.push_back(GetProcessId(A.proc));
    return v;
}
/* Largest visible, captioned top-level window of the running game's processes (the one the tips card is anchored to). */
static HWND game_main_window() {
    struct Pick { std::vector<DWORD> pids; HWND best = nullptr; long long area = 0; } pk;
    pk.pids = game_pids();
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        auto* p = (Pick*)lp;
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (std::find(p->pids.begin(), p->pids.end(), pid) == p->pids.end() || !IsWindowVisible(h) || (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) return TRUE;
        RECT r{};
        if (!GetClientRect(h, &r)) return TRUE;
        long long a = (long long)(r.right - r.left) * (r.bottom - r.top);
        if (a > p->area) { p->area = a; p->best = h; }
        return TRUE;
    }, (LPARAM)&pk);
    return pk.best;
}

/* Watchdog-only: does the game still own ANY top-level window? A minimised window counts (its client rect is 0x0, which game_main_window
 * deliberately skips for focus / tips / screenshots); only a destroyed or hidden one does not. */
static bool game_has_window() {
    struct Ctx { std::vector<DWORD> pids; bool found = false; } c;
    c.pids = game_pids();
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        auto* p = (Ctx*)lp;
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (std::find(p->pids.begin(), p->pids.end(), pid) == p->pids.end()) return TRUE;
        RECT r{};
        if (!IsIconic(h) && !GetClientRect(h, &r)) return TRUE;
        if (hubhang::window_counts_as_present(IsWindowVisible(h) != 0, IsIconic(h) != 0, r.right - r.left, r.bottom - r.top, (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0)) { p->found = true; return FALSE; }
        return TRUE;
    }, (LPARAM)&c);
    return c.found;
}

bool game_window_pid(unsigned long* pid) {
    HWND h = game_main_window();
    if (!h) return false;
    DWORD p = 0;
    GetWindowThreadProcessId(h, &p);
    *pid = p;
    return p != 0;
}

#else
static std::vector<int> game_pids() {
    std::vector<int> v;
    if (A.job_h) v = pgrp_pids(A.job_h.pgid);
    if (A.proc && std::find(v.begin(), v.end(), A.proc.pid) == v.end()) v.push_back(A.proc.pid);
    return v;
}
/* macOS: the "window handle" of the running game is its CGWindowID (largest normal-layer on-screen window of the game's processes), cast to a pointer;
 * 0 / nullptr when it has none. Nothing dereferences it: it is only compared and passed back to qm_describe_window(). */
static bool game_main_window_info(unsigned* id, int* pid) {
    long long best = 0;
    bool found = false;
    for (const MacWindow& w : mac_windows_of_pids(game_pids(), false)) {
        const long long a = (long long)w.w * w.h;
        if (w.on_screen && a > best) { best = a; *id = w.id; *pid = w.pid; found = true; }
    }
    return found;
}
static NativeWindow game_main_window() {
    unsigned id = 0; int pid = 0;
    return game_main_window_info(&id, &pid) ? (NativeWindow)(uintptr_t)id : nullptr;
}
/* Watchdog-only: does the game still own ANY normal window (a minimised one counts)? */
static bool game_has_window() {
    for (const MacWindow& w : mac_windows_of_pids(game_pids(), true))
        if (w.w > 0 && w.h > 0) return true;
    return false;
}
bool game_window_pid(unsigned long* pid) {
    unsigned id = 0; int p = 0;
    if (!game_main_window_info(&id, &p) || p <= 0) return false;
    *pid = (unsigned long)p;
    return true;
}
#endif
static void start_hint_tick() {
    if (g_headless || !A.proc || !A.run.pad_exit || !A.st.start_hint) { g_hint.close(); return; }
    g_hint.tick(game_main_window(), false, false);
}

#if RH_WIN
struct CloseCtx { std::vector<DWORD> pids; int n = 0; };
static BOOL CALLBACK close_cb(HWND h, LPARAM lp) {
    auto* c = (CloseCtx*)lp;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    for (DWORD p : c->pids) if (p == pid && IsWindowVisible(h)) { PostMessageW(h, WM_CLOSE, 0, 0); c->n++; break; }
    return TRUE;
}

#else
/* Asks one process to end the way the player would (Cmd+Q for a GUI app, SIGTERM otherwise); never the hub itself. */
static void ask_pid_to_close(int pid) {
    if (pid <= 0 || is_own_pid(pid)) return;
    if (!mac_request_quit(pid)) ::kill(pid, SIGTERM);
}
#endif
#if RH_WIN
/* Reliable foreground for a USER-requested raise (View+Y open / close). The foreground lock is bypassed by attaching to the current
 * foreground thread's input queue plus the Alt-key trick; verified with GetForegroundWindow and retried briefly (<= ~200 ms). */
static bool force_foreground(HWND target) {
    const HWND before = GetForegroundWindow();
    struct Log { HWND t, b; ~Log() { qm_log(std::string("force_foreground target=") + (t == A.hwnd ? "hub" : "game") + " before=" + qm_describe_window(b) + " after=" + qm_describe_window(GetForegroundWindow())); } } log_guard{target, before};
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (GetForegroundWindow() == target) return true;
        HWND fg = GetForegroundWindow();
        DWORD fgt = fg ? GetWindowThreadProcessId(fg, nullptr) : 0, me = GetCurrentThreadId();
        const bool attached = fgt && fgt != me && AttachThreadInput(me, fgt, TRUE);
        keybd_event(VK_MENU, 0, 0, 0);
        BringWindowToTop(target);   // popup-guard: ok (user hotkey)
        SetForegroundWindow(target);   // popup-guard: ok (user hotkey)
        keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0);
        if (attached) AttachThreadInput(me, fgt, FALSE);
        if (GetForegroundWindow() == target) return true;
        Sleep(40);
    }
    return GetForegroundWindow() == target;
}

std::string qm_describe_window(void* hw) {
    HWND h = (HWND)hw;
    if (!h) return "none";
    char cls[64] = "?", title[80] = "";
    GetClassNameA(h, cls, sizeof cls);
    GetWindowTextA(h, title, sizeof title);
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    char buf[256];
    std::snprintf(buf, sizeof buf, "%p[pid %lu %s \"%s\"%s]", (void*)h, (unsigned long)pid, cls, title, h == A.hwnd ? " HUB" : "");
    return buf;
}
bool hub_is_foreground() { return A.hwnd && GetForegroundWindow() == A.hwnd; }

void focus_hub() {
    if (!A.hwnd || g_headless) return;
    /* Only for the user's own View+Y / cheats pad combo during a game (qm_open_live, cheats_open_live). Never automatic. */
    if (IsIconic(A.hwnd)) ShowWindow(A.hwnd, SW_RESTORE);   // popup-guard: ok (user hotkey)
    if (qm_is_open()) hub_menu_topmost(true);   // the menu stays visible even if the game takes the foreground back (Dolphin did)
    if (!force_foreground(A.hwnd))
        std::fprintf(stderr, "focus_hub: could not take the foreground (foreground=%p hub=%p); the quick menu still reads the pad directly\n", (void*)GetForegroundWindow(), (void*)A.hwnd);
}

/* Only while the user's quick menu is open (set by focus_hub from qm_open_live, always cleared when the menu closes). */
void hub_menu_topmost(bool on) {
    static bool is_on = false;
    if (!A.hwnd || g_headless || on == is_on) return;
    is_on = on;
    SetWindowPos(A.hwnd, on ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);   // popup-guard: ok (user's View+Y menu only; cleared on close)
}

#else
std::string qm_describe_window(void* hw) {
    if (!hw) return "none";
    char buf[96];
    std::snprintf(buf, sizeof buf, "window#%lu", (unsigned long)(uintptr_t)hw);
    return buf;
}
bool hub_is_foreground() { return A.win && (SDL_GetWindowFlags(A.win) & SDL_WINDOW_INPUT_FOCUS) != 0; }

void focus_hub() {
    if (!A.win || g_headless) return;
    /* Only for the user's own View+Y / cheats pad combo during a game (qm_open_live, cheats_open_live). Never automatic. */
    if (SDL_GetWindowFlags(A.win) & SDL_WINDOW_MINIMIZED) SDL_RestoreWindow(A.win);   // popup-guard: ok (user hotkey)
    if (qm_is_open()) hub_menu_topmost(true);
    SDL_RaiseWindow(A.win);   // popup-guard: ok (user hotkey)
    plat::proc::activate_pid((int)getpid());   // popup-guard: ok (user hotkey): the app itself comes forward, not just its window
}

/* Only while the user's quick menu is open (set by focus_hub from qm_open_live, always cleared when the menu closes). */
void hub_menu_topmost(bool on) {
    static bool is_on = false;
    if (!A.win || g_headless || on == is_on) return;
    is_on = on;
    SDL_SetWindowAlwaysOnTop(A.win, on ? SDL_TRUE : SDL_FALSE);   // popup-guard: ok (user's View+Y menu only; cleared on close)
}

#endif
void pad_exit_watch() {
    static hubctl::ExitCombo combo;
    static bool closing = false;
    static unsigned long long closed_at = 0;
    if (!A.proc || !A.run.pad_exit || g_headless) { combo.reset(); closing = false; return; }
    unsigned long long now = plat::tick_ms();
    if (closing) {   // emulator ignored the close for 20 s: leave it alone (never kill the user's emulator)
        if (now - closed_at > 20000) closing = false;
        return;
    }
    if (!combo.update(any_pad_combo(), (long long)now)) return;
    closing = true;
    closed_at = now;
    set_notice(A.proc_title + ": closing (Back + Start held)...", 8.0);
    request_game_close();
}

/* Lichii builds 88-95 (build 88 release notes, known issue; still unfixed in build 95; not known for builds 125 and 130, so the watch stays on): a fence-worker shutdown race can leave lichii.exe waiting after its window closed. The session
 * (save copy-back, vault sync) waits for the whole job, so once the game had a window and every window of the job has been gone for 15 s,
 * the job is ended, but only after the process also stopped using the CPU AND the disk for 10 s (since build 130 Lichii drains its shader cache, may compact a multi-GB cache log and
 * store a driver blob at exit: disk-bound work that barely uses the CPU must not be cut off). Only RetroHub's own Lichii runs in that job (Kind::Lichii is never a user's install); by handle, never by image name. */
static bool g_hookshot_run = false;   // the running game is a native build, Hookshot or Longshot (set by launch_hookshot)
static std::string g_native_name;      // "Hookshot" | "Longshot": which one
bool hookshot_running() { return g_hookshot_run && A.proc; }
const char* hookshot_running_name() { return g_native_name.empty() ? "Hookshot" : g_native_name.c_str(); }
static bool g_fritchii_run = false;   // the running Switch game is Fritchii (set at spawn)
bool fritchii_running() { return g_fritchii_run && A.proc; }

void lichii_hang_watch() {
    static hubhang::HangWatch watch;   // the decision lives in hang_watch_logic.h (unit-tested by hub_hangwatch_test)
    if (!A.proc) { g_hookshot_run = false; g_fritchii_run = false; }
    if (!A.proc || A.run.system_short != "switch" || g_headless || g_hookshot_run) { watch.reset(); return; }   // Hookshot has its own exit; the hang is a Lichii issue (builds 88-95; builds 125 and 130 unknown)
    const unsigned long long now = plat::tick_ms();
    const bool window = game_has_window();   // a minimised game still has its window (the cap must never end a minimised game)
    unsigned long long cpu = 0, io = 0;
#if RH_MAC
    if (!window && A.proc) {   // CPU time in 100 ns units (as on Windows) and bytes read + written, from libproc; a failed read counts as 0
        struct proc_taskinfo ti;
        if (proc_pidinfo(A.proc.pid, PROC_PIDTASKINFO, 0, &ti, sizeof ti) == (int)sizeof ti) {
            mach_timebase_info_data_t tb{1, 1};
            mach_timebase_info(&tb);
            cpu = ((ti.pti_total_user + ti.pti_total_system) * tb.numer / tb.denom) / 100;
        }
        rusage_info_v2 ru{};
        if (proc_pid_rusage(A.proc.pid, RUSAGE_INFO_V2, (rusage_info_t*)&ru) == 0) io = ru.ri_diskio_bytesread + ru.ri_diskio_byteswritten;
    }
#else
    if (!window) {
        FILETIME c, x, k, u;   // total CPU time (100 ns units) of the game process; a failed read counts as 0
        if (GetProcessTimes(A.proc, &c, &x, &k, &u))
            cpu = (((unsigned long long)k.dwHighDateTime << 32) | k.dwLowDateTime) + (((unsigned long long)u.dwHighDateTime << 32) | u.dwLowDateTime);
        IO_COUNTERS ic;   // bytes read + written so far (disk-bound work, e.g. Lichii's shader-cache writer (since build 130) / log compaction, uses little CPU)
        if (GetProcessIoCounters(A.proc, &ic)) io = ic.ReadTransferCount + ic.WriteTransferCount;
    }
#endif
    if (watch.tick(now, window, cpu, io) != hubhang::Verdict::End) return;
    autotest_log("lichii: window closed 15 s ago but the process is still running (Lichii exit hang): ending its job");
#if RH_WIN
    if (A.job_h) TerminateJobObject(A.job_h, 0);
    else TerminateProcess(A.proc, 0);
#else
    if (is_own_pid(A.proc.pid)) return;
    plat::proc::kill_tree(child_of(A.job_h ? A.job_h : A.proc), 500);   // SIGTERM to the group, SIGKILL after the grace
#endif
}

/* macOS: a CGWindowID cast to a pointer (see game_main_window), nullptr when the game has no window. */
void* running_game_hwnd() { return g_headless ? nullptr : (void*)game_main_window(); }
std::vector<unsigned long> running_game_pids() { std::vector<unsigned long> v; for (auto p : game_pids()) v.push_back((unsigned long)p); return v; }

#if RH_WIN
void focus_game() {
    if (g_headless) return;
    hub_menu_topmost(false);   // first: clearing it after the game is raised would put the hub back above the game
    CloseCtx c;
    c.pids = game_pids();
    struct Pick { std::vector<DWORD> pids; HWND hwnd = nullptr; } pk;
    pk.pids = c.pids;
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        auto* p = (Pick*)lp;
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        for (DWORD q : p->pids) if (q == pid && IsWindowVisible(h) && !p->hwnd) { p->hwnd = h; return FALSE; }
        return TRUE;
    }, (LPARAM)&pk);
    if (!pk.hwnd) return;
    if (IsIconic(pk.hwnd)) ShowWindow(pk.hwnd, SW_RESTORE);   // popup-guard: ok (raises the GAME, not the hub)
    if (!force_foreground(pk.hwnd))   // popup-guard: ok (raises the GAME, not the hub)
        std::fprintf(stderr, "focus_game: game did not become the foreground window\n");
}

#else
void focus_game() {
    if (g_headless) return;
    hub_menu_topmost(false);   // first: clearing it after the game is raised would put the hub back above the game
    int target = 0;
    for (int p : game_pids()) if (!is_own_pid(p) && plat::proc::pid_has_window(p)) { target = p; break; }
    if (!target && A.proc && !is_own_pid(A.proc.pid)) target = A.proc.pid;
    if (!target) return;
    if (!plat::proc::activate_pid(target))   // popup-guard: ok (raises the GAME, not the hub)
        std::fprintf(stderr, "focus_game: game did not become the foreground app\n");
}

/* Windows virtual-key code -> macOS kVK_* (the launch code and the emulator tables speak VK). -1 = not mapped. */
static int mac_keycode_for_vk(int vk) {
    static const int fkeys[] = {0x7A, 0x78, 0x63, 0x76, 0x60, 0x61, 0x62, 0x64, 0x65, 0x6D, 0x67, 0x6F, 0x69, 0x6B, 0x71, 0x6A};   // F1..F16
    if (vk >= 0x70 && vk <= 0x7F) return fkeys[vk - 0x70];
    switch (vk) {
        case 0x09: return 0x30;   // Tab
        case 0x0D: return 0x24;   // Return
        case 0x1B: return 0x35;   // Escape
        case 0x20: return 0x31;   // Space
        case 0x25: return 0x7B; case 0x26: return 0x7E; case 0x27: return 0x7C; case 0x28: return 0x7D;   // arrows
        default: return -1;
    }
}

#endif
/* Wii U: Cemu's default global hotkey "toggle pad screen" is Ctrl+Tab (shown in its first-run assistant). Cemu reads it from the
 * keyboard state of its window, so the game window is brought forward and the keys are injected. */
/* Raises the running game and presses one key chord, but only while a game window is the foreground window (re-checked before every key-down;
 * releases always go out). Returns how many keys were pressed. Shared by the Wii U pad-screen toggle and the PSP state keys. */
#if RH_WIN
static int send_game_chord(const std::vector<int>& keys) {
    /* UI frame thread: never wait for another key burst (a Dolphin speed burst can run for seconds), skip this press instead. */
    std::unique_lock<std::mutex> burst(hubinput::synth_input_mutex(), std::try_to_lock);
    if (!burst.owns_lock()) { autotest_log("chord skipped: another key burst is running"); return 0; }
    focus_game();
    std::vector<DWORD> pids = game_pids();
    auto game_fg = [&]() {   // re-checked before every key-down; releases always go out
        DWORD pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        for (DWORD p : pids) if (p == pid) return !qm_is_open();
        return false;
    };
    return hubqm::run_key_chord(keys, game_fg, [](int k, bool up) {
        INPUT i{}; i.type = INPUT_KEYBOARD; i.ki.wVk = (WORD)k; i.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
        SendInput(1, &i, sizeof(INPUT));
    });
}

#else
static int send_game_chord(const std::vector<int>& keys) {
    /* UI frame thread: never wait for another key burst, skip this press instead. */
    std::unique_lock<std::mutex> burst(hubinput::synth_input_mutex(), std::try_to_lock);
    if (!burst.owns_lock()) { autotest_log("chord skipped: another key burst is running"); return 0; }
    if (!plat::proc::accessibility_trusted(false)) {   // CGEvent posting needs the Accessibility permission
        plat::proc::accessibility_trusted(true);
        set_notice("To send keys to the game, allow RetroHub in System Settings > Privacy & Security > Accessibility.", 12.0);
        return 0;
    }
    focus_game();
    const std::vector<int> pids = game_pids();
    int game_pid = 0;
    for (int p : pids) if (!is_own_pid(p) && plat::proc::pid_has_window(p)) { game_pid = p; break; }
    if (!game_pid) return 0;
    auto game_fg = [&]() {   // re-checked before every key-down; releases always go out
        const int fg = mac_frontmost_pid();
        for (int p : pids) if (p == fg) return !qm_is_open();
        return false;
    };
    unsigned mods = 0;
    return hubqm::run_key_chord(keys, game_fg, [&](int k, bool up) {
        unsigned bit = k == 0x10 ? 1u : k == 0x11 ? 2u : k == 0x12 ? 4u : (k == 0x5B || k == 0x5C) ? 8u : 0u;   // Shift, Control, Alt (Option), Win (Command)
        if (bit) { if (up) mods &= ~bit; else mods |= bit; return; }
        const int kc = mac_keycode_for_vk(k);
        if (!up && kc >= 0) plat::proc::send_key(game_pid, kc, mods);   // down + up in one event pair
    });
}

#endif
void wiiu_toggle_gamepad_screen() {
    if (g_headless || !A.proc) return;
    if (autotest_active()) { autotest_log("wiiu: toggle pad screen hotkey (not injected: QA runs on a hidden desktop, injected keys would reach the user's)"); return; }
    std::vector<int> keys = hubemu::cemu_toggle_gamepad_keys();
    int n = send_game_chord(keys);
    autotest_log(n == (int)keys.size() ? "wiiu: toggle pad screen hotkey sent" : "wiiu: toggle pad screen hotkey aborted (game not foreground)");
}

/* PSP: PPSSPP keeps F2 (quick save state) and F4 (quick load state) as built-in accelerators while RetroHub's controls.ini leaves them unmapped
 * (ppsspp.h). Same pattern as the Wii U pad-screen chord: the game window is raised by the user's own request, keys go out only while the game is foreground. */
void ppsspp_send_state(bool save) {
    if (g_headless || !A.proc || A.run.system_short != "psp") return;
    if (autotest_active()) { autotest_log(std::string("psp: ") + (save ? "save" : "load") + " state key (not injected: QA runs on a hidden desktop)"); return; }
    std::vector<int> keys = hubemu::ppsspp_state_keys(save);
    int n = send_game_chord(keys);
    autotest_log(n == (int)keys.size() ? "psp: state key sent" : "psp: state key aborted (game not foreground)");
}

/* Dolphin Speed row: Dolphin's emulation-speed hotkeys are bound to Ctrl+Shift+F13/F14 (emulators.cpp, dolphin_hotkeys_ini).
 * After the menu closes and focus_game() ran, wait (up to 3 s) until a game window is the foreground window, then press each key.
 * Keys are only ever sent while the game is foreground, so they cannot reach another app. Runs off the UI thread (70 presses at
 * 8x take a few seconds). Nothing is raised or shown here. */
#if RH_WIN
void dolphin_send_speed_keys(const std::vector<int>& vks, std::function<void(int)> done_cb) {
    if (g_headless || !A.proc || vks.empty()) { if (done_cb) done_cb(-1); return; }
    if (autotest_active()) { autotest_log("dolphin: speed hotkeys (" + std::to_string(vks.size()) + ") not injected: QA runs on a hidden desktop"); if (done_cb) done_cb(-1); return; }
    std::vector<DWORD> pids = game_pids();
    std::thread([pids, vks, done_cb]() {
        auto game_fg = [&]() {
            DWORD pid = 0;
            GetWindowThreadProcessId(GetForegroundWindow(), &pid);
            for (DWORD p : pids) if (p == pid) return true;
            return false;
        };
        for (int i = 0; i < 60 && !game_fg(); ++i) Sleep(50);
        if (!game_fg()) { qm_log("speed burst: game never became foreground, not sent"); if (done_cb) done_cb(-1); return; }
        std::lock_guard<std::mutex> burst(hubinput::synth_input_mutex());   // one key burst at a time (a chord or quickmenu.cpp's state keys must not interleave)
        Sleep(150);
        auto key = [](int vk, bool up) {
            INPUT i{};
            i.type = INPUT_KEYBOARD;
            i.ki.wScan = (WORD)vk;   // a scancode: DirectInput (Dolphin's keyboard backend) ignores virtual-key-only events
            i.ki.dwFlags = KEYEVENTF_SCANCODE | (up ? KEYEVENTF_KEYUP : 0);
            SendInput(1, &i, sizeof(INPUT));
        };
        /* re-checked before every key event: game still foreground and the hub menu not open; modifiers always released */
        const int done = hubqm::run_key_burst(vks, hubqm::kDolphinScanCtrl, hubqm::kDolphinScanShift, [&] { return game_fg() && !qm_is_open(); },
                             [&](int sc, bool up) { key(sc, up); Sleep(up ? 35 : 20); });   // edge-triggered in Dolphin: hold, then release
        qm_log("speed burst: " + std::to_string(done) + "/" + std::to_string(vks.size()) + " presses");
        if (done_cb) done_cb(done);
    }).detach();
}

#else
void dolphin_send_speed_keys(const std::vector<int>& vks, std::function<void(int)> done_cb) {
    // TODO(macOS lane 7b): Dolphin's speed hotkeys on macOS (its HotkeysNew.ini bindings and key codes) are defined with the Dolphin macOS pin; until then no key is sent.
    (void)vks;
    qm_log("speed burst: not supported on macOS yet, not sent");
    if (done_cb) done_cb(-1);
}

#endif
/* View (Back) + right bumper while a Wii U game runs, held 250 ms (hubctl::pad_screen_combo_down per pad; Start, Y, LT, RT must not be held). One toggle per hold. */
void wiiu_pad_watch() {
    static hubctl::PadScreenCombo combo;
    static unsigned long long qa_until = 0;
    bool down = false;
    if (A.proc && !g_headless && A.run.system_short == "wiiu") {
#if RH_WIN
        static unsigned long long next_probe[4] = {0, 0, 0, 0};   // an empty XInput slot is slow to ask: look again at most every 2 s
        const unsigned long long now_tick = plat::tick_ms();
        for (DWORD i = 0; i < 4; ++i) {   // Xbox pads, read directly (works while the game window has the focus)
            if (now_tick < next_probe[i]) continue;
            XINPUT_STATE xs{};
            const DWORD r = XInputGetState(i, &xs);
            if (r == ERROR_DEVICE_NOT_CONNECTED) { next_probe[i] = now_tick + 2000; continue; }
            if (r == ERROR_SUCCESS &&
                hubctl::pad_screen_combo_down(hubctl::pad_from_xinput(xs.Gamepad.wButtons, xs.Gamepad.bLeftTrigger, xs.Gamepad.bRightTrigger))) down = true;
        }
#endif
        SDL_GameControllerUpdate();   // SDL pad state must not depend on the main loop having pumped events
        for (auto* c : A.pads) {   // SDL pads
            hubctl::PadState st;
            hubctl::read_state(c, &st);
            if (hubctl::pad_screen_combo_down(st)) down = true;
        }
        if (autotest_active()) if (const char* after = std::getenv("RETROHUB_AUTOTEST_PADSWAP_AFTER")) {   // QA only: hold the combo for 400 ms after N seconds
            static bool fired = false;
            if (!fired && plat::tick_ms() - A.run.start_tick >= (unsigned long long)(std::atof(after) * 1000.0)) { fired = true; qa_until = plat::tick_ms() + 400; }
            if (plat::tick_ms() < qa_until) down = true;
        }
    }
    if (combo.update(down, (long long)plat::tick_ms())) {
        /* The pad is read whichever window has focus: act only when RetroHub or this session's own game is in front, never pull Cemu
         * over another game the player switched to (QA's hidden desktop has no meaningful foreground window, so it is exempt). */
#if RH_WIN
        DWORD fg = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &fg);
#else
        const unsigned long fg = (unsigned long)mac_frontmost_pid();
#endif
        std::vector<unsigned long> gp;
        for (auto p : game_pids()) gp.push_back((unsigned long)p);
        if (autotest_active() || hubui::pad_combo_may_act(fg, plat::current_pid(), gp)) wiiu_toggle_gamepad_screen();
    }
}

void request_game_close() {
    if (A.run.pad_exit_fn) { A.run.pad_exit_fn(); return; }
#if RH_WIN
    CloseCtx c;
    c.pids = game_pids();
    EnumWindows(close_cb, (LPARAM)&c);
#else
    for (int p : game_pids()) ask_pid_to_close(p);
#endif
}

void close_pid_windows(unsigned long pid) {
#if RH_WIN
    CloseCtx c;
    c.pids.push_back((DWORD)pid);
    EnumWindows(close_cb, (LPARAM)&c);
#else
    ask_pid_to_close((int)pid);
#endif
}

void poll_process() {
    sync_smash_prep();
    pad_exit_watch();
    start_hint_tick();
    cheats_pad_watch();
    wiiu_pad_watch();
    lichii_hang_watch();
    if (!A.proc) return;
#if RH_WIN
    if (WaitForSingleObject(A.proc, 0) != WAIT_OBJECT_0) return;
    if (A.job_h) {   // the emulator may have handed the game to a child: wait until the whole job is gone
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION ji{};
        if (QueryInformationJobObject(A.job_h, JobObjectBasicAccountingInformation, &ji, sizeof ji, nullptr) && ji.ActiveProcesses > 0) return;
        CloseHandle(A.job_h);
        A.job_h = nullptr;
    }
    DWORD code = 0;
    GetExitCodeProcess(A.proc, &code);
    const uint64_t secs = (plat::tick_ms() - A.run.start_tick) / 1000;   // the game's own time: measured before the after-exit work (save copy-back) below
    const DWORD proc_id = GetProcessId(A.proc);
    CloseHandle(A.proc);
    A.proc = nullptr;
#else
    /* macOS: the leader's exit (plat::proc::wait reaps it and remembers the code), then every process left in its group, like the job object. */
    static int s_waited_pid = 0, s_exit = 0;
    if (s_waited_pid != A.proc.pid) {
        int c = 0;
        if (!plat::proc::wait(child_of(A.proc), 0, &c)) return;
        s_waited_pid = A.proc.pid;
        s_exit = c;
    }
    if (A.job_h) {
        if (group_alive(A.job_h.pgid)) return;
        A.job_h = nullptr;
    }
    const unsigned long code = (unsigned long)s_exit;
    const uint64_t secs = (plat::tick_ms() - A.run.start_tick) / 1000;   // the game's own time: measured before the after-exit work (save copy-back) below
    const unsigned long proc_id = (unsigned long)A.proc.pid;
    s_waited_pid = 0;
    A.proc = nullptr;
#endif
    hub::rom_cache_pin(nullptr);   // its unpacked copy may be trimmed again
    /* no focus_hub() here: the game just closed, the hub must not jump in front of whatever the user does next */
    sync_smash_prep();
    transferpak_run_finished();   // Wave 3 X1: the Game Boy game's save changed too
    palpark_process_ended();   // Wave 3 X3: a GBA game in the DS Slot-2 may have a new save
    if (A.run.after_exit) { auto fn = std::move(A.run.after_exit); A.run.after_exit = nullptr; fn(); }
    if (!A.run.key.empty()) {
        if (secs >= 1) { hub::record_play(A.run.key, A.run.start_unix, secs); if (!A.run.system_short.empty()) hub::saves::playlog_append(A.run.system_short, A.run.key, (int64_t)A.run.start_unix, (int64_t)secs); }
        resume_note_exit(A.run.system_short, A.run.key, A.run.online, A.run.start_unix);   // Wave 3 R1: which PC wrote the resume point
        if (hubui::exit_should_touch_game(!A.run.key.empty(), A.run.track, A.run.online, A.run.system_short))
            { hub::saves::touch_game(A.run.system_short, A.run.key, A.run.title); hub::saves::history_snapshot_game(A.run.system_short, A.run.key); }
        if (A.run.cloud_started) {
            A.run.cloud_started = false;
            /* The lease release is an HTTP call (up to 5 s): never on the frame thread. Tracked: relaunch of this game waits for it, shutdown joins it. */
            hub::saves::GameId cid{A.run.system_short, A.run.key};
            if (!cloud_bg_run(cid.gkey(), [cid]() { hub::saves::cloud_game_exited(cid); }))
                hub::saves::cloud_game_exited(cid);   // shutting down (window hidden): do it here so the lease release is never dropped
        }   // after touch_game: pushes this game in the background
        hub::flush_library_state();
        if (secs >= 1) fr_playtime_session_ended();
        refresh_state(A.run.key);
    }
    hublog::info("game exited: emulator kind %d, exit code 0x%lx, session %llu s", A.run.emu_kind, (unsigned long)code, (unsigned long long)secs);
    crash_note_session_ended(A.run.emu_kind, A.run.emu_exe, A.run.emu_dir, A.run.title, proc_id, code, (long long)A.run.start_unix, (long long)secs);   // a crash (not a hub-ended or normal exit) -> a note for the next time the hub is in front
    A.vault_dirty = true;
    A.info_at = -100;
    if (!A.run.result_file.empty()) { rivals_ingest(A.run.result_file); A.run.result_file.clear(); }   // before the room state is reset
    if (A.run.online) group_session_ended(secs);
    room_session_ended();
    if (A.run.remote_play) set_notice(hubrp::exit_text(code, false), 20.0);   // streamrun guest: its own exit codes
    else if (!A.run.left_name.empty() && (code == 0 || code == 4 || code == 8)) set_notice(hubui::exit_text_for(code, A.run.left_name), 20.0);
    else if (A.run.dropin && !hubui::dropin_exit_text(code).empty()) set_notice(hubui::dropin_exit_text(code), 20.0);
    else set_notice(A.proc_title + ": " + (code == 0 ? std::string("closed.") : hubui::exit_code_text(code)), 20.0);
    auto_sync();
}

/* Core DLL: <exe>\cores\ (packaged) or <Hub>\deps\cores\ (dev). */
std::string find_core(const std::string& name) {
    std::string f = name + "_libretro" + plat::kLibSuffix;
    std::string p = hub::exe_dir() + "cores" + plat::kSep + f;
    if (file_exists(p)) return p;
    return find_upward(std::string("deps") + plat::kSep + "cores" + plat::kSep + f);
}
std::string quote(const std::string& s) { return winutil::quote_arg(s); }

/* Game window caption: "<title> — RetroHub" (UTF-8 em dash), quoted for the command line. */
std::string title_arg(const std::string& game_title) { return hubui::title_arg(game_title); }   // launch_logic.h

/* retrorun names the DS save <stem>.srm after the ROM file. A zipped ROM is extracted as rom.<ext>, so pass the inner name's stem. */
std::string save_stem_arg(const hub::GameEntry& e) {
    return hubui::save_stem_arg(e.save_stem);
}

/* Env for every Smash Classic launch: ROM hand-off + vault save path. Migrates the legacy save once (copy, never delete). */
/* The Smash ROM in the scanned library ("" when none). */
std::string smash_rom_from_library() {
    std::vector<hubui::RomRef> refs;
    for (auto& g : A.lib) refs.push_back({g.catalog_id, g.serial, g.path});
    return hubui::find_smash_rom(refs);
}

std::vector<std::pair<std::string, std::string>> smash_env(const std::string& exe) {
    std::string rom = smash_rom_from_library();
    std::string save = hubui::smash_save_file(hub::saves::battery_dir(hubui::kSmashSaveSystem, hubui::kSmashSaveKey));
    std::string legacy = dir_of(exe) + "ssb64_save.bin";
    bool vault_has = file_exists(save), legacy_has = file_exists(legacy);
    if (hubui::smash_migrate_legacy_save(legacy, save)) {
        // copied once; the vault owns the save from now on
    } else if (!A.st.smash_save_notice_shown &&
               hubui::smash_save_conflict(vault_has, legacy_has, read_text_file(save), read_text_file(legacy))) {
        // both exist and differ: the vault wins; tell the player once where the old local save is
        A.st.smash_save_notice_shown = true;
        mark_dirty();
        push_toast(hubui::smash_save_conflict_text(legacy), ui::WARN, 12.0);
    }
    auto env = hubui::smash_launch_env(rom, save);
    {   // BattleShip applies RetroHub's n64 profile (with --from-hub): SSB64_CONTROLS=<resolved profile json>
        hubctl::Profile p = controls_profile("n64", hubui::kSmashSaveKey);
        /* Not customized (same mapping as the built-in default, even if an "n64-custom" copy exists from just opening the page):
         * send the built-in name so BattleShip keeps its natural Smash layout (hub_controls_apply.cpp checks "default-n64"). */
        p = hubctl::canonical_name(p);
        std::string path = hub::data_dir() + "controls_run_smash.json";
        if (hubctl::write_profile_file(path, p)) env.push_back({"SSB64_CONTROLS", path});
    }
    return env;
}

/* "Preparing" toast: kept up while the native Smash process runs and BattleShip.o2r is still missing; removed when either ends. */
void sync_smash_prep() {
    const std::string txt = hubui::smash_prep_text();
    bool want = A.proc && !A.run.o2r_prep.empty() && hubui::smash_prep_visible(true, file_exists(A.run.o2r_prep));
    if (want) {
        double now = ImGui::GetTime();
        for (auto& t : A.toasts)
            if (t.text == txt) { t.until = now + 14.0; return; }
        push_toast(txt, ui::WARN, 14.0);
        return;
    }
    A.toasts.erase(std::remove_if(A.toasts.begin(), A.toasts.end(), [&](const Toast& t) { return t.text == txt; }), A.toasts.end());
}

RunInfo run_info_for(const hub::GameEntry& e, bool online) {
    RunInfo ri;
    ri.key = e.key;
    ri.system_short = is_native(e) ? std::string(hubui::kSmashSaveSystem) : sys_short(e);
    ri.title = e.title;
    ri.track = true;   // the native port is tracked too: its save lives in the vault (n64 / native:smash64)
    ri.online = online;
    qm_prepare(ri, e);
    return ri;
}


/* ---------- 3DS (Azahar) and Wii U (Cemu): external emulators, see docs/EMULATORS.md ---------- */



/* Size of the image inside a zipped 3DS game (read once from the zip's directory). */
uint64_t unpacked_size(const hub::GameEntry& e) {
    if (e.system == hub::System::GC || e.system == hub::System::Wii || e.system == hub::System::PS2 || e.system == hub::System::PSP || (e.system == hub::System::WiiU && e.issue == "extract")) return e.unpacked ? e.unpacked : e.size;   // from the scan cache; never runs tar on the UI thread
    static std::map<std::string, uint64_t> cache;
    auto it = cache.find(e.path);
    if (it == cache.end()) it = cache.emplace(e.path, hub::zip_3ds_unpacked_size(e)).first;
    return it->second ? it->second : e.size;
}

std::string launch_path_for(const hub::GameEntry& e) {
    if (e.issue == "extract") return hub::extracted_3ds_path(e);
    return e.path;
}

hubemu::CemuP1 cemu_player1_for(const hub::GameEntry& e, const hubemu::Install& inst, uint64_t wiiu_tid) {
    /* no Cemu found yet: Play installs RetroHub's own download, which is always managed */
    return hubemu::cemu_player1(e, wiiu_tid, inst.exe.empty() || inst.managed, A.st.cemu_manage_controls, gs_values_for(e));
}

/* Hookshot / Longshot (hookshot.h): the native Ocarina of Time build the player chose plays instead of Lichii. Offline only; its save sits in the same vault folder Lichii uses. */
static void launch_hookshot(const hub::GameEntry& e, const RunInfo& ri, const std::string& battery, hookshot::Flavor fl) {
    const hookshot::FlavorInfo& fi = hookshot::info(fl);
    const std::string name = fi.name;
    const std::string exe = hookshot::exe_path(fl);
    /* Longshot v4.1.0 uses a self-contained builder with its own CLI and env vars. Legacy Longshot v1.0.0 and Hookshot v2.1.0 use the old flat layout. */
    const bool builder_ls = hookshot::uses_builder(fl) && !hookshot::is_legacy_longshot(hookshot::game_dir(fl));
    if (g_headless) {
        shot_trace("external", std::string(fi.id) + " ready | " + exe);
        set_notice("Headless test run: launch skipped.");
        return;
    }
    if (hookshot::swap_in_progress() && hookshot::build_status().flavor == fl) { set_notice(name + " is being updated: try again in a moment.", 8.0); return; }   // (the other flavor's swap never touches this one's folder)
    if (hubemu::is_running(exe)) { set_notice(name + " is already running. Close it first, then start the game from RetroHub.", 10.0); return; }
    /* For Longshot v4.1.0, also check if longshot-game.exe is running from builds/default/ */
    if (builder_ls) {
        const std::string game_exe = hookshot::game_dir(fl) + plat::kSep + "builds" + plat::kSep + "default" + plat::kSep + "longshot-game.exe";
        if (hookshot::exe_running_from(game_exe)) { set_notice(name + " is already running. Close it first, then start the game from RetroHub.", 10.0); return; }
    }
    /* Longshot v4.1.0 bundles dav1d 1.5.4 and does not need Microsoft's AV1 Video Extension. */
    if (hookshot::needs_av1_extension(fl) && !hookshot::av1_decoder_present(true)) { hookshot_av1_ask(e); return; }   // Hookshot would open a top-most box over the game: ask here instead
    /* One lock for launching and replaying a leftover session (session_journal.h): held until the spawn has returned and the journal is written.
     * A replay is copying a save tree right now: say so instead of freezing the frame. */
    std::unique_lock<std::mutex> session_guard(hubjournal::session_lock(), std::try_to_lock);
    if (!session_guard.owns_lock()) { set_notice("Still saving your last game. Try again in a moment."); return; }
    auto sess = std::make_shared<hubemu::SaveSession>(hookshot::begin_save_session(e, battery, fl));
    autotest_log("external: " + std::string(fi.id) + " save session " + std::string(sess->active ? "active" : "inactive") + " " + sess->summary);
    if (!sess->error.empty()) {   // the vault -> Hookshot copy failed: starting would play an older or missing save (and end_session must not run)
        set_notice("Couldn't copy your save into " + name + " (" + sess->error + "). The game was not started, so nothing changes.", 15.0);
        return;
    }
    std::vector<std::pair<std::string, std::string>> env;
    std::string args = "";
    if (builder_ls) {
        /* Longshot v4.1.0: use the CLI with --profile and set its specific env vars */
        args = "play --profile " + quote(hookshot::profile_dir(fl)) + " --output text";
        if (hub::gs::is_fullscreen(gs_values_for(e))) env.push_back({"HOS_FULLSCREEN", "1"});
        const std::string cache_dir = (std::filesystem::u8path(hookshot::kit_dir()) / "longshot-cache").u8string();
        env.push_back({"LONGSHOT_CACHE", cache_dir});
        env.push_back({"HOS_SYSTEM_MODS_OFF", "discord"});   // disables Longshot 4.1's Discord system mod
        env.push_back({"LONGSHOT_NO_AV1_NOTICE", "1"});      // suppresses any AV1 popup
    } else {
        /* Hookshot v2.1.0 or legacy Longshot v1.0.0: keep exact existing behavior */
        if (hub::gs::is_fullscreen(gs_values_for(e))) env.push_back({"HOS_FULLSCREEN", "1"});
        env.push_back({"HOOKSHOT_NO_UPDATE_CHECK", "1"});   // Hookshot v2.1.0 would ask GitHub for a newer release and could open a top-most box: never over a game
        env.push_back({"HOS_DISCORD", "0"});                // and would set a Discord status by default
        env.push_back({"HOOKSHOT_NO_AV1_NOTICE", "1"});     // RetroHub asked about the AV1 decoder itself (above); the game's own box stays shut
        env.push_back({"RX_VK_NO_MESH_WARNING", "1"});      // the builder already checked the graphics card: no top-most warning box
    }
    RunInfo r = ri;
    auto jr = std::make_shared<hubjournal::Entry>();   // the pending-session journal: replayed at the next hub start when the hub is closed during play
    jr->emu_kind = fi.journal_kind;   // (not a hubemu::Kind: 100 Hookshot, 101 Longshot)
    jr->emu_exe = exe;
    jr->inst_dir = hookshot::user_dir(fl);
    jr->system_short = hub::system_short(e.system);
    jr->game_key = e.key;
    jr->title = e.title;
    jr->sess = *sess;
    const std::string jdir = journal_dir();
    if (sess->active) hubjournal::begin(jdir, *jr);
    r.after_exit = [sess, jr, jdir, name]() {   // Hookshot's save folder -> vault
        hubjournal::finish(*sess, *jr, jdir);
        autotest_log("end_session: " + sess->summary + (sess->error.empty() ? "" : " ERROR " + sess->error));
        if (!sess->error.empty()) push_toast("Could not copy the save into the vault: " + sess->error + " (" + name + "'s copy is untouched)", ui::WARN, 15.0);
    };
    autotest_log("external: starting " + exe);
    if (sess->active) g_journal_next = jr;
    std::string cwd = dir_of(exe);   // the program's own folder (Longshot's sits in bin\)
    while (!cwd.empty() && (cwd.back() == '\\' || cwd.back() == '/')) cwd.pop_back();
    const bool started = spawn(exe, args, cwd, env, r);
    g_journal_next.reset();
    if (started) { g_hookshot_run = true; g_native_name = name; }
    else { autotest_log("external: spawn failed"); hubjournal::abort_unspawned(*jr, jdir, false); }
}

void unzip_play_request(const hub::GameEntry& e);   // (below, beside start_unzip; ps1_ui.cpp uses it too)

void launch_external(const hub::GameEntry& e, const RunInfo& ri, const std::string& battery, const std::string& mp_arg) {
    if (launch_blocked("launch_external")) return;
    hubemu::Kind kind = hubemu::kind_for(e.system);
    if (kind == hubemu::Kind::Lichii && !ri.online && !ri.room && hookshot_lichii_once_consume(e.key)) { /* "Play with Lichii this time": skip Hookshot once */ }
    else if (kind == hubemu::Kind::Lichii && !ri.online && !ri.room) {   // before any Lichii-only step: a native build works without Lichii, keys or firmware
        const hookshot::Decision d = hookshot::decide(e, gs_values_for(e));
        if (d.choice == hookshot::Choice::Native) { launch_hookshot(e, ri, battery, d.flavor); return; }
        if (d.choice == hookshot::Choice::NativeNotBuilt && hookshot::swap_in_progress() && hookshot::build_status().flavor == d.flavor) {   // its own rebuild is being put in place this moment (the folder is renamed for an instant): not "not built"
            set_notice(std::string(hookshot::info(d.flavor).name) + " is being updated: try again in a moment.", 8.0);
            return;
        }
        if (d.choice == hookshot::Choice::NativeNotBuilt) {   // the player chose Hookshot / Longshot and it is not on this PC: say so. Never quietly start an emulator instead.
            if (g_headless) { shot_trace("external", std::string(hookshot::info(d.flavor).id) + " not built | " + d.why); set_notice("Headless test run: launch skipped."); return; }
            autotest_log("external: " + std::string(hookshot::info(d.flavor).id) + " chosen but not ready: " + d.why);
            hookshot_missing_ask(e, (int)d.flavor, d.why);
            return;
        }
    }
    if (kind == hubemu::Kind::Lichii) kind = nx_planned_emulator(e, ri.online || ri.room);   // switch.runner (Ocarina of Time defaults to Fritchii unless chosen), offline only like Hookshot: the same code path as Lichii, with Fritchii's own install folder
    hubemu::Bios ps2_bios;
    if (kind == hubemu::Kind::Pcsx2) {   // no BIOS: say so before anything is unpacked, downloaded or started
        ps2_bios = hubemu::pcsx2_find_bios(hubemu::pcsx2_bios_search_dirs(A.st.ps2_bios_dir, A.st.rom_folders));
        if (ps2_bios.file.empty()) { ps2_bios_ask(e.key); return; }
    }
    if ((e.system == hub::System::N3DS || e.system == hub::System::GC || e.system == hub::System::Wii || e.system == hub::System::PS2 || e.system == hub::System::PSP || e.system == hub::System::WiiU) && e.issue == "extract" && hub::extracted_3ds_path(e).empty()) {   // archived image: ask once, unpack, then start
        unzip_play_request(e);
        return;
    }
    /* One lock for launching and replaying a leftover session (session_journal.h): held until the spawn has returned and the journal is written.
     * A replay is copying a save tree right now: say so instead of freezing the frame. */
    std::unique_lock<std::mutex> session_guard(hubjournal::session_lock(), std::try_to_lock);
    if (!session_guard.owns_lock()) { set_notice("Still saving your last game. Try again in a moment."); return; }
    hubemu::Install inst = hubemu::find(kind, A.st.cemu_exe, e.path);
    {   // a download / update job already runs (or its question is up): never ask over it, and never start the build it is replacing
        const bool want_install = inst.exe.empty();
        const bool want_update = !want_install && inst.outdated && !g_headless && !EMU_UPDATE_SKIP[(int)kind] && !hubemu::is_running(inst.exe);
        if (EMU.state == hubemu::Installer::Working && (EMU.kind == kind || want_install || want_update)) {
            set_toast(std::string(hubemu::name(EMU.kind)) + (EMU.updating ? " is updating" : " is downloading") + ". Press Play again when it is done.", false, 6.0);
            return;
        }
        if (EMU.state == hubemu::Installer::Asking && (EMU.kind == kind || want_install || want_update)) return;   // its question is already on screen
    }
    if (inst.exe.empty()) {   // not installed: ask, download, then start this game
        shot_trace("external", std::string(hubemu::name(kind)) + " not-installed -> install dialog");
        EMU.kind = kind;
        EMU.game_key = e.key;
        EMU.updating = false;
        EMU.state = hubemu::Installer::Asking;
        return;
    }
    if (inst.outdated && !g_headless && !EMU_UPDATE_SKIP[(int)kind] && !hubemu::is_running(inst.exe)) {   // an older pinned build: offer the in-place update first (never while it runs)
        EMU.kind = kind;
        EMU.game_key = e.key;
        EMU.updating = true;
        EMU.state = hubemu::Installer::Asking;
        return;
    }
    if (g_headless) {
        hub::gs::Values gv = gs_values_for(e);
        bool fs0 = hub::gs::is_fullscreen(gv);
        std::string g0 = launch_path_for(e);
        std::string a0 = kind == hubemu::Kind::Azahar ? hubemu::azahar_args(g0, fs0, mp_arg)
                         : kind == hubemu::Kind::Dolphin ? (e.system == hub::System::Wii ? hubemu::dolphin_wii_args(g0, fs0, gv["wii.aspect"] != "4:3") : hubemu::dolphin_args(g0, fs0, "<card>"))
                         : kind == hubemu::Kind::Pcsx2 ? hubemu::pcsx2_args(g0, fs0)
                         : kind == hubemu::Kind::Ppsspp ? hubemu::ppsspp_args(g0, fs0)
                         : hubemu::is_nx(kind) ? hubemu::lichii_args(g0, fs0) : hubemu::cemu_args(g0, fs0);
        if (hubemu::is_nx(kind)) { hubemu::NxSetup ns = hubemu::lichii_setup_status(inst.dir); a0 += std::string(" | keys ") + (ns.prod_keys ? "yes" : "no") + " firmware " + (ns.firmware ? "yes" : "no"); }
        if (hubemu::is_nx(kind)) {
            bool upd = false, fast = false;
            std::string fa;
            for (const auto& kv : hubemu::nx_env(kind, gv, hubemu::physical_ram_bytes(), hubemu::nx_title_id_of_key(e.key))) { if (kv.first == "EDEN_UPDATE_URL") upd = true; if (kv.first == "EDEN_NX2_NO_REACTIVE") fast = true; if (kv.first == "EDEN_NX2_FRAMES_AHEAD") fa = kv.second; }
            const bool pre = kind != hubemu::Kind::Fritchii && hubemu::lichii_preload_all(gv, hubemu::physical_ram_bytes());   // Lichii: the ini key [Renderer] build_all_cached_shaders (lichii_ini_launch); Fritchii prepares shaders itself and gets no key
            a0 += std::string(" | preload all shaders ") + (pre ? "yes" : "no") + " | fast GPU reads " + (fast ? "yes" : "no") + " | frames ahead " + (fa.empty() ? "unset" : fa);
            std::string line = std::string(kind == hubemu::Kind::Fritchii ? "fritchii" : "lichii") + ": build_all_cached_shaders " + (kind == hubemu::Kind::Fritchii ? "not written" : pre ? "true" : "false") + ", EDEN_NX2_NO_REACTIVE " + (fast ? "set" : "not set") + ", EDEN_NX2_FRAMES_AHEAD " + (fa.empty() ? "not set" : fa);
            if (kind == hubemu::Kind::Fritchii) line += std::string(", EDEN_UPDATE_URL ") + (upd ? "pinned" : "missing") + ", leftover update files: " + (hubemu::update_leftovers(kind, inst.dir).empty() ? "none" : hubemu::update_leftovers(kind, inst.dir));
            autotest_log(line);
        }
        shot_trace("external", std::string(hubemu::name(kind)) + " installed | " + a0);
        set_notice("Headless test run: launch skipped.");
        return;
    }
    if (kind == hubemu::Kind::Fritchii) {
        if (!hubemu::update_leftovers(kind, inst.dir).empty()) {   // its own updater was cut short: starting it would open an "Interrupted Update" box over the game. Offer the normal reinstall instead.
            EMU.kind = kind;
            EMU.game_key = e.key;
            EMU.updating = true;
            EMU.state = hubemu::Installer::Asking;
            return;
        }
        if (hubemu::is_running(inst.exe)) { set_notice("Lichii or Fritchii is already running. Close it first, then start the game from RetroHub.", 10.0); return; }   // (same program name): no copying while one runs
        if (nxprep_gate(e, inst.dir)) return;   // one-time copy of keys / firmware / shader cache from Lichii (own thread, dialog); the launch resumes by itself
    }
    if (hubemu::is_nx(kind) && !switch_ready_or_ask(e, inst.dir, kind)) return;   // keys / firmware first (the player's own; switch_ui.cpp)
    if (hubemu::is_running(inst.exe)) {   // a second launch would hand over to the running instance and end the session early
        set_notice(std::string(hubemu::name(kind)) + " is already running. Close it first, then start the game from RetroHub.", 10.0);
        return;
    }
    /* Wii U title id, worked out once (the key, else the unpacked .wua; 0 for .wud/.wux): player 1's controller, the game profile, the save
     * mapping and the journal all use this one value. (launch_path_for(e) is the `game` below: only PCSX2 swaps in another image.) */
    const uint64_t wiiu_tid = kind == hubemu::Kind::Cemu ? hubemu::wiiu_title_id_for(e, launch_path_for(e)) : 0;
    if (kind == hubemu::Kind::Azahar) {
        if (inst.managed) { hubctl::Profile p3 = controls_profile("3ds", e.key); hubemu::prepare_azahar(inst.dir, p3, azahar_pad_for(p3)); }
    } else if (kind == hubemu::Kind::Dolphin) {
        hubemu::dolphin_migrate_old(hub::data_dir(), hub::exe_dir(), inst.dir);
        dolphin_speed_start();   // first: virtual DSU pad on 127.0.0.1:26761.. (first free port; DSUClient.ini gets that port); false = all busy -> quickmenu uses the keyboard path
        if (e.system == hub::System::Wii) {
            hubctl::Profile pw = controls_profile("wii", e.key), pg = controls_profile("gc", e.key);
            hubemu::WiiCtrl wm = hubemu::wii_controller_for(e, gs_values_for(e));
            hubemu::prepare_dolphin_wii(inst.dir, dolphin_pads_for(wm == hubemu::WiiCtrl::GameCube ? pg : pw), pw, pg, wm);
        } else {
            hubctl::Profile pg = controls_profile("gc", e.key);
            hubemu::prepare_dolphin(inst.dir, dolphin_pads_for(pg), pg);
        }
        real_boot_dolphin_apply(inst.dir, real_boot_plan(e));   // GameCube IPL startup (this launch only)
        if (!ri.online && !ri.room) gba_link_apply_dolphin(e, inst.dir);   // Wave 3 X2: integrated GBA per port (offline only; GC netplay never comes through here, the guard is belt and braces)
        cheats_apply_dolphin(e, inst.dir + plat::kSep + "User", false, true, nullptr);   // enabled cheats -> GameSettings\<GAMEID>.ini (stale RetroHub entries removed)
        if (autotest_active() && std::getenv("RETROHUB_AUTOTEST_GCPAD_INI")) {   // QA only: scripted pad (constant/timer expressions) instead of the user's mapping
            std::error_code ec;
            std::filesystem::copy_file(std::getenv("RETROHUB_AUTOTEST_GCPAD_INI"), std::filesystem::path(inst.dir) / "User" / "Config" / "GCPadNew.ini", std::filesystem::copy_options::overwrite_existing, ec);
            autotest_log(std::string("gcpad override: ") + (ec ? ec.message() : "ok"));
        }
    } else if (kind == hubemu::Kind::Pcsx2) {
        hubctl::Profile pp = controls_profile("ps2", e.key);
        const bool buzz = hubemu::pcsx2_is_buzz_game(e.catalog_id) || e.title.compare(0, 5, "Buzz!") == 0;   // a Buzz! quiz outside the catalog needs the buzzers too
        const int ps2_players = std::max(2, local_players_for(e));   // two pads always work; the multitap only for a game with 3-4 players
        std::string perr = hubemu::prepare_pcsx2(inst.dir, ps2_pads_for(pp, ps2_players), pp, ps2_bios, e.key, gs_values_for(e), buzz);
        if (!perr.empty()) { set_notice("Could not set up PCSX2: " + perr, 12.0); return; }
        real_boot_pcsx2_apply(inst.dir, real_boot_plan(e));   // fast boot off = the PS2 BIOS intro plays
    } else if (kind == hubemu::Kind::Ppsspp) {   // portable memstick under the managed dir; controls from the "psp" profile on the first XInput pad
        hubctl::Profile pq = controls_profile("psp", e.key);
        hubemu::CemuPads cp = cemu_pads_for(pq);
        std::string perr = hubemu::prepare_ppsspp(inst.dir, pq, cp.xinput.empty() ? 0 : cp.xinput[0], gs_values_for(e));
        if (!perr.empty()) { set_notice("Could not set up PPSSPP: " + perr, 12.0); return; }
    } else if (hubemu::is_nx(kind)) {   // (Lichii and Fritchii) portable user\ under the managed dir; player 1 from the "switch" profile on one SDL pad
        hubctl::Profile px = controls_profile(hubctl::console_key(e), e.key);
        std::string guid; int port = 0; hubemu::SdlBinds binds;
        const std::string nm = hubemu::name(kind);
        if (!lichii_pad_for(px, &guid, &port, &binds)) set_notice("No controller found: connect one and " + nm + " picks it up (or set it in " + nm + "'s Controls).", 10.0);
        std::string perr = hubemu::prepare_lichii(inst.dir, px, guid, port, gs_values_for(e), hub::gs::is_fullscreen(gs_values_for(e)), &binds,
                                                  kind == hubemu::Kind::Fritchii ? &hubemu::nx_skip_keys(kind) : nullptr);
        if (perr.empty() && kind == hubemu::Kind::Fritchii) perr = hubemu::prepare_fritchii(inst.dir);   // pins Fritchii's settings migration (after the config write above)
        if (!perr.empty()) { set_notice("Could not set up " + nm + ": " + perr, 12.0); return; }
    } else if (kind == hubemu::Kind::Cemu && cemu_player1_for(e, inst, wiiu_tid) != hubemu::CemuP1::Unmanaged) {   // RetroHub's own Cemu, or the user's own one (backed up once, then RetroHub's controls; setting is ON by default)
        hubctl::Profile pw = controls_profile("wiiu", e.key);
        hubemu::CemuPads cp = ri.dsu_players > 0 ? hubemu::cemu_pads_with_dsu(cemu_pads_for_own(pw), ri.dsu_players) : cemu_pads_for_own(pw);
        cp.p1_pro = cemu_player1_for(e, inst, wiiu_tid) == hubemu::CemuP1::Pro;   // Twilight Princess HD: a Pro Controller, so its item and map screens show on the TV
        autotest_log(std::string("cemu: player 1 = ") + (cp.p1_pro ? "Wii U Pro Controller" : "Wii U GamePad"));
        if (inst.managed) hubemu::prepare_cemu_managed(inst.dir, pw, cp);
        else {
            const std::string ad_s = winutil::getenv_utf8("APPDATA");
            hubemu::prepare_cemu_own(hubemu::cemu_user_data_dir(inst.dir, ad_s), pw, cp, true);
        }
    } else if (ri.dsu_players > 0) {
        set_notice("Remote play needs RetroHub to manage Cemu's controls (Controllers page, Let RetroHub manage Wii U controls) - the guests' controllers won't reach the game otherwise.", 15.0);
    }
    hub::gs::Values gsv = gs_values_for(e);
    bool fs = hub::gs::is_fullscreen(gsv);
    std::string game = launch_path_for(e);
    if (kind == hubemu::Kind::Pcsx2) {   // PCSX2 cannot open a .cue: hand it the bin (or an iso built once in the rom-cache)
        std::string img, ierr;
        if (!hub::ps2::launch_image(game, hub::extract_3ds_dir(e), &img, &ierr)) { set_notice("Could not start " + e.title + ": " + ierr + ".", 12.0); return; }
        game = img;
    }
    std::string cemu_user;   // Cemu's user data folder (portable\ / beside settings.xml / %APPDATA%\Cemu)
    if (kind == hubemu::Kind::Cemu) {
        const std::string ad_s = winutil::getenv_utf8("APPDATA"); const char* ad = ad_s.empty() ? nullptr : ad_s.c_str();
        cemu_user = inst.managed ? inst.dir + plat::kSep + "portable" : hubemu::cemu_user_data_dir(inst.dir, ad ? ad : "");
        if (inst.managed) hubemu::apply_game_settings(kind, inst.dir, gsv);
        else if (!hubemu::prepare_cemu_own_settings(cemu_user, gsv)) autotest_log("cemu: settings.xml of the own install left untouched (missing or no backup possible)");
        autotest_log("cemu: user data " + cemu_user + " title " + hub::hex16(wiiu_tid));
        hubemu::apply_cemu_game_profile(cemu_user, wiiu_tid, gsv);
        autotest_log("cemu: profile applied");
    } else {
        hubemu::apply_game_settings(kind, inst.dir, gsv, e.system);
    }
    if (hubemu::is_nx(kind) && e.system == hub::System::Switch) {   // the newest save across Lichii, Fritchii and the vault goes into THIS emulator's folder first (a no-op while only one of them is installed)
        hubemu::NxSaveSync ss;
        ss.launching = kind;
        ss.title_id = hubemu::title_id_from_key(e.key);
        const hubemu::Install li = hubemu::find(hubemu::Kind::Lichii, "", ""), fr = hubemu::find(hubemu::Kind::Fritchii, "", "");
        ss.lichii_dir = li.exe.empty() ? std::string() : li.dir;
        ss.fritchii_dir = fr.exe.empty() ? std::string() : fr.dir;
        ss.battery = battery;
        ss.game_label = e.key;
        const hubemu::NxSaveSyncReport rep = hubemu::nx_sync_saves_before_launch(ss);
        if (rep.ran) autotest_log("nx saves: " + (rep.ok ? rep.summary : "ERROR " + rep.error));
        if (!rep.ok) { set_notice("Couldn't compare your saves between Lichii and Fritchii (" + rep.error + "). The game was not started. Nothing was lost: every save file that could have been replaced was backed up first (save-backups, and the vault's _conflicts folder).", 15.0); return; }
    }
    if (hubemu::is_nx(kind) && game.size() >= 4) {   // a damaged .nup copy: put the intact stand-in files in the emulator's LayeredFS folder first (quiet: never blocks, fails or shows anything)
        std::string ext = game.substr(game.size() - 4);
        for (char& ch : ext) ch = (char)std::tolower((unsigned char)ch);
        if (ext == ".nup") {
            auto rp = gsv.find("switch.repair_damaged");
            const hub::nuprepair::Ensure er = hub::nuprepair::ensure(game, inst.dir + plat::kSep + "user", rp == gsv.end() || rp->second != "off", hub::data_dir() + "nup-repair");   // (the "healthy copy" record lives in RetroHub's own data folder, never the emulator's)
            autotest_log(er.summary);
        }
    }
    auto sess = std::make_shared<hubemu::SaveSession>(hubemu::begin_session(e, inst, battery, "", wiiu_tid, hubemu::nx_manifest_suffix(kind)));
    autotest_log("external: save session " + std::string(sess->active ? "active" : "inactive") + " " + sess->summary + (sess->error.empty() ? "" : " ERROR " + sess->error));
    if (sess->active && !sess->error.empty()) {
        /* The vault -> emulator copy had a problem (the emulator's own copy is untouched; the game still starts). Said now, in the hub, and cleared:
         * left in place it came back after the game as "Could not copy the save into the vault", hid any real copy-back failure behind it, and kept
         * the pending-session journal for a pointless replay. (An inactive session copies nothing back, so its error stays for the after-exit note.) */
        hublog::warn("external: save copy into %s: %s", hubemu::name(kind), sess->error.c_str());
        set_notice("Your newest save could not be put into " + std::string(hubemu::name(kind)) + " first: " + sess->error, 15.0);
        sess->error.clear();
    }
    /* Pending-session journal (session_journal.h): what the after-exit work needs, so it still happens when RetroHub is closed during play
     * (replayed at the next start once the emulator has ended) and the Cemu overrides below are put back when the spawn fails. */
    auto jr = std::make_shared<hubjournal::Entry>();
    jr->emu_kind = (int)kind;
    jr->emu_exe = inst.exe;
    jr->inst_dir = inst.dir;
    jr->inst_managed = inst.managed;
    jr->system_short = hub::system_short(e.system);
    jr->game_key = e.key;
    jr->game_path = e.path;
    jr->title = e.title;
    jr->sess = *sess;
    if (hubemu::is_nx(kind) && e.system == hub::System::Switch) { jr->nx_install_dir = inst.dir; jr->nx_title_id = hubemu::title_id_from_key(e.key); }
    if (kind == hubemu::Kind::Cemu) { jr->cemu_user = cemu_user; jr->cemu_tid = wiiu_tid; jr->revert_profile = true; jr->revert_own_settings = !inst.managed; }
    const std::string jdir = journal_dir();
    const bool journaled = sess->active || kind == hubemu::Kind::Cemu;
    if (journaled) hubjournal::begin(jdir, *jr);
    std::string args = kind == hubemu::Kind::Azahar ? hubemu::azahar_args(game, fs, mp_arg)
                       : kind == hubemu::Kind::Dolphin ? (e.system == hub::System::Wii ? hubemu::dolphin_wii_args(game, fs, gsv.count("wii.aspect") ? gsv.at("wii.aspect") != "4:3" : true, hub::gs::volume_of(gsv)) : hubemu::dolphin_args(game, fs, hubemu::dolphin_card_root(inst.dir, e.key) + plat::kSep + "GCI", hub::gs::volume_of(gsv)))
                       : kind == hubemu::Kind::Pcsx2 ? hubemu::pcsx2_args(game, fs)
                       : kind == hubemu::Kind::Ppsspp ? hubemu::ppsspp_args(game, fs)
                       : hubemu::is_nx(kind) ? hubemu::lichii_args(game, fs)
                                                       : hubemu::cemu_args(game, fs);
    if (autotest_active() && std::getenv("RETROHUB_AUTOTEST_DOLPHIN_ARGS") && kind == hubemu::Kind::Dolphin)   // QA only: extra Dolphin flags (e.g. -m movie.dtm)
        args = std::string(std::getenv("RETROHUB_AUTOTEST_DOLPHIN_ARGS")) + " " + args;
    if (e.issue == "encrypted") set_notice("This 3DS image is encrypted: Azahar needs your own AES keys (aes_keys.txt in its user\\sysdata folder).", 12.0);
    if (e.issue == "keys") {
        std::string why = hub::wiiu_keys_message(hub::wiiu_keys_check(cemu_user, inst.dir, hubemu::wiiu_probe()), "wud");
        set_notice(why.empty() ? std::string("Disc images (.wud/.wux) need your disc key in Cemu's keys.txt. A .wua needs no keys.") : why, 20.0);
    }
    RunInfo r = ri;
    r.emu_kind = (int)kind; r.emu_exe = inst.exe; r.emu_dir = inst.dir;   // for the crash note
    r.after_exit = [sess, jr, jdir, kind]() {   // emulator save folder -> vault, before the sync runs
        hubjournal::finish(*sess, *jr, jdir);   // puts back what RetroHub changed in the user's Cemu, re-reads the Switch save folders, copies the saves, deletes the journal
        if (kind == hubemu::Kind::Dolphin) gba_link_after_exit();   // Wave 3 X2: GBA saves -> vault (no-op without a GBA link)
        autotest_log("end_session: " + sess->summary + (sess->error.empty() ? "" : " ERROR " + sess->error));
        NP3.stop();
        if (!sess->error.empty()) push_toast("Could not copy the save into the vault: " + sess->error + " (your emulator's copy is untouched)", ui::WARN, 15.0);
    };
    autotest_log("external: starting " + inst.exe + " " + args);
    std::vector<std::pair<std::string, std::string>> xenv;   // added to RetroHub's environment for the child (spawn)
    if (hubemu::is_nx(kind)) { xenv = hubemu::nx_env(kind, gsv, hubemu::physical_ram_bytes(), hubemu::nx_title_id_of_key(e.key)); autotest_log(std::string(hubemu::name(kind)) + ": " + std::to_string(xenv.size()) + " extra environment variable(s)"); }
    if (journaled) g_journal_next = jr;
    const bool started = spawn(inst.exe, args, inst.dir, xenv, r);
    g_journal_next.reset();
    if (!started) {
        autotest_log("external: spawn failed");
        NP3.stop();
        /* The emulator never ran: put the temporary Cemu overrides back. (When another game is running, its own session owns them: leave everything.) */
        hubjournal::abort_unspawned(*jr, jdir, !A.proc && !session_active());
    }
    else g_fritchii_run = kind == hubemu::Kind::Fritchii;
}

void start_unzip(const hub::GameEntry& e) {
    if (UNZ.state == UnzipJob::Working && !UNZ.done) {   // one still unpacking: joining it here would freeze the frame thread for minutes
        set_notice("Another game is still being unpacked. Try again when it has finished.");
        return;
    }
    if (UNZ.th.joinable()) UNZ.th.join();   // finished (done is set as its last step): returns at once
    UNZ.done = false;
    UNZ.ok = false;
    UNZ.cancel = false;
    UNZ.got = 0;
    UNZ.total = unpacked_size(e);
    UNZ.error.clear();
    UNZ.state = UnzipJob::Working;
    hub::GameEntry copy = e;
    UNZ.th = std::thread([copy]() {
        std::string out, err;
        bool ok = hub::extract_3ds_zip(copy, [](uint64_t done, uint64_t total) { UNZ.got = done; UNZ.total = total; return !UNZ.cancel.load(); }, &out, &err);
        if (!ok) { std::lock_guard<std::mutex> lk(UNZ.mu); UNZ.error = err; }
        UNZ.ok = ok;
        UNZ.done = true;
    });
}
/* Play on an archived image (launch_external, ps1_play): the unpack question, or the unpack at once for a shared-pack game. Never while an unpack
 * runs (launch_guard_logic.h unpack_step): Play can also come from outside the modal dialog (a desktop shortcut, an install that finished). */
void unzip_play_request(const hub::GameEntry& e) {
    switch (hubui::unpack_step(UNZ.state == UnzipJob::Working, UNZ.key == e.key, gamepack_owns(e))) {
        case hubui::UnpackStep::BusySame: set_notice(e.title + " is still being unpacked. Press Play again when it is done."); return;
        case hubui::UnpackStep::BusyOther: set_notice("Another game is still being unpacked. Try again when it has finished."); return;
        case hubui::UnpackStep::StartNow: UNZ.key = e.key; start_unzip(e); return;   // installed from a shared pack: the player already chose this game, no question
        case hubui::UnpackStep::Ask: UNZ.key = e.key; UNZ.state = UnzipJob::Asking; return;
    }
}

#if RH_MAC
void flash_taskbar() {
    if (!A.win || g_headless || game_active()) return;   // a bounce is still a popup: nothing while a game runs
    mac_bounce_dock();   // one Dock bounce until the player looks at RetroHub; never takes focus
}

void add_game_shortcut(const hub::GameEntry& e) {
    (void)e;
    // TODO(macOS lane 9): a Desktop alias / .app launcher that runs `RetroHub --play <key>` (retrohub:// URL scheme exists).
    set_notice("Desktop shortcuts are not available on macOS yet.");
}
#else
void flash_taskbar() {
    if (!A.hwnd || g_headless || game_active()) return;   // a flash is still a popup: nothing while a game runs
    FLASHWINFO fi{};
    fi.cbSize = sizeof(fi);
    fi.hwnd = A.hwnd;
    fi.dwFlags = FLASHW_TRAY | FLASHW_TIMERNOFG;   // taskbar button only, until the user looks at RetroHub; no activation
    fi.uCount = 6;
    FlashWindowEx(&fi);   // popup-guard: ok (guarded by game_active above)
}

void add_game_shortcut(const hub::GameEntry& e) {
    std::wstring dir = shell_shortcut_dir();
    if (dir.empty()) { set_notice("Desktop shortcuts are only created by an installed RetroHub."); return; }
    std::wstring key = W(e.key);
    if (!invite_is_valid_game_key(key)) { set_notice("This game cannot be added to the desktop."); return; }
    std::wstring icon;
    if (hubart::enabled()) {   // cover art as the icon when it is already cached (button click on the frame thread: the *_cached calls never touch the network)
        std::string name, png;
        int w = 0, h = 0;
        std::string err;
        if (hubart::detail::resolve_name_cached(e, &name, nullptr) &&
            hubart::detail::fetch_decode_cached(sys_short(e), name, hubart::Kind::Boxart, &w, &h, &err, &png)) {
            int iw = 0, ih = 0, comp = 0;
            std::ifstream pf(std::filesystem::path(W(png)), std::ios::binary);
            std::string bytes((std::istreambuf_iterator<char>(pf)), std::istreambuf_iterator<char>());
            unsigned char* px = bytes.empty() ? nullptr : stbi_load_from_memory((const unsigned char*)bytes.data(), (int)bytes.size(), &iw, &ih, &comp, 4);
            if (px) {
                std::wstring icodir = W(hub::data_dir() + "icons\\");
                CreateDirectoryW(icodir.c_str(), nullptr);
                std::wstring ico = icodir + key + L".ico";
                if (shell_write_ico(ico, px, iw, ih)) icon = ico;
                stbi_image_free(px);
            }
        }
    }
    std::wstring lnk = dir + L"\\" + shell_game_shortcut_name(W(e.title));
    if (shell_write_game_shortcut(lnk, winutil::exe_path_w(), key, W(e.title), icon)) set_toast("Added " + e.title + " to your desktop.");
    else set_notice("Could not create the shortcut.");
}
#endif

/* saves-F1 / Wave 3 R1 (resume_logic.h, resume_more.cpp): " --resume" only when the resume point is not older than the newest save,
 * or the player chose it; the older-save choice is asked once at Play (resume_choice_gate). */
static std::string resume_arg(const hub::GameEntry& e, const std::string& battery, const std::string& states, bool blocked) {
    return resume_launch_arg(e, battery, states, blocked);
}

void play_entry(const hub::GameEntry& e_in) {
    if (e_in.system == hub::System::Xbox) { xbox_play(e_in); return; }   // Xbox Series: the repack's installer, then its launcher (xbox_game.cpp)
    if (launch_blocked("play_entry")) return;
    if (!hubui::launch_allowed(A.proc != nullptr, session_active())) {   // shell-H2: GameCube NetPlay / a 3DS room never set A.proc, so ask every session
        A.resume_key.clear();
        A.resume_state.clear();
        set_notice(hubui::launch_busy_reason(A.proc != nullptr));
        return;
    }
    hub::GameEntry hacked;   // ROM hack / translation (Plan 4 H3): launch the patched copy prepared in rom-cache\hacks
    if (is_hack(e_in)) {
        std::string patched;
        if (!hack_ensure_rom(e_in, &patched)) return;   // still preparing (shown, Play resumes) or failed (notice shown)
        hacked = e_in;
        hacked.path = patched;
    }
    const hub::GameEntry& e = is_hack(e_in) ? hacked : e_in;
    {   // first step: a busy cloud gate, a file that is gone (asked at once, before any cloud wait), or carry on (launch_guard_logic.h)
        const hubui::PlayFirstDecision first = hubui::play_first_step(A.cloud_gate.phase != CloudGate::Idle, rom_missing(e), A.cloud_gate.pass_key == e.key);
        if (first.step == hubui::PlayFirst::GateBusy) { set_notice("Checking cloud saves...", 4.0); return; }
        if (first.step == hubui::PlayFirst::AskMissing) {   // Locate / Rescan / Remove popup
            if (first.clear_pass) A.cloud_gate.pass_key.clear();   // the gate already ran for this Play: the next Play after Locate must run it again
            missing_rom_ask(e.key);
            return;
        }
    }
    if (cloud_gate_begin(e, [key = e.key]() {
            if (const hub::GameEntry* g = find_entry(key)) { A.sel_game = key; hub::GameEntry copy = *g; A.cloud_gate.pass_key = key; play_entry(copy); }
        })) return;
    if (A.job.running) {
        std::string key = e.key;
        A.after_job = [key]() { if (const hub::GameEntry* g = find_entry(key)) { A.sel_game = key; hub::GameEntry copy = *g; play_entry(copy); } };
        set_notice("Syncing your saves first, then starting " + e.title + "...", 10.0);
        return;
    }
    A.st.last_game = room_id(e);
    mark_dirty();
    hub::rom_cache_touch(e);   // LRU stamp for the unpacked copy (no-op for plain files)
    hub::rom_cache_pin(&e);    // and never trimmed while it runs (library-14)
    RunInfo ri = run_info_for(e, false);
    std::string sys = sys_short(e);
    if (is_kanto(e)) { kt_play(e); return; }
    if (is_native(e)) {
        std::string exe = smash_exe_path();
        std::string o2r = dir_of(exe) + "BattleShip.o2r";
        std::string rom = smash_rom_from_library();
        bool o2r_ok = file_exists(o2r);
        std::string md5 = (!o2r_ok && !rom.empty()) ? hubemu::md5_file(rom) : std::string();   // only the first run needs the ROM
        hubui::SmashPlay d = hubui::smash_play_decision(o2r_ok, !rom.empty(), md5);
        if (d == hubui::SmashPlay::NeedRom) { push_toast(hubui::smash_need_rom_text(), ui::WARN, 9.0); return; }
        if (d == hubui::SmashPlay::WarnMd5) push_toast(hubui::smash_md5_warn_text(md5), ui::WARN, 12.0);
        ri.o2r_prep = o2r;
        auto env = smash_env(exe);
        ri.result_file = hub::data_dir() + "smash_result.json";   // each finished VS match (Plan 4: local matches too, for party mode and brackets)
        { std::error_code ec; std::filesystem::remove(std::filesystem::u8path(ri.result_file), ec); }
        env.push_back({"SSB64_RESULT_FILE", ri.result_file});
        spawn(exe, "--from-hub --no-update-check", dir_of(exe), env, ri);   // RetroHub's updater is the only one
        return;
    }
    std::string battery = no_slash(hub::saves::battery_dir(sys, e.key));
    std::string states = no_slash(hub::saves::states_dir(sys, e.key));
    {   // Wave 3 R1: another PC's save is newer than this PC's resume point: ask once, here in the hub, before anything starts
        bool blocked = false;
        if (e.system == hub::System::GB || e.system == hub::System::GBC || e.system == hub::System::GBA) {
            const RealBootPlan p = real_boot_plan(e);
            blocked = p.use && hub::realboot::drops_resume(e.system);
        }
        if (resume_choice_gate(e, blocked)) return;
    }
    switch (e.system) {
        case hub::System::N64: {
            std::string args = hubui::n64_base_args(e.path, e.catalog_id, battery, e.title) + controls_arg("n64", e.key);
            args += hubui::n64_extra_args(gs_values_for(e));
            if (hubui::n64_wants_result_file(e.catalog_id)) {   // Smash Remix / Smash 64 ROM: VS results for rivals, party mode and brackets
                ri.result_file = hub::data_dir() + "n64_result.json";
                { std::error_code ec; std::filesystem::remove(std::filesystem::u8path(ri.result_file), ec); }
                args += " --result-file " + quote(ri.result_file);
            }
            args += cheats_launch_args(e, false, true, nullptr);
            const size_t pre_tp = args.size();
            args += transferpak_launch_args(e);   // Wave 3 X1: Game Boy cartridge in the Transfer Pak (offline)
            const bool tp_on = args.size() > pre_tp;   // a state would restore the cartridge's save too: no resume then
            args += qm_args(ri, e, true);
            args += resume_arg(e, battery, states, tp_on);   // Wave 3 R1: n64run --resume loads <state-dir>/auto.state (offline only)
            args = hubui::ensure_state_dir_for_resume(args, states);
#if RH_WIN
            const std::string m64_lib = "mupen64plus.dll";
#else
            const std::string m64_lib = "libmupen64plus.dylib";
#endif
            if (!file_exists(hub::exe_dir() + "emu" + plat::kSep + m64_lib)) {
                std::string emu = find_upward(std::string("deps") + plat::kSep + "emu" + plat::kSep + m64_lib);
                if (!emu.empty()) args += " --emu-dir " + quote(no_slash(dir_of(emu)));
            }
            spawn(n64run_path(), args, hub::exe_dir(), {}, ri);
            break;
        }
        case hub::System::GBA:
        case hub::System::GB:
        case hub::System::GBC: {
            std::string core = find_core(hubui::retro_core_name(e.system, A.st.gb_core));
            if (core.empty()) { set_notice("Emulator core for " + std::string(hub::console_name(e)) + " not found (cores folder)."); return; }
            const RealBootPlan rb_plan = real_boot_plan(e);
            const bool rb_drops = rb_plan.use && hub::realboot::drops_resume(e.system);   // a real startup replaces the resume
            std::string args = hubui::retro_base_args(core, e.path, sys, battery, states, resume_arg(e, battery, states, rb_drops), e.title, e.save_stem) + controls_arg("retro", e.key);
            args += hubui::retro_extra_args(e.system, gs_values_for(e));
            {   // the console's own startup (boot ROM / BIOS of the player); a resumed state would skip it
                bool dr = false;
                std::string rb = real_boot_retro_args(e, real_boot_plan(e), &dr);
                if (dr) args = hubui::erase_resume_arg(args);
                args += rb;
            }
            args += cheats_launch_args(e, false, true, nullptr);
            args += qm_args(ri, e, false);
            spawn(hub::exe_dir() + kRetrorunExe, args, hub::exe_dir(), {}, ri);
            break;
        }
        case hub::System::NES:
        case hub::System::SNES: {   // Nestopia UE (NES) / Snes9x (SNES) through retrorun; battery .srm in the vault, auto-resume state like GBA
            std::string core = find_core(hubui::retro_core_name(e.system, A.st.gb_core));
            if (core.empty()) { set_notice("Emulator core for " + std::string(hub::console_name(e)) + " not found (cores folder)."); return; }
            std::string args = hubui::retro_base_args(core, e.path, sys, battery, states, resume_arg(e, battery, states, false), e.title, e.save_stem) + controls_arg(sys, e.key);
            args += hubui::retro_extra_args(e.system, gs_values_for(e));
            args += " --max-local " + std::to_string(hubcaps::runner_local_seats(e.system, hub::find_game(e.catalog_id)));   // seats of this game: retrorun never boots an adapter for a 1-2 player game
            args += cheats_launch_args(e, false, true, nullptr);
            args += qm_args(ri, e, false);
            spawn(hub::exe_dir() + kRetrorunExe, args, hub::exe_dir(), {}, ri);
            break;
        }
        case hub::System::NDS: {   // melonDS DS core; no --resume (a stale auto state could overwrite a save synced from another PC)
            std::string core = find_core(hubui::retro_core_name(hub::System::NDS, A.st.gb_core));
            if (core.empty()) { set_notice("Emulator core for Nintendo DS not found (cores folder)."); return; }
            std::string args = hubui::retro_base_args(core, e.path, "nds", battery, states, "", e.title, e.save_stem) + controls_arg("retro", e.key);
            args += hubui::retro_extra_args(e.system, gs_values_for(e));
            args += real_boot_retro_args(e, real_boot_plan(e), nullptr);   // DS menu through the player's BIOS + firmware
            args += cheats_launch_args(e, false, true, nullptr);
            args += palpark_launch_args(e);   // Wave 3 X3: GBA game in Slot-2 (offline)
            args += qm_args(ri, e, false);
            spawn(hub::exe_dir() + kRetrorunExe, args, hub::exe_dir(), {}, ri);
            break;
        }
        case hub::System::PS1:   // Beetle PSX through retrorun; no --resume (the memory card is the save)
            ps1_play(e, ri, battery, states);
            break;
        case hub::System::GC:
        case hub::System::Wii:
        case hub::System::PS2:
        case hub::System::PSP:
        case hub::System::Switch:
        case hub::System::N3DS:
        case hub::System::WiiU:
            launch_external(e, ri, battery);
            break;
        default: set_notice("Unsupported system."); break;
    }
}

