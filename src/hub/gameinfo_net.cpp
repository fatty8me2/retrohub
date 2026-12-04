#include "gameinfo_net.h"
#include "winutil.h"
#include "netgate.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <thread>

#include "plat/plat.h"
#if RH_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#else
#include "plat/plat_http.h"
#endif

#include "hub_version.h"

namespace gameinfo_net {

namespace {
std::mutex g_mu;
std::string g_fixture_dir;
bool g_fixture_set = false;

#if RH_WIN
std::wstring widen(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}
#endif
}  // namespace

void set_fixture_dir(const std::string& dir) {
    std::lock_guard<std::mutex> l(g_mu);
    g_fixture_dir = dir;
    g_fixture_set = true;
}

std::string fixture_dir() {
    std::lock_guard<std::mutex> l(g_mu);
    if (g_fixture_set) return g_fixture_dir;
    const char* e = std::getenv("HUB_GAMEINFO_FIXTURES");
    return e ? e : "";
}

std::string fixture_name(const std::string& url) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : url) { h ^= c; h *= 1099511628211ull; }
    char b[24];
    std::snprintf(b, sizeof b, "%016llx", (unsigned long long)h);
    return b;
}

std::string user_agent() {
    std::string v = HUB_VERSION_STR;
    if (!v.empty() && v[0] == 'v') v.erase(0, 1);
    return "RetroHub/" + v + " (https://github.com/fatty8me2/retrohub)";
}

namespace {
#if !RH_WIN
/* macOS: NSURLSession through plat::http (same spacing / Retry-After rules via netgate). */
bool http_request(const char* method, const std::string& url, const std::string& ctype, const std::string& post, std::string* body, int* status) {
    *status = 0;
    body->clear();
    const size_t ss = url.find("://");
    if (ss == std::string::npos) return false;
    const size_t he = url.find_first_of("/?#", ss + 3);
    std::string host_u8 = url.substr(ss + 3, he == std::string::npos ? std::string::npos : he - ss - 3);
    if (const size_t at = host_u8.rfind('@'); at != std::string::npos) host_u8.erase(0, at + 1);
    if (const size_t colon = host_u8.rfind(':'); colon != std::string::npos && host_u8.find(']') == std::string::npos) host_u8.erase(colon);
    if (!netgate::acquire(host_u8)) return false;
    plat::http::Request rq;
    rq.method = method;
    rq.url = url;
    rq.headers = {{"User-Agent", user_agent()}, {"Accept", "application/json"}, {"Api-User-Agent", "RetroHub (https://github.com/fatty8me2/retrohub)"}};
    if (!ctype.empty()) rq.headers.push_back({"Content-Type", ctype});
    rq.body = post;
    rq.connect_timeout_ms = 5000;
    rq.timeout_ms = 15000;
    size_t total = 0;
    bool too_big = false;
    rq.on_data = [&](const char* d, size_t n) {
        if (total + n > (24u << 20)) { too_big = true; return false; }   // the GameCube database zip is ~10 MB; API answers are far smaller
        body->append(d, n);
        total += n;
        return true;
    };
    plat::http::Response rs;
    const bool ok = plat::http::perform(rq, &rs) && !too_big;
    if (ok) {
        *status = rs.status;
        if (rs.status == 429 || rs.status == 503) {
            int secs = 120;
            auto it = rs.headers.find("retry-after");
            if (it != rs.headers.end() && std::atoi(it->second.c_str()) > 0) secs = std::atoi(it->second.c_str());
            netgate::block(host_u8, secs);
        }
    } else {
        body->clear();
    }
    return ok;
}
#else
bool http_request(const wchar_t* method, const std::string& url, const std::string& ctype, const std::string& post, std::string* body, int* status) {
    *status = 0;
    body->clear();
    std::wstring wurl = widen(url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof uc;
    wchar_t host[256], path[4096];
    uc.lpszHostName = host;  uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;   uc.dwUrlPathLength = 4096;
    uc.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) return false;
    const std::string host_u8 = winutil::to_utf8(std::wstring(host, uc.dwHostNameLength));
    if (!netgate::acquire(host_u8)) return false;   // spaced, and blocked while a Retry-After runs
    std::wstring full(path, uc.dwUrlPathLength);
    if (uc.lpszExtraInfo && uc.dwExtraInfoLength) full.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);

