#pragma once
#include "controls.h"
/* External emulators for Nintendo 3DS (Azahar) and Wii U (Cemu): locate / download-on-demand,
 * portable user dirs inside RetroHub's data dir, config pre-writing, launch arguments, and the
 * save-vault round trip. UI-free (main.cpp draws the modal and spawns the process).
 * See docs/EMULATORS.md. */

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "library.h"
#include "game_settings.h"
#include "emu_saves.h"

namespace hubemu {

#if !defined(_WIN32)
/* macOS stand-ins for the Windows error codes of InstallTestHooks::write_fault (the same plain-English cases in emulators.cpp's disk_problem_plain). */
constexpr unsigned long ERROR_DISK_FULL = 28 /* ENOSPC */, ERROR_HANDLE_DISK_FULL = 0xFFFF0001ul, ERROR_SHARING_VIOLATION = 16 /* EBUSY */,
                        ERROR_LOCK_VIOLATION = 0xFFFF0002ul, ERROR_ACCESS_DENIED = 13 /* EACCES */;
#endif

enum class Kind { Azahar, Cemu, Dolphin, Pcsx2, Lrps2, Ppsspp, Lichii, Fritchii };   // Ppsspp: PlayStation Portable (ppsspp.h); Lichii: Switch / Switch 2 (lichii.h); Fritchii: Frizti's Ocarina-of-Time fork of Lichii (same exe name, folder layout, config and save layout; opt-in via switch.runner, nx_runner.h)
//   // Pcsx2: PlayStation 2 (pcsx2.h); Lrps2: the libretro PS2 core for online rooms (a DLL for retrorun, not an exe)

const char* name(Kind k);                 // "Azahar" / "Cemu" / "Dolphin"
/* The two Switch emulators (Lichii and its fork Fritchii) share all their code: install, upgrade, config, keys, saves. */
inline bool is_nx(Kind k) { return k == Kind::Lichii || k == Kind::Fritchii; }
/* True while the Release for this kind still holds placeholder values (sha256 all zeros: no real pin yet). Installing it is refused with a plain message. */
bool release_is_placeholder(Kind k);
/* Fritchii only: the first `update-*` / `.update-*` entry its own updater left in the install folder ("" = none; always "" for other kinds). See emulators.cpp. */
std::string update_leftovers(Kind k, const std::string& install_dir);
Kind kind_for(hub::System s);             // N3DS -> Azahar, WiiU -> Cemu, GC -> Dolphin, PS2 -> Pcsx2
/* Pinned release: version, archive URL, exact size and SHA-256 (checked after the download). */
struct Release {
    const char* version;
    const wchar_t* host;
    const wchar_t* path;
    uint64_t size;
    const char* sha256;       // lowercase hex of the archive
    const wchar_t* exe;       // file that must exist after extraction
    const char* license;
};
const Release& release(Kind k);
/* macOS: Cemu is an x86_64-only build and needs Rosetta 2 on Apple Silicon. rosetta_present() is true on Windows, on an Intel Mac and when Rosetta is installed;
 * cemu_rosetta_ok() fills *msg with a plain "install Rosetta (softwareupdate --install-rosetta)" sentence when it is not. RetroHub never installs Rosetta itself.
 * install_core refuses Cemu with that message, and the launch path should call it before starting Cemu. */
bool rosetta_present();
bool cemu_rosetta_ok(std::string* msg);
/* macOS: how a managed install is pointed at RetroHub's own data folder instead of the player's own emulator folder (the .app bundle is signed: nothing is ever written
 * inside it). The launcher adds `args` after the program, sets `env` and starts the child in `cwd` ("" = leave it). Empty on Windows (portable files beside the exe do it).
 *  Dolphin  : env DOLPHIN_EMU_USERPATH=<install>/User              (the variable is in the Dolphin 2509 binary's strings)
 *  PCSX2    : args -datapath <install>                              (the option's help text is in the 2.8.2 binary's strings)
 *  Azahar   : cwd = <install>, whose `user` folder is its portable data folder   (strings: "user", and the ~/Library/Application Support/Azahar fallback; the cwd rule is unverified)
 *  Lichii / Fritchii : cwd = <install>, same `user` rule             (strings: "user" + XDG fallback; unverified, see lichii_user_dir)
 *  PPSSPP   : env XDG_CONFIG_HOME=<install>/config                 (its SDL rule; NOT confirmed for the macOS build, see ppsspp_system_dir)
 *  Cemu     : nothing (no verified switch: it keeps using its own per-user folder, see docs/EMULATORS.md) */
struct MacLaunchExtra {
    std::string cwd;
    std::vector<std::string> args;
    std::vector<std::pair<std::string, std::string>> env;
};
MacLaunchExtra mac_launch_extra(Kind k, const std::string& install_dir);

struct Install {
    std::string exe;          // full path, "" when not installed
    std::string dir;          // folder holding the exe
    bool managed = false;     // RetroHub's own download (portable, inside its data dir)
    std::string how;          // human text for Settings: "RetroHub download", "existing install (game folder)", ...
    bool outdated = false;    // a complete RetroHub download of an older pin (marker sha256 differs) that install_blocking / Installer upgrades in place; it still runs as is
};

/* <data dir>\emulators\ */
std::string managed_root();
/* RetroHub-managed install dir for the emulator: <root>\azahar or <root>\cemu. */
std::string managed_dir(Kind k, const std::string& root = managed_root());
/* Locate an install. Cemu: the configured path, else an existing install near the game file or in the usual
 * places (never modified), else RetroHub's own download. Azahar: RetroHub's own download only. */
Install find(Kind k, const std::string& configured_exe, const std::string& game_path,
             const std::string& root = managed_root());

/* ---- download + install (one background job at a time) ----
 * A managed install whose marker (retrohub-install.txt, written last) names another sha256 than the pin is "outdated" (Install::outdated). The same job
 * UPGRADES it (kinds with a data folder to keep: today Lichii, whose `user\` holds keys, firmware, saves, config and shader caches, see preserved_names in
 * emulators.cpp): download + size + sha256 + unpack into a staging folder first, refuse while the emulator runs from that folder, then swap the program
 * files with every step undoable (journal retrohub-upgrade.txt, old files parked in _old), the new marker last. Any failure leaves the old build installed
 * and working; the data folder is never touched. An interrupted swap is rolled back / finished by the next install job or recover_interrupted(). */
struct Installer {
    enum State { Idle, Asking, Working, Failed } state = Idle;
    Kind kind = Kind::Azahar;
    std::string game_key;                 // the game to start once installed
    std::atomic<bool> done{false}, ok{false};
    std::atomic<uint64_t> got{0}, total{0};
    std::atomic<int> phase{0};            // 0 download, 1 verify, 2 unpack, 3 install
    std::string error;
    std::mutex mu;
    std::thread th;
    std::string root;                     // managed root used by the job
    bool updating = false;                // the job upgrades an outdated install (UI wording "Updating"); set by the caller before Asking, and by start()
    ~Installer();
    void start(Kind k, const std::string& managed_root_dir);   // begins the job (state -> Working)
    /* UI thread, each frame: when the job ended, join it and return true exactly once; ok tells the result. */
    bool poll(bool* success);
};
/* Finish or roll back an upgrade that a crash cut short (see above). Cheap when there is nothing to do. Never call while an install job runs. */
void recover_interrupted(Kind k, const std::string& root = managed_root());
/* One conservative leftover pass over the managed root (call once at startup, off the UI thread: cleanup_leftovers_async). Removes `_downloads\*` files older than
 * a day, and an `_old` / `_extract` folder of any install that has no upgrade journal beside it and is not fresh. Never follows a reparse point, never touches a
 * `user` folder, and does nothing while an install job runs. Returns the number of items removed. */
int cleanup_leftovers(const std::string& root = managed_root());   // refuses any root but <data dir>\emulators (or the test root below)
void cleanup_leftovers_async(const std::string& root = managed_root());   // joinable background pass, one at a time
void cleanup_leftovers_stop();                                              // cancel + join it (also done by ~Installer)
void set_cleanup_test_root(const std::string& root);                        // console tests only: one extra root the pass accepts ("" = none)
/* Test seam (console tests only; nullptr clears): replaces release(kind), the HTTPS download and the "is it running" check, so installs and upgrades run
 * from a local archive with no network and no process. */
struct InstallTestHooks {
    Kind kind = Kind::Lichii;
    const Release* release = nullptr;
    std::function<bool(const Release& rel, const std::string& out_file, std::string* err)> fetch;   // write the archive to out_file
    std::function<bool(const std::string& exe)> running;
    /* The download transport (used only when `fetch` is empty): answers each GET (offset > 0 = the client sent `Range: bytes=<offset>-`) with a canned reply, so
     * the real resume / retry / verify code runs with no network. Return false = the server could not be reached. */
    struct HttpReply {
        int status = 200;              // 200 (whole file), 206 (a range), 416, 404 ...
        uint64_t range_start = 0;      // 206: the first byte of the body as the server states it (Content-Range)
        uint64_t range_total = 0;      // 206: the whole file's size as the server states it
        std::string body;
        bool drop_after_body = false;  // the connection breaks once the body has been delivered
    };
    std::function<bool(const Release& rel, uint64_t offset, HttpReply* out)> serve;
    std::function<unsigned long(uint64_t file_pos)> write_fault;           // a Windows error code (0 = fine) the write at that file position fails with
    std::function<bool(const std::string& dir, uint64_t* free_bytes)> free_space;   // replaces the free-space query of the download folder
    int rosetta = -1;   // macOS (Apple Silicon): -1 = ask the system, 0 = pretend Rosetta 2 is missing, 1 = pretend it is installed
};
void set_install_test_hooks(const InstallTestHooks* h);
/* Same job, synchronously (console test): returns false and fills err on failure. */
bool install_blocking(Kind k, const std::string& root, std::string* err,
                      const std::function<void(int phase, uint64_t got, uint64_t total)>& progress);
std::string sha256_file(const std::string& path);   // lowercase hex, "" on error
std::string md5_file(const std::string& path);      // lowercase hex, "" on error (Smash ROM identity)

/* ---- config pre-writing (merged into what is already there) ---- */
/* Azahar: creates <dir>\user (portable marker) and writes qt-config.ini defaults once: no first-run prompts,
 * no update check, controller 1 (any SDL game controller, so the first XInput pad) mapped by position. */
/* Pad choice (follows the RetroHub port order): AzPad = guid + the n-th pad with that guid; empty guid = any pad. */
struct PadDesc { std::string name, guid, key; bool xinput = false; int player = -1; };   // key = guid[#serial]; player = SDL player index (an XInput pad's user slot), -1 = unknown
/* The XInput user slot (0-3) each pad of `pads` sits on, -1 for a non-XInput pad. Taken from the pad's SDL player index when that is a free
 * slot 0-3; pads without one get the lowest free slot in list order (so a list with no indices numbers the XInput pads 0, 1, 2 ...). Cemu's
 * XInput API, Dolphin's XInput/<n>/Gamepad and PPSSPP's device 20+n are all addressed by this slot, NOT by the pad's rank among the XInput pads. */
std::vector<int> xinput_slots(const std::vector<PadDesc>& pads);
/* Players when the user stored no port order: the XInput pads first in slot order (player 1 = XInput slot 0 for an Xbox + DualSense/8BitDo user,
 * whichever SDL lists first), then the other pads in SDL order. */
std::vector<PadDesc> default_player_order(const std::vector<PadDesc>& sdl_order);
struct AzPad { std::string guid; int port = 0; };
bool azahar_pad_select(const std::vector<PadDesc>& by_port, const std::vector<PadDesc>& by_sdl, AzPad* out);
std::string azahar_config_patch(const std::string& qt_config_ini, const hubctl::Profile& profile, const AzPad& pad);
void prepare_azahar(const std::string& install_dir, const hubctl::Profile& profile, const AzPad& pad);
void prepare_azahar(const std::string& install_dir);   // profile = the stored 3ds profile
void prepare_azahar(const std::string& install_dir, const hubctl::Profile& profile);
std::string azahar_config_patch(const std::string& qt_config_ini, const hubctl::Profile& profile);
std::string azahar_config_patch(const std::string& qt_config_ini);   // pure: the text transform
std::string azahar_pin_language(const std::string& qt_config_ini);   // pure: [Paths] language = en (every launch, RetroHub's own Azahar)
/* Cemu (RetroHub's own download only): <dir>\portable, settings.xml (skips the Getting Started dialog, no update
 * check), controllerProfiles\controller0.xml = Wii U GamePad on XInput pad 0. An existing install is never touched. */
void prepare_cemu_managed(const std::string& install_dir);   // profile = the stored wiiu profile
void prepare_cemu_managed(const std::string& install_dir, const hubctl::Profile& profile);
/* Wii U players in RetroHub port order: xinput[i] = the XInput slot of player i+1 (empty = player 1 on slot 0). Player 1 gets the
 * GamePad profile (controller0.xml), players 2-4 Pro Controllers (controller1-3.xml). p1_pro: player 1 is a Pro Controller too
 * (cemu_player1: games such as Twilight Princess HD whose menus otherwise sit on the GamePad's touch screen). */
struct CemuPads { std::vector<int> xinput; std::vector<std::string> sdl; std::vector<int> dsu; bool p1_pro = false; };   // dsu[i] >= 0 = player i is DSU slot dsu[i] (remote Wii U play; Cemu "DSUController" at 127.0.0.1:26760)   // sdl[i] non-empty = player i is an SDL pad (xinput[i] = -1)
/* Games that play better with a Pro Controller as player 1 (Twilight Princess HD: its item and map screens are touch menus on the GamePad).
 * Matched by the title id (`title_id`: from the key, or read from the .wua by wiiu_title_id_for), by the disc serial (.wud/.wux keys carry
 * no title id: "AZAE" / "AZAP" / "AZAJ") or by the catalog id ("tphd"). */
bool cemu_prefers_pro(const hub::GameEntry& e, uint64_t title_id);
/* Cemu's player 1 for a launch of this game. Unmanaged = RetroHub leaves Cemu's controller profiles alone (the user's own Cemu with "Let RetroHub
 * manage Wii U controls" off); otherwise the game's "Player 1 controller" setting (wiiu.p1_controller): "pro" / "gamepad" as chosen, "auto" (the
 * default) = Pro for cemu_prefers_pro, the GamePad for every other game. `managed_install`: RetroHub's own Cemu download (always managed),
 * which is also what plays when no Cemu is installed yet. The launch (launch_external) and the game page both decide through this. */
enum class CemuP1 { Unmanaged, GamePad, Pro };
CemuP1 cemu_player1(const hub::GameEntry& e, uint64_t title_id, bool managed_install, bool manage_controls, const hub::gs::Values& resolved);
/* The game page's line about it: the GamePad-screen hint, or what a Pro Controller player 1 means for this game. */
std::string cemu_player1_hint(CemuP1 p, const hub::GameEntry& e, uint64_t title_id);
/* The game's Wii U title id: from the key ("wiiu:000500001019e500"), else read from the .wua at `launch_path` (archives, file-name keys); 0 for .wud/.wux. */
uint64_t wiiu_title_id_for(const hub::GameEntry& e, const std::string& launch_path);
/* Like cemu_pads_with but non-XInput pads become Cemu "SDLController" players. uuid = "<index>_<SDL GUID>" (index among same-GUID pads
 * in `all_pads`, SDL order). */
CemuPads cemu_pads_with_sdl(const std::vector<PadDesc>& by_port, const std::vector<PadDesc>& all_pads);
std::string cemu_sdl_uuid(const std::string& guid, int same_guid_index);
std::string cemu_gamepad_profile_xml_sdl(const hubctl::Profile& profile, const std::string& sdl_uuid);
std::string cemu_pro_profile_xml_sdl(const hubctl::Profile& profile, const std::string& sdl_uuid, int player);
/* A user's own Cemu: data folder (portable\ / beside settings.xml / %APPDATA%\Cemu), one-time backup of controllerProfiles to
 * controllerProfiles.retrohub-backup, write RetroHub's controller0-3.xml only when `manage`, and restore the backup. */
std::string cemu_user_data_dir(const std::string& exe_dir, const std::string& appdata);
bool cemu_backup_controls(const std::string& user_data);
void prepare_cemu_own(const std::string& user_data, const hubctl::Profile& profile, const CemuPads& pads, bool manage);
bool cemu_restore_controls(const std::string& user_data);
/* Remote play: player 1 = the host's own pad (`local`, XInput rank 0 / SDL as in cemu_pads_with_sdl, or XInput 0), players 2..1+remote = DSU slots 0..remote-1. */
CemuPads cemu_pads_with_dsu(const CemuPads& local, int remote_players);
std::string cemu_pro_profile_xml_dsu(const hubctl::Profile& profile, int dsu_slot, int player);
CemuPads cemu_pads_with(const std::vector<PadDesc>& by_port);   // non-XInput pads are skipped
void prepare_cemu_managed(const std::string& install_dir, const hubctl::Profile& profile, const CemuPads& pads);
std::string cemu_gamepad_profile_xml(const hubctl::Profile& profile, int xinput_idx);
std::string cemu_pro_profile_xml(const hubctl::Profile& profile, int xinput_idx, int player);   // player 1..3 (0-based index)
std::string cemu_gamepad_profile_xml(const hubctl::Profile& profile);
std::string cemu_default_settings_xml();
std::string cemu_gamepad_profile_xml();

/* Dolphin (GameCube), RetroHub's own portable download: <dir>\portable.txt, User\Config\{Dolphin,GFX,GCPadNew}.ini.
 * `pads` = which XInput slots (0-3) hold a connected controller; adapter = a GameCube adapter (WUP-028) is plugged in.
 * Defaults (Dolphin.ini, GFX.ini, GCPadNew.ini) are written once behind a marker; every launch only updates SlotA/B and SIDevice0-3. */
struct DolphinPads {
    bool xinput[4] = {false, false, false, false};
    bool adapter = false;
    std::string dev[4];   // device when the pad on that port is not XInput/<port>/Gamepad: "SDL/0/<name>" (DualSense, Switch Pro, 8BitDo ...)
};
/* RetroHub port order -> devices: non-XInput pads become SDL devices, XInput pads are numbered among the XInput pads. */
DolphinPads dolphin_pads_with(DolphinPads base, const std::vector<PadDesc>& by_port, const std::vector<PadDesc>& by_sdl);
std::string dolphin_key_name(const std::string& key);   // profile key name -> Dolphin DInput keyboard name ("" = none)
DolphinPads detect_dolphin_pads();                        // XInputGetState x4 + USB 057E:0337
std::string dolphin_ini_defaults(const std::string& ini);                               // pure: written once
std::string dolphin_dsu_ini(const std::string& ini);   // pure: DSUClient.ini with the hub's speed-pad DSU server (Enabled = True, Entries)
std::string dolphin_hotkeys_ini(const std::string& ini);   // pure: Hotkeys.ini with the emulation-speed hotkeys (Ctrl+Shift+F13 / F14), every launch
std::string dolphin_ini_ports(const std::string& ini, const DolphinPads& p);          // pure: every launch
std::string dolphin_dolphin_ini_patch(const std::string& ini, const DolphinPads& p);   // pure
std::string dolphin_gfx_ini_patch(const std::string& ini);                              // pure
std::string dolphin_pad_ini(const std::string& existing, const DolphinPads& p);         // pure: GCPad1..4
void prepare_dolphin(const std::string& install_dir, const DolphinPads& pads);   // profile = the stored gc profile
void prepare_dolphin(const std::string& install_dir, const DolphinPads& pads, const hubctl::Profile& profile);
std::string dolphin_pad_ini(const std::string& existing, const DolphinPads& p, const hubctl::Profile& profile);
/* Tidy up after older RetroHub builds (see docs/DOLPHIN.md): saves stay where they are, nothing user-made is deleted. */
void dolphin_migrate_old(const std::string& data_dir, const std::string& exe_dir, const std::string& install_dir);
std::string dolphin_args(const std::string& game_path, bool fullscreen, const std::string& gci_dir, int volume = -1);   // volume 0-100 -> -C Dolphin.DSP.Volume (-1: leave the ini value)
/* Where the emulator keeps this game's memory card folder (copied from / to the vault around a session). */
std::string dolphin_card_root(const std::string& install_dir, const std::string& game_key);
/* Wii controllers: which layout a game plays as, and the WiimoteNew.ini that maps the pad to it.
 * "auto" (wii.controller) picks per game: Mario Kart Wii / Brawl ... play as a Classic Controller, 2D platformers as a Sideways Remote,
 * the rest as Remote + Nunchuk. GameCube hands the port to prepare_dolphin's GameCube bindings instead (SIDevice = standard pad). */
enum class WiiCtrl { Nunchuk, Sideways, Classic, GameCube };
WiiCtrl wii_prefers_controller(const hub::GameEntry& e);
WiiCtrl wii_controller_for(const hub::GameEntry& e, const hub::gs::Values& resolved);
std::string wii_controller_hint(WiiCtrl mode, const hub::GameEntry& e);
/* WiimoteNew.ini (Wiimote1..4): the Wiimote mapping of the "wii" profile for one mode (pure). */
std::string dolphin_wiimote_ini(const std::string& existing, const DolphinPads& p, const hubctl::Profile& profile, WiiCtrl mode);
/* A Wii launch of a managed Dolphin: the GameCube setup (GCPadNew.ini, slots, defaults), plus WiimoteNew.ini, WiiSDCard and the SI devices. */
void prepare_dolphin_wii(const std::string& install_dir, const DolphinPads& pads, const hubctl::Profile& wii_profile, const hubctl::Profile& gc_profile, WiiCtrl mode);
std::string dolphin_wii_args(const std::string& game_path, bool fullscreen, bool widescreen_16_9, int volume = -1);
std::string dolphin_wii_nand_root(const std::string& install_dir);

/* ---- per-game settings (game_settings.h): pure patchers + one writer called before launch ---- */
std::string dolphin_gfx_apply(const std::string& gfx_ini, const hub::gs::Values& v, bool is_wii = false);        // InternalResolution, wideScreenHack
std::string azahar_config_apply(const std::string& qt_config, const hub::gs::Values& v);    // resolution_factor, layout_option
std::string cemu_settings_apply(const std::string& settings_xml, const hub::gs::Values& v); // graphic packs on/off (reversible)
void apply_game_settings(Kind k, const std::string& install_dir, const hub::gs::Values& resolved, hub::System sys = hub::System::Unknown);   // Cemu: RetroHub's own portable download only

/* ---- Wii U: the user's OWN Cemu (portable\ / beside settings.xml / %APPDATA%\Cemu). Everything RetroHub changes is recorded in
 * <user data> retrohub-cemu-state.txt and put back after the session (or at the next launch after a crash). settings.xml is backed up
 * once to settings.xml.retrohub-backup. Only these are touched: <fullscreen> (made to agree with the -f flag) and, when the game's
 * "Graphic packs" setting is off, the <GraphicPack> list (saved in the state file, restored afterwards). ---- */
struct CemuOwnState {
    bool fs_touched = false;  std::string fs_orig, fs_written;   // fs_orig "" = the tag was absent
    bool gp_stripped = false; std::string gp_block;               // the user's <GraphicPack>...</GraphicPack> text
    std::string gp_displaced;                                    // managed Cemu: a parked block a newer list replaced (the caller keeps it in a dated file)
};
std::string cemu_fullscreen_apply(const std::string& settings_xml, bool fullscreen);     // sets <fullscreen> (adds it when missing)
std::string cemu_fullscreen_value(const std::string& settings_xml);                      // "true" / "false" / ""
std::string cemu_own_settings_apply(const std::string& settings_xml, const hub::gs::Values& v, CemuOwnState* st);
std::string cemu_own_settings_revert(const std::string& settings_xml, const CemuOwnState& st);
std::string cemu_own_state_text(const CemuOwnState& st);
bool cemu_own_state_parse(const std::string& text, CemuOwnState* st);
bool prepare_cemu_own_settings(const std::string& user_data, const hub::gs::Values& v);   // revert leftovers, back up once, apply, record
bool revert_cemu_own_settings(const std::string& user_data);                              // false when there was nothing to revert
/* Managed Cemu graphic packs off/on without losing the selection (see emulators.cpp). `in` is the settings.xml text, `st` the parked block. */
std::string cemu_managed_gp_apply(const std::string& settings_xml, bool packs_on, CemuOwnState* st);
bool cemu_gp_state_parse(const std::string& text, CemuOwnState* st);   // false for an incomplete / truncated state file
bool apply_cemu_managed_settings(const std::string& portable_dir, const hub::gs::Values& v);   // settings.xml + retrohub-cemu-gp-state.txt beside it
/* Per-game Cemu profile (gameProfiles\<title id>.ini in the user data dir; Cemu layers it over its shipped gameProfiles\default\).
 * Only keys the game's RetroHub settings set are written (wiiu.cpu_mode); the previous file is kept as <file>.retrohub-orig
 * (or a ".retrohub-new" marker when there was none) and restored after the session. */
std::string cemu_profile_apply(const std::string& ini, const hub::gs::Values& v);
/* True for Wii U titles that RetroHub runs on Cemu's OpenGL backend (Vulkan resets the GPU driver on them). */
bool cemu_needs_opengl(uint64_t tid);
bool apply_cemu_game_profile(const std::string& user_data, uint64_t title_id, const hub::gs::Values& v);
bool revert_cemu_game_profile(const std::string& user_data, uint64_t title_id);
/* What the profile files say today: "CPU mode: Singlecore-Recompiler (Cemu default profile) ..." for the game's details page. */
std::string cemu_profile_summary(const std::string& exe_dir, const std::string& user_data, uint64_t title_id);
/* Cemu 2.6 default hotkey "toggle pad screen" = Ctrl+Tab. RetroHub sends it when View (Back) + Right bumper are held. */
std::vector<int> cemu_toggle_gamepad_keys();                // virtual-key codes, modifier first
bool cemu_toggle_combo(unsigned xinput_buttons);            // XINPUT_GAMEPAD_BACK + RIGHT_SHOULDER

/* ---- launch ---- */
std::string azahar_args(const std::string& game_path, bool fullscreen, const std::string& extra = "");   // extra: e.g. -m "nick@127.0.0.1:port"   // after the exe path
std::string cemu_args(const std::string& game_path, bool fullscreen);   // -g <game> [-f]; windowed = settings.xml fullscreen=false (see cemu_fullscreen_apply)

/* ---- saves: emulator folder <-> vault ---- */
struct SaveSession {
    bool active = false;
    std::string emu_root;                 // folder the relative save paths hang off
    std::string battery;                  // vault battery dir of the game
    std::string backup_dir;               // overwritten files are kept here
    std::vector<std::string> rels;        // relative save folders (forward slashes)
    std::vector<std::string> vault_rels;  // vault-side relative folder of rels[i] when it differs (Switch: no user uuid); empty = same as rels
    bool wiiu_unknown_title = false;      // wud/wux: find the save folder by what changed during the session
    std::string wiiu_save_parent;         // <mlc>\usr\save\00050000
    int64_t started_unix = 0;
    bool own_install = false;             // the user's own Cemu: the newest save wins, but their copy is snapshotted (save-backups) before it is replaced
    std::string snapshot_emu;             // name used in that snapshot folder ("<stamp>-before-cemu-launch")
    std::string summary;                  // for a log/toast after end_session
    std::string error;                    // first failure of begin/end_session ("" = all fine)
    std::string manifest_path;            // <vault>\.sync\emu-<key>.json: what both sides agreed on last time
    std::string psp_disc_id;              // PSP: SAVEDATA folders starting with this id ("ULUS10041") belong to the game; new ones made in the session are picked up at the end
};
/* A vault battery folder a save session may use: an absolute path ("C:\..", "C:/..", "\\server\share\.."); "", relative, "\vault" and
 * drive-relative "C:foo" paths are refused (everything would hang off the current folder). Trailing separators are ignored. Pure. */
bool vault_battery_ok(const std::string& battery);
/* Before launch: vault -> emulator (newest wins; see sync_tree_newest). A refused vault path (vault_battery_ok) gives an inactive session
 * with an error: nothing is copied either way. */
SaveSession begin_session(const hub::GameEntry& e, const Install& inst, const std::string& vault_battery_dir,
                          const std::string& vault_root, uint64_t title_id_override = 0,   // override: Wii U title id read from an unpacked .wua
                          const char* manifest_suffix = "");   // "-fritchii": a second emulator sharing the vault folder keeps its OWN "last agreed" manifest (a shared one would let a stale copy win)
/* The Switch save folders of one install, as begin_session maps them: rels[i] is relative to <install>\user, vault_rels[i] relative to the vault battery dir. */
struct NxSaveMap { std::string user_root; std::vector<std::string> rels, vault_rels; std::string error; };
/* create_profile: write profiles.dat when missing (the install about to run); false = a read-only look at another install. force_account: always list the nand/user/save/account folder too. */
NxSaveMap nx_save_map(const std::string& install_dir, uint64_t title_id, const std::string& vault_battery_dir, bool create_profile, bool force_account = false);
/* <vault>\.sync\emu-<system>-<game><suffix>.json for a vault battery dir (what begin_session uses). */
std::string emu_manifest_path(const std::string& vault_battery_dir, const char* suffix = "");
/* The vault -> emulator step of begin_session (newest wins), for a session whose fields the caller filled in (s.active, emu_root, battery,
 * backup_dir, rels, vault_rels, manifest_path); sets s.summary and s.error. */
void sync_vault_to_emulator(SaveSession& s);
/* After exit: emulator -> vault. */
void end_session(SaveSession& s);

/* PCSX2 memory card folder (relative to the install dir) for a game: synced with <vault>\ps2\<game>attery around a session. */
std::string pcsx2_card_dir_rel(const std::string& game_key);   // "memcards/RetroHub/<key>"
std::string pcsx2_safe_key(const std::string& game_key);

/* True when a process with this exe's file name is already running (a new launch would hand over to it). */
bool is_running(const std::string& exe);

/* "3ds:0004000000055d00" / "wiiu:000500001019e500" -> title id (0 if the key carries none). */
uint64_t title_id_from_key(const std::string& key);
/* Title id (base game) read from a .wua file, 0 when the file has no readable ZArchive footer or is another container. */
uint64_t wiiu_title_id_of_file(const std::string& path);
hub::FsProbe wiiu_probe();   // real file system, for hub::cemu_dirs_for / wiiu_keys_check / wiiu_installed_addons

} // namespace hubemu
