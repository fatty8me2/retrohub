#pragma once
/* GamePack: a friend's greyed-out game can be installed from the shared Google Drive folder (GamePack1, public
 * link). The game's files are downloaded into RetroHub's managed games folder (<data dir>\gamepack\<console>\<title>)
 * and that folder joins the library. UI-free: friend_games_ui.cpp draws the button + progress dialog. */

#include "friend_games.h"
#include "library.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace hubgp {

/* The shared Drive folder (public, anyone with the link). */
const char* root_folder();

/* The Drive folder id for a system short code ("" = that console is not in the pack). */
const char* sys_folder(const std::string& sys_short);

/* One entry in a Drive folder listing. */
struct Entry { std::string id, name; bool is_folder = false; };

/* Pure: decode HTML entities (&amp; &lt; &gt; &quot; &apos; &#NNN; &#xHH;). */
std::string decode_entities(const std::string& s);

/* Pure: parse the embeddedfolderview HTML of a Drive folder into entries (order preserved). */
std::vector<Entry> parse_folder_html(const std::string& html);

/* Pure: the key a friend's game title and a pack folder name are matched on: norm_title plus "version"/"edition"
 * dropped and e-acute folded, so "Pokemon Platinum" matches the folder "Pokemon - Platinum Version (USA)". */
std::string pack_key(const std::string& title);

/* Pure: index of the pack entry key in `keys` that a friend's game key `want` names: an exact key first, else the one loose
 * match (same words in any order, or one side's words inside the other's with no extra number but 64). -1 when none, or when
 * two different entries match loosely (never guess between them). */
/* Rescan asks for the shared packs to be checked again now (community list refetched, index rebuilt) instead of waiting
 * for the 10-minute refresh. take_recheck() returns true once per request (main thread). */
void request_recheck();
bool take_recheck();

int pack_pick(const std::vector<std::string>& keys, const std::string& want);

/* Pure: a title made safe for use as a folder name (Windows-illegal characters become spaces, runs collapsed). */
std::string safe_name(const std::string& t);

/* Pure: Drive folder ids from pasted text - drive.google.com/drive/folders/<id>, /folder/<id> (old form),
 * embeddedfolderview?id=<id>, or bare ids. Order preserved, duplicates dropped. */
std::vector<std::string> parse_links(const std::string& text);

/* Pure: the stored pack_links string <-> a list of canonical folder ids. Reading accepts the old comma / space /
 * newline separated text (ids or full URLs); writing is space-separated ids. */
std::vector<std::string> links_split(const std::string& stored);
std::string links_join(const std::vector<std::string>& ids);
/* Add every folder id found in `pasted` to `stored` (links_add). Returns how many were new; *found (optional) = how many
 * valid ids the text held (0 = nothing usable). Result is re-canonicalised. */
int links_add(std::string* stored, const std::string& pasted, int* found = nullptr);
/* Remove one id; false when it was not there. */
bool links_remove(std::string* stored, const std::string& id);
/* Pure: a short readable label for a folder id ("1abcDEFg...wxyz" for long ids). */
std::string link_label(const std::string& id);

/* Pure: the shared community pack list (data/packs.json on GitHub, fetched by every client so a link added there
 * is installable for everyone without per-user setup). Accepts {"packs":[{"id":"...","name":"..."}]} or a bare
 * array of ids / objects. Returns the valid, de-duplicated folder ids (bad ids dropped); false when not that JSON. */
bool parse_packs_json(const std::string& text, std::vector<std::string>* out);

/* Pure: the console short code a pack subfolder name means ("Wii u" -> wiiu, "GameCube" -> gc, "SNES" -> snes,
 * "PS2" -> ps2 ...), or "" when it names no console. */
std::string console_alias(const std::string& name);

/* Pure: true when `name` is a console short code usable as a pack subfolder (n64, gc, wiiu, 3ds, nds, gba, gbc, gb, ps1, switch). */
bool console_code(const std::string& name);

/* List a Drive folder. Returns false on network error (out is left empty). */
bool list_folder(const std::string& folder_id, std::vector<Entry>* out);

/* Pure: what a subfolder of a console folder holds. Game: one game's files (the usual "<Console>/<Game>/" layout).
 * Collection: a folder of many games that packs often bury them in ("ROMS", "Games", "N64", "Super Nintendo", "Nintendo",
 * "... ROMS MEGAPACK"); its games count as if they sat in the console folder. Skip: emulators, BIOS, tools, __MACOSX. */
