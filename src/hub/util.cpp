#include "winutil.h"
#include "hang_watchdog.h"
#include "app.h"
#include "console_names.h"
#include "input_gate.h"
#if RH_MAC
#include "dialogs_mac.h"
#include <sys/stat.h>
#endif

/* ============================ helpers ============================ */


std::wstring W(const std::string& s) { return winutil::to_wide(s); }
std::string U(const std::wstring& s) { return winutil::to_utf8(s); }
bool file_exists(const std::string& p) {
    if (p.empty()) return false;
#if RH_MAC
    struct stat st;
    return ::stat(p.c_str(), &st) == 0 && !S_ISDIR(st.st_mode);
#else
    DWORD a = GetFileAttributesW(W(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
#endif
}
std::string dir_of(const std::string& p) {
#if RH_MAC
    size_t i = p.find_last_of('/');   // a backslash is an ordinary file-name character on macOS
#else
    size_t i = p.find_last_of("/\\");
#endif
    return i == std::string::npos ? std::string(".") : p.substr(0, i + 1);
}
std::string file_name(const std::string& p) {
#if RH_MAC
    size_t i = p.find_last_of('/');
#else
    size_t i = p.find_last_of("/\\");
#endif
    return i == std::string::npos ? p : p.substr(i + 1);
}

bool picker_focus_ok() {
    return inputgate::picker_may_open(g_headless, osk::hub_input_blocked(), game_active());
}

/* IFileOpenDialog: folder or file picker. Returns "" on cancel (also when the hub lacks focus: a game owns the screen). */
std::string pick_path(NativeWindow owner, bool folder, const wchar_t* filter_name, const wchar_t* filter_spec) {
    std::string result;
    if (g_headless) return result;   // screenshot / QA run: never open a real Windows dialog (it is a visible window)
    if (!picker_focus_ok()) return result;
#if RH_MAC
    (void)owner; (void)filter_name;   // NSOpenPanel is app-modal; the filter name has no Cocoa equivalent
    HangWatchdogPause wd_pause_mac;   // modal file dialog: not a hang
    return mac_pick_path(folder, filter_spec ? U(filter_spec) : std::string());
#else
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return result;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    opts |= FOS_FORCEFILESYSTEM | (folder ? FOS_PICKFOLDERS : 0);
    dlg->SetOptions(opts);
    if (!folder && filter_name) {
        COMDLG_FILTERSPEC f[1] = {{filter_name, filter_spec}};
        dlg->SetFileTypes(1, f);
    }
    HangWatchdogPause wd_pause;   // modal file dialog: not a hang
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItem* it = nullptr;
        if (SUCCEEDED(dlg->GetResult(&it))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
                result = U(p);
                CoTaskMemFree(p);
            }
            it->Release();
        }
    }
    dlg->Release();
    return result;
#endif
}

/* IFileSaveDialog. Returns "" on cancel. */
std::string pick_save_path(NativeWindow owner, const wchar_t* default_name, const wchar_t* filter_name,
                                  const wchar_t* filter_spec, const wchar_t* default_ext) {
    std::string result;
    if (g_headless) return result;   // screenshot / QA run: never open a real Windows dialog (it is a visible window)
    if (!picker_focus_ok()) return result;
#if RH_MAC
    (void)owner; (void)filter_name;
    HangWatchdogPause wd_pause_mac;   // modal file dialog: not a hang
    return mac_pick_save_path(default_name ? U(default_name) : std::string(), filter_spec ? U(filter_spec) : std::string(),
                              default_ext ? U(default_ext) : std::string());
#else
    IFileSaveDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return result;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT);
    COMDLG_FILTERSPEC f[1] = {{filter_name, filter_spec}};
    dlg->SetFileTypes(1, f);
    dlg->SetDefaultExtension(default_ext);
    dlg->SetFileName(default_name);
    HangWatchdogPause wd_pause;   // modal file dialog: not a hang
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItem* it = nullptr;
        if (SUCCEEDED(dlg->GetResult(&it))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
                result = U(p);
                CoTaskMemFree(p);
            }
            it->Release();
        }
    }
    dlg->Release();
    return result;
#endif
}

