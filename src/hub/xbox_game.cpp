#include "xbox_game.h"

/* Xbox Series repacks are Windows installers (their setup.exe needs Windows), so everything below only works there. */
#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <chrono>
#include <filesystem>
#include <map>

#include "app.h"
#include "gamepack.h"

namespace fs = std::filesystem;

namespace {

struct Cache { std::string launcher; long long at = 0; };
std::map<std::string, Cache> g_cache;                 // game dir -> launcher lookup (a recursive folder walk: never once per frame)
std::map<std::string, HANDLE> g_installers;           // game dir -> the running repack installer
std::map<std::string, std::string> g_titles;          // game dir -> title (for the toast when its installer closes)

long long now_ms() { return (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

std::wstring W(const std::string& s) { return fs::u8path(s).wstring(); }

std::string launcher_for(const std::string& dir, bool fresh = false) {
    Cache& c = g_cache[dir];
    long long t = now_ms();
    if (fresh || c.at == 0 || t - c.at > 2000) { c.launcher = hubgp::xbox_launcher_exe(dir); c.at = t; }
    return c.launcher;
}

bool shell_run(const std::string& exe, const std::string& params, const std::string& cwd, HANDLE* proc) {
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof sei;
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    sei.lpVerb = L"open";   // a repack's setup.exe asks for administrator rights itself: Windows shows its own prompt
    std::wstring we = W(exe), wp = W(params), wd = W(cwd);
    sei.lpFile = we.c_str();
    sei.lpParameters = wp.empty() ? nullptr : wp.c_str();
    sei.lpDirectory = wd.empty() ? nullptr : wd.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) return false;
    if (proc) *proc = sei.hProcess; else if (sei.hProcess) CloseHandle(sei.hProcess);
    return true;
}

bool installer_open(const std::string& dir) { return g_installers.count(dir) > 0; }

/* The launcher to start: a copy installed outside RetroHub points straight at it (no folder walk over the whole game install), else the lookup. */
std::string launcher_of(const hub::GameEntry& e, const std::string& dir, bool fresh = false) {
    if (hubgp::xbox_path_is_launcher(e)) {
        std::error_code ec;
        return fs::is_regular_file(fs::u8path(e.path), ec) ? e.path : std::string();
    }
    return launcher_for(dir, fresh);
}

}  // namespace

bool is_xbox(const hub::GameEntry& e) { return e.system == hub::System::Xbox; }

std::string xbox_play_label(const hub::GameEntry& e) {
    const std::string dir = hubgp::xbox_game_dir_of(e);
    if (dir.empty()) return "Play";
    if (installer_open(dir)) return "Installing...";
    if (hubgp::xbox_path_is_launcher(e)) return "Play";   // installed outside RetroHub: there is no installer to continue
    return launcher_of(e, dir).empty() ? "Continue with installer" : "Play";
}

bool xbox_can_press(const hub::GameEntry& e) {
    const std::string dir = hubgp::xbox_game_dir_of(e);
    return dir.empty() || !installer_open(dir);
}

void xbox_play(const hub::GameEntry& e) {
    if (g_headless) { set_notice("Screenshot run: " + e.title + " is not started.", 6.0); return; }   // test / screenshot runs never start a real installer or game
    const std::string dir = hubgp::xbox_game_dir_of(e);
    if (dir.empty()) { set_notice("This game's files are missing. Reinstall it from the library.", 10.0); return; }
    if (installer_open(dir)) { set_notice("The installer is already open.", 6.0); return; }
    const std::string launcher = launcher_of(e, dir, true);
    if (!launcher.empty()) {   // installed: start the game's launcher
        if (shell_run(launcher, "", fs::u8path(launcher).parent_path().u8string(), nullptr)) set_notice("Starting " + e.title + "...", 6.0);
        else set_notice("Could not start " + e.title + "'s launcher.", 10.0);
        return;
    }
    if (hubgp::xbox_path_is_launcher(e)) { set_notice(e.title + "'s launcher is missing (the game was moved or uninstalled). Press Rescan to update your library.", 10.0); return; }
    const std::string setup = hubgp::xbox_setup_exe(dir);
    if (setup.empty()) { set_notice("The installer for " + e.title + " is missing. Reinstall it from the library.", 10.0); return; }
    {   // the repack's installer unpacks into <game folder>\Game (pre-filled; the player can still change it)
        std::error_code ec;
        fs::create_directories(fs::u8path(hubgp::xbox_game_dir(dir)), ec);
    }
    HANDLE h = nullptr;
    if (shell_run(setup, "/DIR=\"" + hubgp::xbox_game_dir(dir) + "\"", dir, &h)) {
        g_installers[dir] = h;
        g_titles[dir] = e.title;
        set_notice("The installer for " + e.title + " is open. Finish it, then come back here to play.", 10.0);
    } else {
        set_notice("Could not start the installer for " + e.title + " (Windows may have blocked it).", 12.0);
    }
}

void xbox_tick() {
    if (g_installers.empty()) return;
    for (auto it = g_installers.begin(); it != g_installers.end();) {
        const HANDLE h = it->second;
        if (h && WaitForSingleObject(h, 0) != WAIT_TIMEOUT) {
            const std::string dir = it->first, title = g_titles[it->first];
            CloseHandle(h);
            it = g_installers.erase(it);
            g_titles.erase(dir);
            const bool ready = !launcher_for(dir, true).empty();
            if (ready) push_toast(title + " is installed. Press Play to start it.", ui::GOOD, 10.0);
            else push_toast(title + "'s installer closed before the game was installed. Press \"Continue with installer\" to pick it up again.", ui::WARN, 12.0);
        } else ++it;
    }
}

#else  // !_WIN32: macOS/Linux stubs — Xbox Series repacks are Windows installers, so there is nothing to launch here.

#include "app.h"

bool is_xbox(const hub::GameEntry& e) { return e.system == hub::System::Xbox; }

std::string xbox_play_label(const hub::GameEntry&) { return "Windows only"; }

bool xbox_can_press(const hub::GameEntry&) { return false; }

void xbox_play(const hub::GameEntry&) { set_notice("Xbox Series games need Windows.", 10.0); }

void xbox_tick() {}

#endif