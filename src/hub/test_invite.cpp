// Console test for invite links: parsing, link building, protocol command, and the two-process
// single-instance handoff. Uses unique mutex and pipe names, never touches the registry, opens no windows.
// Usage: hub_invite_test            (runs everything)
//        hub_invite_test --send <pipe> <code>   (child mode: the second launch)
#include "winutil.h"
#include "invite.h"

#if !defined(_WIN32)
/* macOS: stand-ins for the few Win32 calls the checks use. The pipe is a Unix socket and the mutex an flock file (see invite.h). */
#include <mach-o/dyld.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#include <chrono>
#include <thread>
extern char** environ;
typedef unsigned long DWORD;
typedef unsigned long long ULONGLONG;
static ULONGLONG GetTickCount64() { return (ULONGLONG)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static DWORD GetTickCount() { return (DWORD)GetTickCount64(); }
static void Sleep(DWORD ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static DWORD GetCurrentProcessId() { return (DWORD)getpid(); }
#endif

#include <cstdio>
#include <memory>
#include <string>
#include <thread>
#include <vector>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}

#if defined(_WIN32)
static std::wstring self_exe() { return winutil::exe_path_w(); }

static DWORD run_child(const std::wstring& args) {
    std::wstring cmd = L"\"" + self_exe() + L"\" " + args;
    std::vector<wchar_t> mut(cmd.begin(), cmd.end());
    mut.push_back(0);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, mut.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return 999;
    WaitForSingleObject(pi.hProcess, 15000);
    DWORD code = 998;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code;
}
#else
static std::string self_exe_path() {
    char b[4096];
    uint32_t n = sizeof b;
    if (_NSGetExecutablePath(b, &n) != 0) return std::string();
    return b;
}

static DWORD run_child(const std::wstring& args) {   // args: space separated, optionally "quoted"; re-split like the Windows command line
    std::vector<std::string> v;
    v.push_back(self_exe_path());
    std::wstring cur;
    bool q = false, has = false;
    for (wchar_t c : args) {
        if (c == L'"') { q = !q; has = true; continue; }
        if (c == L' ' && !q) { if (has) { v.push_back(winutil::to_utf8(cur)); cur.clear(); has = false; } continue; }
        cur += c; has = true;
    }
    if (has) v.push_back(winutil::to_utf8(cur));
    std::vector<char*> argv;
    for (auto& x : v) argv.push_back(&x[0]);
    argv.push_back(nullptr);
    pid_t pid = 0;
    if (posix_spawn(&pid, v[0].c_str(), nullptr, nullptr, argv.data(), environ) != 0) return 999;
    int st = 0;
    if (waitpid(pid, &st, 0) < 0) return 998;
    return WIFEXITED(st) ? (DWORD)WEXITSTATUS(st) : 998;
}
#endif

static void parsing_tests() {
    std::wstring c;
    check(invite_is_valid_code(L"ABCDEF"), "valid code");
    check(invite_is_valid_code(L"2345NP"), "digits and N/P accepted");
    check(!invite_is_valid_code(L"ABCDE"), "5 chars rejected");
    check(!invite_is_valid_code(L"ABCDE0"), "zero rejected");
    check(!invite_is_valid_code(L"ABCDEI"), "I rejected");
    check(!invite_is_valid_code(L"ABCDEO"), "O rejected");
    check(!invite_is_valid_code(L"ABC DE"), "space rejected");
    check(invite_normalize_code(L"  abcdef \t") == L"ABCDEF", "normalize trims and uppercases");

    {   // account invite links (retrohub://invite/XXXX-XXXX) never parse as a room join, and vice versa
        std::wstring ac;
        check(invite_parse_account_url(L"retrohub://invite/K7QM-2XDT", &ac) && ac == L"K7QM-2XDT", "account invite url parses");
        check(invite_parse_account_url(L"RETROHUB://INVITE/k7qm2xdt/", &ac) && ac == L"K7QM-2XDT", "account invite url: case, no dash, trailing slash");
        check(!invite_parse_account_url(L"retrohub://join/ABCDEF", &ac) && !invite_parse_account_url(L"retrohub://invite/K7QM-2XD0", &ac), "room link / bad account code are not account invites");
        check(!invite_parse_url(L"retrohub://invite/K7QM-2XDT", &c), "an account invite link is not a room join");
        check(invite_parse_account_command_line(L"RetroHub.exe retrohub://invite/K7QM-2XDT", &ac) && ac == L"K7QM-2XDT", "command line url");
        check(invite_parse_account_command_line(L"RetroHub.exe --invite k7qm-2xdt", &ac) && ac == L"K7QM-2XDT", "command line --invite");
        check(!invite_parse_account_command_line(L"RetroHub.exe --invite nope", &ac) && !invite_parse_account_command_line(L"RetroHub.exe --join ABCDEF", &ac), "other command lines");
        check(!invite_parse_command_line(L"RetroHub.exe retrohub://invite/K7QM-2XDT", &c), "an account invite is not a --join");
    }
    check(invite_parse_url(L"retrohub://join/ABCDEF", &c) && c == L"ABCDEF", "protocol url parses");
    check(invite_parse_url(L"RETROHUB://JOIN/abcdef/", &c) && c == L"ABCDEF", "scheme case-insensitive, trailing slash ok");
    check(!invite_parse_url(L"retrohub://join/ABCDE", &c), "short code url rejected");
    check(!invite_parse_url(L"retrohub://join/ABCDEF/extra", &c), "extra path rejected");
    check(!invite_parse_url(L"http://join/ABCDEF", &c), "other scheme rejected");
    check(!invite_parse_url(L"retrohub://open/ABCDEF", &c), "other retrohub action rejected");

    check(invite_parse_command_line(L"\"C:\\x\\RetroHub.exe\" --join ABCDEF", &c) && c == L"ABCDEF", "--join <CODE> parses");
    check(invite_parse_command_line(L"RetroHub.exe \"retrohub://join/ABCDEF\"", &c) && c == L"ABCDEF", "quoted protocol arg parses");
    check(!invite_parse_command_line(L"RetroHub.exe --join BAD0CODE", &c), "--join with bad code rejected");
    check(!invite_parse_command_line(L"RetroHub.exe --join", &c), "--join without value rejected");
    check(!invite_parse_command_line(L"RetroHub.exe", &c), "no join args: not a join");

    check(invite_parse_url(L"retrohub:join/abcdef", &c) && c == L"ABCDEF", "single-colon form parses");
    check(invite_parse_url(L"retrohub://ABCDEF", &c) && c == L"ABCDEF", "bare code parses");
    check(invite_parse_url(L"retrohub://join/%41BCDEF/", &c) && c == L"ABCDEF", "percent-encoded char parses");
    check(invite_parse_url(L"retrohub://join/ABCDEF?utm=x#y", &c) && c == L"ABCDEF", "query/fragment ignored");
    check(invite_parse_url(L"  \"retrohub://join/ABCDEF/\"  ", &c) && c == L"ABCDEF", "quotes and spaces trimmed");
    check(invite_parse_url(L"<retrohub://join/K7M2QX>", &c) && c == L"K7M2QX", "angle brackets trimmed");
    check(!invite_parse_url(L"retrohub://join/", &c) && !invite_parse_url(L"retrohub://join", &c), "empty code rejected");
    check(invite_parse_command_line(L"RetroHub.exe \"retrohub://join/k7m2qx/\"", &c) && c == L"K7M2QX", "windows-style launch line parses");
    check(invite_web_link(L"ABCDEF", L"Oli <b>") == L"https://smash-netplay.jumpcircuit.workers.dev/j/ABCDEF?h=Oli%20b", "host name sanitized into link");
    check(invite_web_link(L"ABCDEF", L"<>").find(L'?') == std::wstring::npos, "unusable host name dropped");
}

/* Confirm-before-joining for link joins (invite.h): only a link from outside the app asks; buttons, invites and the app's own
 * --join (JoinOrigin::InApp) go straight in. */
static void join_confirm_tests() {
    check(join_needs_confirm(JoinOrigin::Link) == true, "a retrohub:// link join needs confirmation");
    check(join_needs_confirm(JoinOrigin::InApp) == false, "in-app / invite / --join self launches join immediately");
    check(join_confirm_text(L"ABC123") == "Join ABC123? Click to confirm", "confirm text names the code");
    check(join_confirm_text(L"") == "Join ? Click to confirm", "confirm text with an empty code");
    check(join_confirm_text(winutil::to_wide("QW8R2T")) == "Join QW8R2T? Click to confirm", "confirm text keeps the code as given");
    check(JOIN_CONFIRM_SECS > 0 && JOIN_CONFIRM_SECS <= 60, "the confirm toast times out within a minute (joining nothing)");
}

static void link_tests() {
    check(invite_web_link(L"abcdef") == L"https://smash-netplay.jumpcircuit.workers.dev/j/ABCDEF", "web invite link");
    check(invite_web_link(L"ABCDE0").empty(), "invalid code gives empty link");
    check(invite_protocol_command(L"C:\\Apps\\RetroHub.exe") == L"\"C:\\Apps\\RetroHub.exe\" \"%1\"", "protocol command");
}

static void single_instance_tests() {
    DWORD id = GetCurrentProcessId();
#if defined(_WIN32)
    std::wstring mutex = L"Local\\RetroHubTest.Mutex." + std::to_wstring(id);
    std::wstring pipe = L"\\\\.\\pipe\\RetroHubTest.Pipe." + std::to_wstring(id);
#else
    std::wstring mutex = L"RetroHubTest.Mutex." + std::to_wstring(id) + L".lock";   // plain names live under $TMPDIR
    std::wstring pipe = L"RetroHubTest.Pipe." + std::to_wstring(id) + L".sock";
#endif

    InviteInstance first(mutex);
    check(first.is_primary(), "first holder is primary");
    InviteInstance second(mutex);
    check(!second.is_primary(), "second holder is not primary");

    InviteServer server;
    check(server.start(pipe), "primary pipe server starts");

    DWORD rc = run_child(L"--send \"" + pipe + L"\" ABCDEF");
    check(rc == 0, "second process hands ABCDEF to the primary (exit 0)");
    std::wstring got;
    bool queued = server.take(&got);
    check(queued && got == L"ABCDEF", "primary queued the code from the other process");
    check(!server.take(&got), "queue is empty after one take");

    rc = run_child(L"--send \"" + pipe + L"\" BAD0CODE");
    check(rc != 0, "invalid code is refused (nonzero exit)");
    check(!server.take(&got), "invalid code is not queued");

    rc = run_child(L"--sendplay \"" + pipe + L"\" mario-kart_64.v1");
    check(rc == 0, "second process forwards --play key to the primary");
    std::wstring key;
    check(server.take_play(&key) && key == L"mario-kart_64.v1", "primary queued the play key");
    check(!server.take(&got), "play key is not a join code");
    rc = run_child(L"--sendplay \"" + pipe + L"\" Bad/Key");
    check(rc != 0, "invalid play key refused");
    check(!server.take_play(&key), "invalid play key not queued");
    rc = run_child(L"--sendshow \"" + pipe + L"\"");
    check(rc == 0 && server.take_show() && !server.take_show(), "show-yourself request delivered once");
    run_child(L"--send \"" + pipe + L"\" ABCDEF");
    run_child(L"--sendplay \"" + pipe + L"\" k1");
    check(server.take_play(&key) && key == L"k1" && server.take(&got) && got == L"ABCDEF", "mixed queue keeps kinds separate");

    /* A client that connects and never writes must not block the next client. */
#if defined(_WIN32)
    HANDLE silent = CreateFileW(pipe.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    check(silent != INVALID_HANDLE_VALUE, "silent client connects");
#else
    int silent = socket(AF_UNIX, SOCK_STREAM, 0);
    {
        const char* t = getenv("TMPDIR");
        std::string path = std::string(t && *t ? t : "/tmp/");
        if (path.back() != '/') path += '/';
        path += winutil::to_utf8(pipe);
        sockaddr_un a{};
        a.sun_family = AF_UNIX;
        std::snprintf(a.sun_path, sizeof a.sun_path, "%s", path.c_str());
        check(connect(silent, (sockaddr*)&a, sizeof a) == 0, "silent client connects");
    }
#endif
    DWORD t0 = GetTickCount();
    rc = run_child(L"--send \"" + pipe + L"\" ABCDEF");
    check(rc == 0 && server.take(&got) && got == L"ABCDEF", "message delivered despite a silent client");
    check(GetTickCount() - t0 < 2900, "silent client dropped by the read deadline");
#if defined(_WIN32)
    if (silent != INVALID_HANDLE_VALUE) CloseHandle(silent);
#else
    if (silent >= 0) close(silent);
#endif

    server.stop();
}

/* A launch that finds the mutex but gets no answer on the pipe (the other hub is closing): it waits and becomes the primary. */
static void wait_primary_tests() {
#if defined(_WIN32)
    const std::wstring mutex = L"Local\\RetroHubTest.WaitMutex." + std::to_wstring(GetCurrentProcessId());
#else
    const std::wstring mutex = L"RetroHubTest.WaitMutex." + std::to_wstring(GetCurrentProcessId()) + L".lock";
#endif
    auto first = std::make_unique<InviteInstance>(mutex);
    check(first->is_primary(), "wait: the first holder is primary");
    auto second = std::make_unique<InviteInstance>(mutex);
    check(!second->is_primary(), "wait: a second launch is not");
    std::thread closer([&] { Sleep(600); first.reset(); });   // the closing hub finally ends
    bool handed = true;
    int asked = 0;
    ULONGLONG t0 = GetTickCount64();
    bool prim = invite_wait_for_primary(&second, mutex, [&](DWORD) { ++asked; return false; }, 10000, &handed);
    closer.join();
    check(prim && second && second->is_primary() && !handed, "wait: the waiting launch becomes the primary once the other one is gone");
    check(GetTickCount64() - t0 < 5000, "wait: promptly");
    /* a primary that stays (second): a hand-over that is taken ends the wait */
    auto third = std::make_unique<InviteInstance>(mutex);
    check(!third->is_primary(), "wait: a third launch is not primary");
    prim = invite_wait_for_primary(&third, mutex, [&](DWORD) { return true; }, 10000, &handed);
    check(!prim && handed, "wait: a slow primary that answers later takes the request");
    /* nobody answers and the primary stays: gives up after the budget, still not primary */
    third = std::make_unique<InviteInstance>(mutex);
    t0 = GetTickCount64();
    prim = invite_wait_for_primary(&third, mutex, [&](DWORD) { return false; }, 1500, &handed);
    const ULONGLONG took = GetTickCount64() - t0;
    check(!prim && !handed && third && !third->is_primary() && took >= 1400 && took < 5000, "wait: gives up after its budget");
    /* already primary: nothing to wait for */
    second.reset();
    third.reset();
    auto solo = std::make_unique<InviteInstance>(mutex);
    check(invite_wait_for_primary(&solo, mutex, nullptr, 1000, &handed) && solo->is_primary() && !handed, "wait: a primary returns at once");
}

static void night_tests() {
    std::wstring id;
    check(invite_parse_night_url(L"retrohub://night/abc123@1700000000", &id) && id == L"abc123@1700000000", "night link parses");
    check(invite_parse_night_url(L"RETROHUB://night/me@1700000000/", &id) && id == L"me@1700000000", "night link: case, trailing slash");
    check(invite_parse_night_url(L"\"retrohub://night/u-1.x_y@1700000000?x=1\"", &id) && id == L"u-1.x_y@1700000000", "night link: quotes and query");
    check(invite_parse_night_url(L"retrohub://night/a%40123", &id) && id == L"a@123", "night link: %-encoded @");
    check(invite_parse_night_command_line(L"\"C:\\x\\RetroHub.exe\" retrohub://night/u1@1700000000", &id) && id == L"u1@1700000000", "night command line");
    check(!invite_parse_night_url(L"retrohub://night/", &id) && !invite_parse_night_url(L"retrohub://night/@123", &id), "night: empty id / empty uid rejected");
    check(!invite_parse_night_url(L"retrohub://night/u1@", &id) && !invite_parse_night_url(L"retrohub://night/u1@12x", &id), "night: bad seconds rejected");
    check(!invite_parse_night_url(L"retrohub://night/u1@123456789012", &id), "night: 12-digit seconds rejected");
    check(!invite_parse_night_url(L"retrohub://night/u1", &id) && !invite_parse_night_url(L"retrohub://night/..\\evil@1", &id), "night: no @ / path chars rejected");
    check(!invite_parse_night_url(L"retrohub://night/a b@1", &id) && !invite_parse_night_url(L"retrohub://night/a;b@1", &id), "night: odd chars rejected");
    check(!invite_parse_night_url(L"retrohub://night/" + std::wstring(61, L'a') + L"@1", &id), "night: 61-char uid rejected");
    check(invite_parse_night_url(L"retrohub://night/" + std::wstring(60, L'a') + L"@1", &id), "night: 60-char uid accepted");
    check(!invite_parse_night_url(L"retrohub://night/" + std::wstring(5000, L'a') + L"@1", &id), "night: over-long link rejected");
    check(!invite_parse_night_url(L"retrohub://join/ABC234", &id) && !invite_parse_night_url(L"retrohub://nightx/u@1", &id), "night: other links are not night links");
    std::wstring code;
    check(!invite_parse_url(L"retrohub://night/u1@1700000000", &code), "a night link is never a join code");
    check(invite_is_valid_night_id(L"u1@1700000000") && !invite_is_valid_night_id(L"") && !invite_is_valid_night_id(L"@"), "night id validator");
}

/* Injection guard: the Windows URL handler runs "exe" "%1", so a browser that fails to escape a quote in %1 can smuggle extra
 * --play/--join/--invite flags in next to a retrohub:// URL. A URL argument (or "--url <value>") disables every flag form: only
 * the URL forms are honoured then. Without a URL argument the plain flag forms keep working exactly as before. */
static void url_injection_tests() {
    std::wstring c, k, ac;
    /* plain flag forms still work */
    check(invite_parse_command_line(L"RetroHub.exe --join ABCDEF", &c) && c == L"ABCDEF", "injection: plain --join still works");
    check(invite_parse_play(L"RetroHub.exe --play mario-kart_64.v1", &k) && k == L"mario-kart_64.v1", "injection: plain --play still works");
    check(invite_parse_account_command_line(L"RetroHub.exe --invite k7qm-2xdt", &ac) && ac == L"K7QM-2XDT", "injection: plain --invite still works");
    /* a URL argument next to smuggled flags: the URL wins, the flags are ignored */
    check(invite_parse_command_line(L"RetroHub.exe retrohub://join/ABCDEF --join ZZZZZZ", &c) && c == L"ABCDEF",
          "injection: --join next to a join url is ignored");
    check(!invite_parse_play(L"RetroHub.exe retrohub://join/ABCDEF --play mario-kart_64.v1", &k),
          "injection: --play next to a url argument is ignored");
    check(!invite_parse_account_command_line(L"RetroHub.exe retrohub://join/ABCDEF --invite k7qm-2xdt", &ac),
          "injection: --invite next to a url argument is ignored");
    /* explicit --url <value>: the value is the URL entry, other flags are ignored */
    check(invite_parse_command_line(L"RetroHub.exe --url retrohub://join/ABCDEF --join ZZZZZZ", &c) && c == L"ABCDEF",
          "injection: --url value parses, --join ignored");
    check(!invite_parse_play(L"RetroHub.exe --url retrohub://join/ABCDEF --play mario-kart_64.v1", &k),
          "injection: --url disables --play too");
    /* quoted exe path with spaces: argv[0] is skipped by the guard */
    check(invite_parse_command_line(L"\"C:\\Program Files\\RetroHub.exe\" retrohub://join/ABCDEF --join ZZZZZZ", &c) && c == L"ABCDEF",
          "injection: quoted exe path, url wins over --join");
    /* a non-retrohub URL argument does NOT disable flag parsing */
    check(invite_parse_play(L"RetroHub.exe http://evil --play mario-kart_64.v1", &k) && k == L"mario-kart_64.v1",
          "injection: a non-retrohub url does not disable --play");
    check(invite_parse_command_line(L"RetroHub.exe http://evil --join ABCDEF", &c) && c == L"ABCDEF",
          "injection: a non-retrohub url does not disable --join");
}

static void play_tests() {
    std::wstring k;
    check(invite_parse_play(L"\"C:\\x\\RetroHub.exe\" --play n64-abc123", &k) && k == L"n64-abc123", "--play <key> parses");
    check(invite_parse_play(L"RetroHub.exe --PLAY gba-1234_5.x", &k) && k == L"gba-1234_5.x", "--play flag case-insensitive");
    check(!invite_parse_play(L"RetroHub.exe --play", &k), "--play without key rejected");
    check(!invite_parse_play(L"RetroHub.exe --play ..\\evil", &k), "--play with path chars rejected");
    check(!invite_parse_play(L"RetroHub.exe --play UPPER", &k), "--play uppercase key rejected");
    check(invite_parse_play(L"RetroHub.exe --play n64:8bc2712139fbf0c56c8ea835802c52dc", &k) && k == L"n64:8bc2712139fbf0c56c8ea835802c52dc",
          "--play takes a real library key (system:id)");
    check(invite_parse_play(L"RetroHub.exe --play gba:bpre-1a2b3c4d+h9f8e7d6c", &k) && k == L"gba:bpre-1a2b3c4d+h9f8e7d6c", "--play takes a ROM hack key");
    check(!invite_parse_play(L"RetroHub.exe --play c:\\evil", &k), "--play still rejects path characters");
    check(!invite_parse_play(L"RetroHub.exe --join ABCDEF", &k), "join is not play");
    check(invite_play_arguments(L"abc") == L"--play abc", "shortcut arguments");
}

#if defined(_WIN32)
int wmain(int argc, wchar_t** argv) {
    if (argc == 4 && std::wstring(argv[1]) == L"--send") {
        return invite_send(argv[2], argv[3], 3000) ? 0 : 1;
    }
    if (argc == 4 && std::wstring(argv[1]) == L"--sendplay") return invite_send_play(argv[2], argv[3], 3000) ? 0 : 1;
    if (argc == 3 && std::wstring(argv[1]) == L"--sendshow") return invite_send_show(argv[2], 3000) ? 0 : 1;
    parsing_tests();
    url_injection_tests();
    play_tests();
    night_tests();
    link_tests();
    join_confirm_tests();
    single_instance_tests();
    wait_primary_tests();
    std::printf("%s\n", g_fail ? "FAILED" : "all passed");
    return g_fail ? 1 : 0;
}
#else
int main(int argc, char** argv) {
    std::vector<std::wstring> w;
    for (int i = 0; i < argc; ++i) w.push_back(winutil::to_wide(argv[i]));
    if (argc == 4 && w[1] == L"--send") return invite_send(w[2], w[3], 3000) ? 0 : 1;
    if (argc == 4 && w[1] == L"--sendplay") return invite_send_play(w[2], w[3], 3000) ? 0 : 1;
    if (argc == 3 && w[1] == L"--sendshow") return invite_send_show(w[2], 3000) ? 0 : 1;
    parsing_tests();
    url_injection_tests();
    play_tests();
    night_tests();
    link_tests();
    join_confirm_tests();
    single_instance_tests();
    wait_primary_tests();
    std::printf("%s\n", g_fail ? "FAILED" : "all passed");
    return g_fail ? 1 : 0;
}
#endif