enum class SubKind { Game, Collection, Skip };
SubKind sub_kind(const std::string& folder_name);

/* A console folder's games: its own entries plus the games inside collection subfolders, down to 3 levels (Skip folders
 * and collections past the limit dropped). `lister` lists one folder (list_folder in the app; a fake in tests). False when the console folder itself could not be listed. */
bool flatten_console(const std::string& folder_id, const std::function<bool(const std::string&, std::vector<Entry>*)>& lister, std::vector<Entry>* out);
bool list_console(const std::string& folder_id, std::vector<Entry>* out);

/* The game subfolder of `sys_short` whose name matches `title` (norm_title on both sides), in the built-in pack or
 * in one of `roots` (extra shared folders with the same layout: a subfolder per console). "" when absent. */
std::string match_game(const std::string& sys_short, const std::string& title, const std::vector<std::string>& roots = {});

/* The files inside a game folder (subfolders skipped). */
bool list_files(const std::string& game_folder_id, std::vector<Entry>* out);

/* Download one Drive file to `out_path` (overwriting). got/total track the current transfer; stop may abort it.
 * Written to out_path + ".part" and renamed when complete. A ".part" left by an interrupted transfer is RESUMED (HTTP Range) when
 * the server allows it, else restarted. Drive's "can't scan for viruses" page for big files is followed (confirm form), and its
 * quota / sign-in pages come back as a plain error. A cancel (stop) deletes the .part; any other failure keeps it for a retry. */
bool download_file(const std::string& file_id, const std::string& out_path,
                   std::atomic<uint64_t>* got, std::atomic<uint64_t>* total,
                   std::atomic<bool>* stop, std::string* err);

/* The size in bytes Drive reports for a file (headers only, nothing is downloaded). 0 = unknown. Cached per file id. */
uint64_t file_size(const std::string& file_id);

/* Pure: Drive's big-file interstitial ("Google Drive can't scan this file for viruses") holds a form of hidden inputs
 * (id, export, confirm, uuid ...). Returns the request path + query that form submits ("/download?id=..&uuid=.."), false when none. */
bool parse_confirm_form(const std::string& html, std::string* path_query);
/* Pure: what a Drive HTML answer is: "quota" (too many downloads), "signin" (not public), "confirm" (virus-scan form), "" (unknown). */
std::string drive_html_kind(const std::string& html);
/* Pure: "Content-Range: bytes 100-199/1000" -> start/end/total (total 0 when "*"). */
bool parse_content_range(const std::string& v, uint64_t* start, uint64_t* end, uint64_t* total);
/* Pure: a raw install error ("download interrupted", "server answered 404", ...) as a plain-English sentence for the player. */
std::string friendly_error(const std::string& raw);
/* Total download size of a game in the shared packs (lists the pack, asks Drive for each file size; worker threads only). 0 = unknown, *err = raw reason. */
uint64_t game_download_size(const std::string& sys, const std::string& title, const std::vector<std::string>& roots, std::string* err = nullptr);

/* Pure: "1.4 GB", "812 MB", "3.2 MB", "0 KB" (1024-based). */
std::string fmt_size(uint64_t bytes);
/* Pure: "about 2 min left", "about 40 sec left", "1 h 5 min left", "" when unknown (<=0). */
std::string fmt_eta(double seconds);
/* Pure: "5.2 MB/s", "840 KB/s", "" when 0. */
std::string fmt_rate(double bytes_per_sec);
/* Transfer speed estimate: feed (seconds, total bytes so far); rate() is a smoothed bytes/s (0 until enough samples). */
class SpeedMeter {
public:
    void add(double t, uint64_t bytes);
    double rate() const { return rate_; }
    void reset() { have_ = false; rate_ = 0; }
private:
    bool have_ = false;
    double t_ = 0, rate_ = 0;
    uint64_t b_ = 0;
};

/* RetroHub-managed games folder: <data dir>\gamepack\ */
std::string pack_root();
/* Downloads land in <data dir>\gamepack-tmp\<console>\<title>\ (outside the library folders, so a half-done game is never listed)
 * and move to pack_root() in one rename when every file is in. */
std::string staging_root();
/* The folder an installed game lives in: <pack_root>\<console>\<title>. */
std::string install_dir(const std::string& sys_short, const std::string& title);
/* Delete an installed game's files (and any leftover staging). Saves in the vault are NOT touched. false when nothing was there. */
bool uninstall(const std::string& sys_short, const std::string& title);