    HINTERNET ses = WinHttpOpen(widen(user_agent()).c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return false;
    WinHttpSetTimeouts(ses, 5000, 5000, 8000, 15000);
#ifdef WINHTTP_OPTION_DECOMPRESSION
    {   /* gzip / deflate: a game article's wikitext (the review table, gameinfo::url_wikitext) is 100-200 KB raw, about a quarter of
         * that compressed. WinHTTP adds Accept-Encoding and inflates; an older Windows without it just ignores the option. */
        DWORD dec = WINHTTP_DECOMPRESSION_FLAG_ALL;
        WinHttpSetOption(ses, WINHTTP_OPTION_DECOMPRESSION, &dec, sizeof dec);
    }
#endif
    bool ok = false;
    HINTERNET con = WinHttpConnect(ses, host, uc.nPort, 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, method, full.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                             uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
                        : nullptr;
    if (req) {
        const wchar_t* hdr = L"Accept: application/json\r\nApi-User-Agent: RetroHub (https://github.com/fatty8me2/retrohub)\r\n";
        WinHttpAddRequestHeaders(req, hdr, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);
        if (!ctype.empty()) {
            std::wstring ch = L"Content-Type: " + widen(ctype);
            WinHttpAddRequestHeaders(req, ch.c_str(), (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
        }
    }
    if (req && WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, post.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)post.data(), (DWORD)post.size(), (DWORD)post.size(), 0) && WinHttpReceiveResponse(req, nullptr)) {
        DWORD code = 0, sz = sizeof code;
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &sz, WINHTTP_NO_HEADER_INDEX);
        *status = (int)code;
        if (code == 429 || code == 503) {
            wchar_t ra[32] = {};
            DWORD rl = sizeof ra;
            int secs = 120;
            if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CUSTOM, L"Retry-After", ra, &rl, WINHTTP_NO_HEADER_INDEX) && _wtoi(ra) > 0) secs = _wtoi(ra);
            netgate::block(host_u8, secs);
        }
        ok = true;
        for (;;) {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(req, &avail)) { ok = false; break; }
            if (avail == 0) break;
            size_t old = body->size();
            if (old + avail > (24u << 20)) { ok = false; break; }   // the GameCube database zip is ~10 MB; API answers are far smaller
            body->resize(old + avail);
            DWORD got = 0;
            if (!WinHttpReadData(req, &(*body)[old], avail, &got)) { ok = false; break; }
            body->resize(old + got);
        }
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    if (!ok) *status = 0;
    return ok;
}
#endif
}  // namespace

#if RH_WIN
bool http_get(const std::string& url, std::string* body, int* status) { return http_request(L"GET", url, "", "", body, status); }
bool http_post(const std::string& url, const std::string& content_type, const std::string& post_body, std::string* body, int* status) {
    return http_request(L"POST", url, content_type, post_body, body, status);
}
#else
bool http_get(const std::string& url, std::string* body, int* status) { return http_request("GET", url, "", "", body, status); }
bool http_post(const std::string& url, const std::string& content_type, const std::string& post_body, std::string* body, int* status) {
    return http_request("POST", url, content_type, post_body, body, status);
}
#endif

bool fetch(const std::string& url, std::string* body, int* status) {
    std::string dir = fixture_dir();
    if (!dir.empty()) {
        if (dir.back() != '/' && dir.back() != '\\') dir += '/';
        std::string base = dir + fixture_name(url);
        std::string t;
        if (winutil::read_file(base + ".json", &t)) { *body = t; *status = 200; return true; }
        if (winutil::read_file(base + ".404", &t)) { body->clear(); *status = 404; return true; }
        *status = 0;
        return false;
    }
    std::lock_guard<std::mutex> l(g_mu);   // one request at a time; the per-site spacing (Wikimedia 1 s, GameTDB 0.5 s) and any Retry-After block live in netgate
    return http_get(url, body, status);
}

} // namespace gameinfo_net