bool dir_exists(const std::string& p) {
    if (p.empty()) return false;
#if RH_MAC
    struct stat st;
    return ::stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
#else
    DWORD a = GetFileAttributesW(W(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#endif
}
std::string read_text_file(const std::string& p) {
#if RH_MAC
    std::ifstream f(p, std::ios::binary);
#else
    std::ifstream f(W(p), std::ios::binary);
#endif
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
void make_dirs(const std::string& p) {
#if RH_MAC
    std::error_code ec;
    if (!p.empty()) std::filesystem::create_directories(std::filesystem::path(p), ec);
#else
    std::wstring w = W(p);
    for (size_t i = 3; i < w.size(); ++i)
        if (w[i] == L'\\' || w[i] == L'/') CreateDirectoryW(w.substr(0, i).c_str(), nullptr);
    CreateDirectoryW(w.c_str(), nullptr);
#endif
}
std::string with_slash(std::string p) {
#if RH_MAC
    if (!p.empty() && p.back() != '/') p += '/';
#else
    if (!p.empty() && p.back() != '\\' && p.back() != '/') p += '\\';
#endif
    return p;
}
/* Look for <rel> under exe_dir, then under up to 6 parent directories (dev builds: Hub\deps\...). */
std::string find_upward(const std::string& rel) {
    std::string base = hub::exe_dir();
    for (int i = 0; i < 7; ++i) {
        std::string c = base + rel;
#if RH_MAC
        if (file_exists(c) || dir_exists(c)) return c;
#else
        if (GetFileAttributesW(W(c).c_str()) != INVALID_FILE_ATTRIBUTES) return c;
#endif
        std::string t = base;
        while (!t.empty() && (t.back() == '\\' || t.back() == '/')) t.pop_back();
        size_t k = t.find_last_of("/\\");
        if (k == std::string::npos) break;
        base = t.substr(0, k + 1);
    }
    return "";
}
std::string env_var(const wchar_t* name) {
#if RH_MAC
    return winutil::getenv_utf8(U(name).c_str());
#else
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetEnvironmentVariableW(name, buf, MAX_PATH * 2);
    return (n > 0 && n < MAX_PATH * 2) ? U(buf) : "";
#endif
}
/* Number of files below dir (recursive) and their total size. */
void count_files(const std::string& dir, int* files, uint64_t* bytes) {
#if RH_MAC
    std::error_code ec;
    std::filesystem::recursive_directory_iterator it(std::filesystem::path(dir), std::filesystem::directory_options::skip_permission_denied, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_regular_file(e2)) continue;
        ++*files;
        const auto sz = it->file_size(e2);
        if (!e2) *bytes += (uint64_t)sz;
    }
    return;
#else
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(W(with_slash(dir) + "*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::string n = U(fd.cFileName);
        if (n == "." || n == "..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) count_files(with_slash(dir) + n, files, bytes);
        else { ++*files; *bytes += ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow; }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
#endif
}
void remove_tree(const std::string& dir) {
#if RH_MAC
    /* Same contract as the Windows walk: empties dir (files and sub-folders) but keeps dir itself. */
    std::error_code ec;
    std::vector<std::filesystem::path> kids;
    for (std::filesystem::directory_iterator it(std::filesystem::path(dir), ec), end; !ec && it != end; it.increment(ec)) kids.push_back(it->path());
    for (const auto& k : kids) { std::error_code e2; std::filesystem::remove_all(k, e2); }
    return;
#else
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(W(with_slash(dir) + "*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::string n = U(fd.cFileName);
        if (n == "." || n == "..") continue;
        std::string p = with_slash(dir) + n;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { remove_tree(p); RemoveDirectoryW(W(p).c_str()); }
        else DeleteFileW(W(p).c_str());
    } while (FindNextFileW(h, &fd));
    FindClose(h);
#endif
}
std::string fmt_time(uint64_t unix_s) {
    if (!unix_s) return "never";
    time_t t = (time_t)unix_s;
    tm lt{};
    plat::local_tm(t, &lt);
    time_t now = time(nullptr);
    tm nt{};
    plat::local_tm(now, &nt);
    char b[48];
    if (lt.tm_year == nt.tm_year && lt.tm_yday == nt.tm_yday) std::strftime(b, sizeof b, "Today %H:%M", &lt);
    else std::strftime(b, sizeof b, "%Y-%m-%d %H:%M", &lt);
    return b;
}
uint64_t unix_now() { return (uint64_t)time(nullptr); }
/* Short relative form for tiles: "Today 08:29", "Yesterday", "3 days ago", else the date. */
std::string fmt_ago(uint64_t unix_s) {
    if (!unix_s) return "never";
    time_t t = (time_t)unix_s, now = time(nullptr);
    tm lt{}, nt{};
    plat::local_tm(t, &lt);
    plat::local_tm(now, &nt);
    int days = (int)((now - t) / 86400);
    if (lt.tm_year == nt.tm_year && lt.tm_yday == nt.tm_yday) return fmt_time(unix_s);
    if (days <= 1) return "Yesterday";
    if (days < 14) return std::to_string(days) + " days ago";
    char b[32];
    std::strftime(b, sizeof b, "%b %d, %Y", &lt);
    return b;
}

/* ============================ drawing helpers (palette, widgets, icons live in ui_kit) ============================ */



/* Per-game colour pair (text/gradients only, no art). */
void game_colors(const std::string& id, ImU32* a, ImU32* b) {
    if (id == "smash64") { *a = IM_COL32(214, 48, 49, 255); *b = IM_COL32(250, 150, 40, 255); }
    else if (id == "mp1") { *a = IM_COL32(30, 70, 200, 255); *b = IM_COL32(70, 170, 245, 255); }
    else if (id == "mp2") { *a = IM_COL32(110, 45, 190, 255); *b = IM_COL32(205, 95, 225, 255); }
    else if (id == "mp3") { *a = IM_COL32(20, 130, 70, 255); *b = IM_COL32(125, 205, 80, 255); }
    else if (id == "remix") { *a = IM_COL32(0, 130, 150, 255); *b = IM_COL32(60, 220, 230, 255); }
    else { *a = IM_COL32(70, 78, 100, 255); *b = IM_COL32(120, 130, 160, 255); }
}
const char* short_name(const std::string& id) {
    if (id == "smash64") return "Smash";
    if (id == "mp1") return "MP1";
    if (id == "mp2") return "MP2";
    if (id == "mp3") return "MP3";
    if (id == "remix") return "Remix";
    return "?";
}
/* Per-system default scheme. */
void system_colors(hub::System s, ImU32* a, ImU32* b) {
    switch (s) {
        case hub::System::N64: *a = IM_COL32(200, 50, 45, 255); *b = IM_COL32(245, 140, 50, 255); break;
        case hub::System::GC: *a = IM_COL32(70, 50, 170, 255); *b = IM_COL32(160, 95, 220, 255); break;
        case hub::System::GBA: *a = IM_COL32(40, 70, 190, 255); *b = IM_COL32(130, 100, 235, 255); break;
        case hub::System::GBC: *a = IM_COL32(0, 120, 125, 255); *b = IM_COL32(60, 200, 180, 255); break;
        case hub::System::GB: *a = IM_COL32(85, 100, 40, 255); *b = IM_COL32(150, 175, 70, 255); break;
        case hub::System::N3DS: *a = IM_COL32(170, 25, 55, 255); *b = IM_COL32(235, 90, 105, 255); break;
        case hub::System::Xbox: *a = IM_COL32(16, 90, 30, 255); *b = IM_COL32(80, 190, 70, 255); break;
        case hub::System::Wii: *a = IM_COL32(78, 138, 175, 255); *b = IM_COL32(145, 215, 240, 255); break;
        case hub::System::WiiU: *a = IM_COL32(0, 100, 170, 255); *b = IM_COL32(60, 190, 230, 255); break;
        case hub::System::NDS: *a = IM_COL32(184, 108, 16, 255); *b = IM_COL32(242, 190, 76, 255); break;
        case hub::System::NES: *a = IM_COL32(150, 30, 35, 255); *b = IM_COL32(225, 95, 80, 255); break;
        case hub::System::SNES: *a = IM_COL32(80, 75, 150, 255); *b = IM_COL32(160, 155, 215, 255); break;
        case hub::System::PS1: *a = IM_COL32(95, 100, 115, 255); *b = IM_COL32(165, 170, 185, 255); break;
        case hub::System::PS2: *a = IM_COL32(20, 40, 120, 255); *b = IM_COL32(70, 110, 220, 255); break;
        case hub::System::PSP: *a = IM_COL32(25, 28, 38, 255); *b = IM_COL32(95, 105, 135, 255); break;
        case hub::System::Switch: *a = IM_COL32(170, 25, 35, 255); *b = IM_COL32(235, 70, 80, 255); break;
        default: *a = IM_COL32(70, 78, 100, 255); *b = IM_COL32(120, 130, 160, 255); break;
    }
}
const char* sys_badge(hub::System s) { const char* n = hub::short_name(s); return *n ? n : "?"; }   // the one console name table (console_names.h)
/* Console-id variants (library.h): Nintendo Switch 2 is its own console with its own colours (charcoal into Nintendo red) and badge. */
void console_colors(const std::string& console, ImU32* a, ImU32* b) {
    if (hub::console_is_switch2(console)) { *a = IM_COL32(38, 40, 48, 255); *b = IM_COL32(225, 20, 40, 255); return; }
    system_colors(hub::system_from_short(console), a, b);
}
const char* console_badge(const std::string& console) { const char* n = hub::short_name_id(console); return *n ? n : "?"; }
const char* sys_badge(const hub::GameEntry& e) { return console_badge(hub::console_id(e)); }
void entry_colors(const hub::GameEntry& e, ImU32* a, ImU32* b) {
    if (e.system == hub::System::N64 && !e.catalog_id.empty() && hub::find_game(e.catalog_id)) game_colors(e.catalog_id, a, b);
    else console_colors(hub::console_id(e), a, b);
}