/* True when the game is already installed under pack_root() (its folder holds the gamepack.done marker,
 * written only when every file finished: a cancelled / partial install can be retried). */
bool installed(const std::string& sys_short, const std::string& title);

/* Pure: the console folder (<root>\<console>\...) an installed file sits in ("gc"), "" when not under the pack root. A game can be listed under a
 * different console than the pack folder it came from (a PS2 disc filed under GameCube): its files stay where they were put. */
std::string installed_folder_console(const std::string& path, const std::string& root);
/* Owned entries to hand the ghost matcher for a library entry that lives in the pack folder: the entry as the pack knew it (console folder + folder
 * title), so the greyed pack entry goes away even when the game was identified as another console. Empty when `e` is not a pack install. */
std::vector<hubui::fg::Owned> pack_owned_aliases(const hub::GameEntry& e, const std::string& root);

/* Pure: when `path` is a file inside an installed game's folder (<root>\<console>\<game folder>\...), the game folder's name
 * (= the pack title the player installed), else "". Case / slash insensitive. The game's identity in the library comes from the
 * file's header or its inner file name ("game.iso"), which can differ from the pack title; this is the title the ghost was. */
std::string installed_folder_title(const std::string& path, const std::string& root);

/* Background index of what is installable: the built-in pack, the shared community packs (fetched from GitHub)
 * and every extra root (same layout). One job at a time; index_refresh() is a no-op while one runs. Lets the UI
 * grey out Install for games that are not in any pack without a network round-trip per click. */
enum class IndexState { Unknown = 0, Checking = 1, Ready = 2 };
void index_refresh(const std::vector<std::string>& roots);   // no-op while a job runs
void index_shutdown();                                       // app exit: stop the job and join it
long long index_last_attempt_ms();                           // 0 = never attempted (steady clock, ms)
IndexState index_state(const std::string& sys_short);        // per console; Ready = membership known for it
bool index_has(const std::string& sys_short, const std::string& title);   // false unless Ready
bool index_source(const std::string& sys_short);             // a pack source exists for this console (built-in, or an extra root once known)

/* Pure: a readable game title from a pack folder / file name: game-file extension, (...) and [...] tags dropped,
 * underscores to spaces, "Name, The - Rest" -> "The Name - Rest", spaces collapsed. */
std::string display_title(const std::string& name);
/* Pure: the entry name with only its game-file extension removed ("Pokemon - Platinum Version (USA).zip" -> "Pokemon - Platinum Version (USA)"). */
std::string pack_hint(const std::string& name);

/* The consoles whose packs can hold a game of `sys` (a Game Boy game may sit in the GBC pack and vice versa). */
std::vector<std::string> pack_consoles(const std::string& sys);

/* Every game the pack index has found, per console: display title + pack key. Thread-safe snapshot. */
struct PackGame { std::string sys, title, key, hint; };   // hint = the Drive entry name minus its extension (region tags kept): the art lookup tries it as an exact No-Intro / Redump name first
std::vector<PackGame> index_games();
unsigned index_epoch();   // bumps whenever the set of known pack games changed (watch it to rebuild the library)
void index_test_set(const std::vector<PackGame>& games);   // screenshots / tests: replace the known games (bumps the epoch)

/* Pure: greyed-out ghosts for pack games the user does not own and no friend ghost covers. `friend_ghosts` are the
 * ghosts already built from friends' lists; result entries have no owners (uids empty), sorted by title, at most
 * `room` of them. Matching is the loose pack rule (pack_pick) per console, GB/GBC twins included. */
std::vector<hubui::fg::Ghost> pack_only_ghosts(const std::vector<hubui::fg::Owned>& mine,
                                               const std::vector<hubui::fg::Ghost>& friend_ghosts,
                                               const std::vector<PackGame>& pack, size_t room);

/* ---- Xbox Series (interface only: no emulator). The shared pack's "XboxSeries" folder holds repacks that ship their own Windows installer
 * (FitGirl: setup.exe + .bin parts). Install = download the files; the player then runs the repack's installer ("Continue with installer"), and once the
 * game's launcher exists Play starts it. Pure / file-system helpers below; the buttons and the process handling live in xbox_game.cpp. */
/* Pure: the title a pack folder is shown as when its name is a code name ("SecretSauce" -> "Grand Theft Auto VI"), "" for any other folder. */
std::string xbox_alias(const std::string& folder_name);
/* The repack installer in a downloaded game folder (setup*.exe at the top level), "" when there is none. */
std::string xbox_setup_exe(const std::string& game_dir);
/* Where the repack installer is told to unpack the game (inside the game folder, so uninstalling the game removes everything). */
std::string xbox_game_dir(const std::string& game_dir);
/* The game's launcher once the installer has finished: <game_dir>\launcher.txt (a path, if the player or a future pack names one) wins, else the best
 * "americas ... launcher" exe under the unpacked game (never setup / unins / redistributables). "" while it is not there yet. */
std::string xbox_launcher_exe(const std::string& game_dir);
/* The library entry of an installed Xbox pack game (key xbox:<slug>, path = the installer exe so it never changes when the launcher appears). */
hub::GameEntry xbox_entry(const std::string& game_dir, const std::string& title);
/* The Xbox Series pack titles RetroHub knows by name (the code-named folders' real titles). */
std::vector<std::string> xbox_titles();
/* A copy the player installed outside RetroHub (found through Windows' installed-programs list): an entry when `display_name` is a known
 * Xbox pack title and `install_dir` holds the game's launcher (path = that launcher, so Play starts it), else an entry with an empty key. */
hub::GameEntry xbox_installed_entry(const std::string& display_name, const std::string& install_dir);
/* True for an entry whose path is the launcher itself (a copy installed outside RetroHub), not a pack installer / marker. */
bool xbox_path_is_launcher(const hub::GameEntry& e);
/* Every installed (gamepack.done) Xbox pack game under pack_root(), plus known Xbox games installed elsewhere (Windows uninstall list). */
std::vector<hub::GameEntry> xbox_entries(bool include_outside = true);   // include_outside=false: RetroHub's own pack installs only (test / screenshot runs)
/* True for the sentinel the entry path points at (<pack_root>\xbox\<title>\...): the game folder it sits in, else "". */
std::string xbox_game_dir_of(const hub::GameEntry& e);

/* Background install job (one at a time; the UI keeps a queue). Phases: Looking (find the game in the packs, ask Drive the
 * sizes) -> Downloading -> Finishing (move into the library folder, scan it) -> Preparing (archived disc games unpack once so
 * Play starts instantly; skipped when the unpacked image would not fit the rom-cache limit). */
struct Installer {
    enum State { Idle, Working, Failed } state = Idle;
    enum Phase { Looking = 0, Downloading = 1, Finishing = 2, Preparing = 3 };
    std::string sys, title;                 // what is being installed (valid until the next start)
    std::atomic<bool> done{false}, ok{false};
    std::atomic<bool> cancel{false};        // request_cancel(): stops between files / mid-transfer
    std::atomic<bool> keep{false};          // a cancel keeps the partial download (app exit) instead of deleting it
    std::atomic<int> phase{0};
    std::atomic<uint64_t> got{0}, total{0}; // bytes of the current file
    std::atomic<uint64_t> done_bytes{0};    // bytes of the files already finished
    std::atomic<uint64_t> all_total{0};     // all files together (0 = Drive did not say)
    std::atomic<int> file_idx{0}, file_count{0};
    std::atomic<uint64_t> prep_got{0}, prep_total{0};   // Preparing: unpacked bytes
    std::atomic<bool> resumed{false};       // a partial download from an earlier try was continued
    std::string current;                    // name of the file being downloaded (mu)
    std::string error;                      // raw reason (mu; "cancelled" when the user stopped it); friendly_error() for the player
    std::string note;                       // success with a caveat (mu), e.g. the unpack was skipped
    std::vector<hub::GameEntry> entries;    // the games found in the installed folder (valid after ok, mu)
    std::mutex mu;
    std::thread th;
    SpeedMeter speed;                       // UI thread only: fed by progress()
    ~Installer();
    void start(const std::string& sys, const std::string& title, const std::vector<std::string>& roots = {}, bool prepare = true);   // state -> Working
    void request_cancel();                                          // stops between files / mid-transfer
    /* UI thread, each frame: when the job ended, join it and return true exactly once; success tells the result. */
    bool poll(bool* success);
    /* UI thread: overall fraction 0..1 (-1 when nothing is known yet) and the speed / time-left text. */
    float fraction();
    uint64_t bytes_so_far() const { return done_bytes.load() + got.load(); }
};

} // namespace hubgp
