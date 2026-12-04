#include "console_names.h"
#include "gamepack.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#else
#include "plat/plat.h"
#include "plat/plat_http.h"
#include "winutil.h"
#endif

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <mutex>

#include "friend_games.h"   // hubui::fg::norm_title (via pack_key)
#include "games.h"          // hub::data_dir
#include "json.h"           // community pack list (data/packs.json)

namespace fs = std::filesystem;

static fs::path P(const std::string& s) { return fs::u8path(s); }
#if defined(_WIN32)
static std::wstring W(const std::string& s) { return P(s).wstring(); }
#else
static std::wstring W(const std::string& s) { return winutil::to_wide(s); }
#endif
static std::string S(const fs::path& p) { auto u = p.u8string(); return std::string(u.begin(), u.end()); }

namespace hubgp {

std::string pack_key(const std::string& title) {
    std::string t;   // fold UTF-8 e-acute ("Pokémon") to plain e before normalising
    for (size_t i = 0; i < title.size(); ++i) {
        if ((unsigned char)title[i] == 0xC3 && i + 1 < title.size() && ((unsigned char)title[i + 1] == 0xA9 || (unsigned char)title[i + 1] == 0x89)) { t += 'e'; ++i; }
        else t += title[i];
    }
    std::string n = hubui::fg::norm_title(t), o, w;
    auto flush = [&] { if (!w.empty() && w != "version" && w != "edition" && w != "the") { if (!o.empty()) o += ' '; o += w; } w.clear(); };
    for (char c : n) { if (c == ' ') flush(); else w += c; }
    flush();
    return o;
}

const char* root_folder() { return "1jp71Fx_VB1-fa1pZke-7eABC1pJzpu2z"; }

const char* sys_folder(const std::string& s) {
    if (s == "n64") return "19_2xjH7Ps7epabxUrr9sfxz69kuJGp3W";
    if (s == "gc") return "17AvjquyVOjSs0ua1LnLZGRN3B2bUYQar";
    if (s == "gba") return "10zAwtXq1STlpfdIpCDppwXwpKhK3gyRP";
    if (s == "gbc") return "1idefowNapO3KpwE4nRv8zqrpCeEZFgpc";
    if (s == "nds") return "1FVsjeQMBAcxw-_gRU4MSSRLQpIOD3ygu";
    if (s == "ps1") return "19H5x-ZY6-8HHUl0g3XI0NEsW2e6ROWzr";
    if (s == "switch") return "1NQsDUIDBBuP0diI6ChDAfDn4KRUdeDmv";
    return "";
}

std::string decode_entities(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') { o += s[i]; continue; }
        size_t sc = s.find(';', i + 1);
        if (sc == std::string::npos || sc - i > 12) { o += s[i]; continue; }
        std::string e = s.substr(i + 1, sc - i - 1);
        char c = 0;
        unsigned cp = 0;
        bool known = false;
        if (e == "amp") { c = '&'; known = true; }
        else if (e == "lt") { c = '<'; known = true; }
        else if (e == "gt") { c = '>'; known = true; }
        else if (e == "quot") { c = '"'; known = true; }
        else if (e == "apos" || e == "#39") { c = '\''; known = true; }
        else if (!e.empty() && e[0] == '#') {   // &#NNN; / &#xHH;
            bool hex = e.size() > 2 && (e[1] == 'x' || e[1] == 'X');
            size_t k = hex ? 2 : 1;
            if (k < e.size()) {
                known = true;
                for (; k < e.size(); ++k) {
                    char d = e[k];
                    int v = (d >= '0' && d <= '9') ? d - '0' : (d >= 'a' && d <= 'f') ? d - 'a' + 10 : (d >= 'A' && d <= 'F') ? d - 'A' + 10 : -1;
                    if (v < 0 || v >= (hex ? 16 : 10)) { known = false; break; }
                    cp = cp * (hex ? 16 : 10) + (unsigned)v;
                }
                if (!(known && cp >= 1 && cp <= 0x10FFFF)) known = false;
            }
        }
        if (!known) { o += s[i]; continue; }
        if (c) o += c;
        else {   // UTF-8 encode the code point
            unsigned v = cp;
            if (v < 0x80) o += (char)v;
            else if (v < 0x800) { o += (char)(0xC0 | (v >> 6)); o += (char)(0x80 | (v & 63)); }
            else if (v < 0x10000) { o += (char)(0xE0 | (v >> 12)); o += (char)(0x80 | ((v >> 6) & 63)); o += (char)(0x80 | (v & 63)); }
            else { o += (char)(0xF0 | (v >> 18)); o += (char)(0x80 | ((v >> 12) & 63)); o += (char)(0x80 | ((v >> 6) & 63)); o += (char)(0x80 | (v & 63)); }
        }
        i = sc;
    }
    return o;
}

/* Drive ids are [A-Za-z0-9_-]; anything else from the scraped HTML must not reach a URL path. */
static bool valid_id(const std::string& id) {
    if (id.empty() || id.size() > 128) return false;
    for (char c : id) if (!(isalnum((unsigned char)c) || c == '_' || c == '-')) return false;
    return true;
}

std::vector<Entry> parse_folder_html(const std::string& html) {
    std::vector<Entry> out;
    size_t pos = 0;
    while ((pos = html.find("id=\"entry-", pos)) != std::string::npos) {
        size_t id_end = html.find('"', pos + 10);   // the closing quote of the entry id
        if (id_end == std::string::npos) break;
        Entry e;
        e.id = html.substr(pos + 10, id_end - pos - 10);
        size_t next = html.find("id=\"entry-", id_end + 1);
        std::string chunk = html.substr(id_end, next == std::string::npos ? std::string::npos : next - id_end);
        size_t t = chunk.find("flip-entry-title\">");
        if (t != std::string::npos) {
            t += std::strlen("flip-entry-title\">");
            size_t te = chunk.find("</div>", t);
            e.name = decode_entities(chunk.substr(t, te == std::string::npos ? std::string::npos : te - t));
        }
        size_t f = chunk.find("drive/folders/");
        size_t fl = chunk.find("file/d/");
        e.is_folder = f != std::string::npos && (fl == std::string::npos || f < fl);
        if (!e.id.empty() && !e.name.empty() && (f != std::string::npos || fl != std::string::npos)) out.push_back(std::move(e));
        pos = id_end + 1;
    }
    return out;
}

std::string safe_name(const std::string& t) {
    std::string o;
    for (char ch : t) {
        unsigned char c = (unsigned char)ch;
        if (c == '<' || c == '>' || c == ':' || c == '"' || c == '/' || c == '\\' || c == '|' || c == '?' || c == '*' || c < 0x20) o += ' ';
        else o += ch;
    }
    std::string r;
    for (char ch : o) { if (ch == ' ' && !r.empty() && r.back() == ' ') continue; r += ch; }
    while (!r.empty() && (r.front() == ' ' || r.front() == '.')) r.erase(r.begin());
    while (!r.empty() && (r.back() == ' ' || r.back() == '.')) r.pop_back();
    if (r.empty()) r = "game";
    static const char* dev[] = {"con", "prn", "aux", "nul", "com1", "com2", "com3", "com4", "com5", "com6", "com7", "com8", "com9",
                                "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9"};
    std::string stem = r.substr(0, r.find('.'));
    while (!stem.empty() && stem.back() == ' ') stem.pop_back();
    for (char& c : stem) c = (char)std::tolower((unsigned char)c);
    for (const char* d : dev) if (stem == d) { r = "_" + r; break; }   // Windows device names (NUL.gba) cannot be files
    return r;
}

static std::string lower_name(const std::string& s) {
    std::string o = s;
    for (char& c : o) c = (char)std::tolower((unsigned char)c);
    return o;
}

std::string console_alias(const std::string& name) {
    std::string l;   // lower case, spaces / dashes / underscores / dots dropped: "Wii u", "Game Boy Advance", "PS-2"
    for (char c : name) { unsigned char u = (unsigned char)c; if (std::isalnum(u)) l += (char)std::tolower(u); }
    static const char* map[][2] = {
        {"n64", "n64"}, {"nintendo64", "n64"},
        {"gc", "gc"}, {"ngc", "gc"}, {"gamecube", "gc"}, {"nintendogamecube", "gc"},
        {"wii", "wii"}, {"nintendowii", "wii"}, {"rvl", "wii"},
        {"wiiu", "wiiu"}, {"nintendowiiu", "wiiu"},
        {"3ds", "3ds"}, {"n3ds", "3ds"}, {"nintendo3ds", "3ds"},
        {"nds", "nds"}, {"ds", "nds"}, {"nintendods", "nds"},
        {"gba", "gba"}, {"gameboyadvance", "gba"},
        {"gbc", "gbc"}, {"gameboycolor", "gbc"}, {"gameboycolour", "gbc"},
        {"gb", "gb"}, {"gameboy", "gb"},
        {"ps1", "ps1"}, {"psx", "ps1"}, {"psone", "ps1"}, {"playstation", "ps1"}, {"playstation1", "ps1"},
        {"ps2", "ps2"}, {"playstation2", "ps2"},
        {"nes", "nes"}, {"famicom", "nes"}, {"nintendoentertainmentsystem", "nes"},
        {"snes", "snes"}, {"superfamicom", "snes"}, {"supernintendo", "snes"}, {"supernintendoentertainmentsystem", "snes"},
        {"switch", "switch"}, {"nintendoswitch", "switch"}, {"nx", "switch"},
        {"switch2", "switch"}, {"nintendoswitch2", "switch"}, {"nx2", "switch"},
        {"xbox", "xbox"}, {"xboxseries", "xbox"}, {"xboxseriesx", "xbox"}, {"xboxseriess", "xbox"}, {"xboxseriesxs", "xbox"}, {"xsx", "xbox"},
    };
    for (auto& m : map) if (l == m[0]) return m[1];
    return "";
}

bool console_code(const std::string& name) { return !console_alias(name).empty(); }

std::string xbox_alias(const std::string& folder_name) {
    if (pack_key(folder_name) == "secretsauce") return "Grand Theft Auto VI";   // the code-named folder in the Xbox Series pack
    return "";
}

/* A pack entry's game key: a game folder's name, or a loose game file's name without its extension. Notes, readmes
 * and other non-game files give "". */
static std::string entry_key(const Entry& e) {
    if (e.is_folder) { std::string a = xbox_alias(e.name); return pack_key(a.empty() ? e.name : a); }
    size_t dot = e.name.find_last_of('.');
    if (dot == std::string::npos || dot == 0) return "";
    std::string ext = lower_name(e.name.substr(dot + 1));
    static const char* skip[] = {"txt", "nfo", "md", "pdf", "jpg", "jpeg", "png", "url", "html", "htm", "exe", "sfv", "md5", "sha1", "dat", "xml", "json", "ini"};
    for (const char* x : skip) if (ext == x) return "";
    return pack_key(e.name.substr(0, dot));
}

static std::vector<std::string> words(const std::string& k) {
    std::vector<std::string> w; std::string c;
    for (char ch : k) { if (ch == ' ') { if (!c.empty()) w.push_back(c); c.clear(); } else c += ch; }
    if (!c.empty()) w.push_back(c);
    std::sort(w.begin(), w.end()); w.erase(std::unique(w.begin(), w.end()), w.end());
    return w;
}

/* Loose match of two pack keys: the same words in any order ("goldeneye 007" / "007 goldeneye"), or one side's words all in
 * the other's with only harmless extras ("mario golf" / "mario golf 64", "zelda wind waker" / "legend of zelda wind waker",
 * "pokemon yellow" / "pokemon yellow special pikachu"). An extra number never matches ("pokemon black" is not "... black 2"),
 * except 64, the console's own suffix. */
static bool loose_match(const std::string& a, const std::string& b) {
    std::vector<std::string> wa = words(a), wb = words(b);
    if (wa.empty() || wb.empty()) return false;
    if (wa == wb) return true;
    const std::vector<std::string>& sm = wa.size() <= wb.size() ? wa : wb;
    const std::vector<std::string>& lg = wa.size() <= wb.size() ? wb : wa;
    if (sm.size() < 2) return false;   // one word ("tetris") is too little to guess from
    if (!std::includes(lg.begin(), lg.end(), sm.begin(), sm.end())) return false;
    for (const std::string& w : lg) {
        if (std::binary_search(sm.begin(), sm.end(), w)) continue;
        bool digit = false;
        for (char c : w) if (std::isdigit((unsigned char)c)) digit = true;
        if (digit && w != "64") return false;
    }
    return true;
}

int pack_pick(const std::vector<std::string>& keys, const std::string& want) {
    if (want.empty()) return -1;
    for (size_t i = 0; i < keys.size(); ++i) if (keys[i] == want) return (int)i;
    /* Loose candidates: the one sharing the most words with `want` wins ("zelda ocarina of time master quest" beats "legend of zelda ocarina of
     * time" for the pack's "legend of zelda ocarina of time master quest"); two different candidates with the same overlap: do not guess. */
    int hit = -1;
    size_t best = 0;
    bool tie = false;
    const std::vector<std::string> ww = words(want);
    for (size_t i = 0; i < keys.size(); ++i) {
        if (keys[i].empty() || !loose_match(keys[i], want)) continue;
        const std::vector<std::string> wk = words(keys[i]);
        const size_t score = std::min(wk.size(), ww.size());
        if (hit < 0 || score > best) { hit = (int)i; best = score; tie = false; }
        else if (score == best && keys[(size_t)hit] != keys[i]) tie = true;
    }
    return tie ? -1 : hit;
}

/* Game Boy and Game Boy Color packs hold each other's games (Pokemon Red often sits in a GBC folder). */
std::vector<std::string> pack_consoles(const std::string& sys) {
    if (sys == "gb") return {"gb", "gbc"};
    if (sys == "gbc") return {"gbc", "gb"};
    return {sys};
}

std::vector<std::string> parse_links(const std::string& text) {
    std::vector<std::string> out;
    auto push = [&](const char* p, size_t len) {
        if (len < 10 || len > 80) return;
        for (size_t i = 0; i < len; ++i) { char c = p[i]; if (!(std::isalnum((unsigned char)c) || c == '_' || c == '-')) return; }
        std::string id(p, len);
        for (const std::string& s : out) if (s == id) return;
        out.push_back(std::move(id));
    };
    auto take = [&](size_t start) {   // read one id token starting at `start`
        size_t i = start;
        while (i < text.size()) { char c = text[i]; if (std::isalnum((unsigned char)c) || c == '_' || c == '-') ++i; else break; }
        push(text.data() + start, i - start);
    };
    size_t pos = 0;
    while (pos < text.size()) {   // ids inside Drive URLs, earliest marker first
        size_t a = text.find("folders/", pos);
        size_t b = text.find("folder/", pos);
        size_t c = text.find("embeddedfolderview?id=", pos);
        if (a == std::string::npos && b == std::string::npos && c == std::string::npos) break;
        if (a != std::string::npos && (b == std::string::npos || a < b) && (c == std::string::npos || a < c)) { take(a + 8); pos = a + 9; }
        else if (b != std::string::npos && (c == std::string::npos || b < c)) { take(b + 7); pos = b + 8; }
        else { take(c + 22); pos = c + 23; }   // strlen("embeddedfolderview?id=") == 22
    }
    size_t i = 0;
    while (i < text.size()) {   // bare ids: long tokens of id characters, not part of a URL (preceded by / or :)
        char c = text[i];
        if (!(std::isalnum((unsigned char)c) || c == '_' || c == '-')) { ++i; continue; }
        size_t j = i;
        while (j < text.size()) { char d = text[j]; if (std::isalnum((unsigned char)d) || d == '_' || d == '-') ++j; else break; }
        if (j - i >= 15 && (i == 0 || (text[i - 1] != '/' && text[i - 1] != ':'))) push(text.data() + i, j - i);
        i = j;
    }
    return out;
}

std::vector<std::string> links_split(const std::string& stored) { return parse_links(stored); }

std::string links_join(const std::vector<std::string>& ids) {
    std::string s;
    for (const std::string& id : ids) { if (!s.empty()) s += ' '; s += id; }
    return s;
}

int links_add(std::string* stored, const std::string& pasted, int* found) {
    std::vector<std::string> cur = links_split(*stored);
    std::vector<std::string> in = parse_links(pasted);
    if (found) *found = (int)in.size();
    int added = 0;
    for (const std::string& id : in) {
        bool dup = false;
        for (const std::string& c : cur) if (c == id) { dup = true; break; }
        if (!dup) { cur.push_back(id); ++added; }
    }
    *stored = links_join(cur);
    return added;
}

bool links_remove(std::string* stored, const std::string& id) {
    std::vector<std::string> cur = links_split(*stored), out;
    for (const std::string& c : cur) if (c != id) out.push_back(c);
    bool had = out.size() != cur.size();
    *stored = links_join(out);
    return had;
}

std::string link_label(const std::string& id) {
    if (id.size() <= 20) return id;
    return id.substr(0, 10) + "..." + id.substr(id.size() - 6);
}

bool parse_packs_json(const std::string& text, std::vector<std::string>* out) {
    if (out) out->clear();
    json::Value v;
    if (!json::parse(text, &v)) return false;
    const json::Value* arr = nullptr;
    if (v.is_array()) arr = &v;
    else if (v.is_object()) { const json::Value* p = v.get("packs"); if (p && p->is_array()) arr = p; }
    if (!arr) return false;
    std::set<std::string> seen;
    for (const json::Value& it : arr->a) {
        std::string id = it.is_object() ? it.str("id") : (it.is_string() ? it.s : std::string());
        if (!valid_id(id) || !seen.insert(id).second) continue;
        if (out) out->push_back(id);
    }
    return true;
}

#if defined(_WIN32)
/* QA only: RETROHUB_QA=1 + RETROHUB_GP_BASE=127.0.0.1:<port> sends every GamePack request (community list, Drive listings,
 * downloads) to a local plain-HTTP fake instead of GitHub / Google Drive. Loopback only; ignored otherwise. */
static bool qa_base(INTERNET_PORT* port) {
    const char* q = std::getenv("RETROHUB_QA");
    const char* b = std::getenv("RETROHUB_GP_BASE");
    if (!q || std::strcmp(q, "1") != 0 || !b || std::strncmp(b, "127.0.0.1:", 10) != 0) return false;
    int p = std::atoi(b + 10);
    if (p <= 0 || p > 65535) return false;
    *port = (INTERNET_PORT)p;
    return true;
}

/* Plain GET that returns the whole body (folder listings are small). */
static bool http_get(const std::wstring& host, const std::wstring& path, std::string* body, std::string* err) {
    HINTERNET ses = WinHttpOpen(L"RetroHub", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (!ses) { *err = "network unavailable"; return false; }
    bool ok = false;
    INTERNET_PORT qp = 0;
    bool qa = qa_base(&qp);
    HINTERNET con = WinHttpConnect(ses, qa ? L"127.0.0.1" : host.c_str(), qa ? qp : INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES, qa ? 0 : WINHTTP_FLAG_SECURE) : nullptr;
    if (req && WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(req, nullptr)) {
        DWORD status = 0, sz = sizeof status;
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &sz, nullptr);
        if (status != 200) *err = "server answered " + std::to_string(status);
        else {
            ok = true;
            for (;;) {
                std::vector<char> buf(64 * 1024);
                DWORD n = 0;
                if (!WinHttpReadData(req, buf.data(), (DWORD)buf.size(), &n)) { ok = false; *err = "download interrupted"; break; }
                if (n == 0) break;
                if (body->size() + n > (16u << 20)) { ok = false; *err = "listing too large"; break; }   // listings are small; never buffer a huge reply
                body->append(buf.data(), n);
            }
        }
    } else *err = "could not reach Google Drive";
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return ok;
}
#else
/* macOS: the same requests on plat::http (NSURLSession). */
typedef unsigned short INTERNET_PORT;

static bool qa_base(INTERNET_PORT* port) {
    const char* q = std::getenv("RETROHUB_QA");
    const char* b = std::getenv("RETROHUB_GP_BASE");
    if (!q || std::strcmp(q, "1") != 0 || !b || std::strncmp(b, "127.0.0.1:", 10) != 0) return false;
    int p = std::atoi(b + 10);
    if (p <= 0 || p > 65535) return false;
    *port = (INTERNET_PORT)p;
    return true;
}

/* Plain GET that returns the whole body (folder listings are small). */
static bool http_get(const std::wstring& host, const std::wstring& path, std::string* body, std::string* err) {
    INTERNET_PORT qp = 0;
    const bool qa = qa_base(&qp);
    plat::http::Request rq;
    rq.url = (qa ? "http://127.0.0.1:" + std::to_string(qp) : "https://" + winutil::to_utf8(host)) + winutil::to_utf8(path);
    rq.headers.push_back({"User-Agent", "RetroHub"});
    bool too_large = false;
    rq.on_data = [&](const char* d, size_t n) {
        if (body->size() + n > (16u << 20)) { too_large = true; return false; }   // listings are small; never buffer a huge reply
        body->append(d, n);
        return true;
    };
    plat::http::Response rs;
    const bool got = plat::http::perform(rq, &rs);
    if (too_large) { *err = "listing too large"; return false; }
    if (rs.status == 0) { *err = "could not reach Google Drive"; return false; }
    if (rs.status != 200) { *err = "server answered " + std::to_string(rs.status); return false; }
    if (!got) { *err = "download interrupted"; return false; }
    return true;
}
#endif

/* The shared community pack list: data/packs.json on GitHub (main branch, live). Every client fetches it, so a
 * link added there is installable for everyone without per-user setup. The last good list stays in memory; a
 * failed fetch (offline) keeps using it. Worker threads only (may do one HTTP fetch). */
static const wchar_t* kCommunityHost = L"raw.githubusercontent.com";
static const wchar_t* kCommunityPath = L"/fatty8me2/retrohub/main/data/packs.json";
static struct { std::mutex mu; std::vector<std::string> ids; std::chrono::steady_clock::time_point tried{}; bool tried_once = false; } CM;

static std::atomic<bool> g_recheck{false};
void request_recheck() {
    { std::lock_guard<std::mutex> lk(CM.mu); CM.tried_once = false; }   // the next index run refetches data/packs.json
    g_recheck = true;
}
bool take_recheck() { return g_recheck.exchange(false); }

static void community_fetch() {
    std::string body, err;
    if (!http_get(kCommunityHost, kCommunityPath, &body, &err)) return;
    std::vector<std::string> ids;
    if (!parse_packs_json(body, &ids)) return;
    std::lock_guard<std::mutex> lk(CM.mu); CM.ids = ids;
}

/* Every extra root: the community list first, then `user` links (de-duplicated). */
static void all_roots(const std::vector<std::string>& user, std::vector<std::string>* out) {
    bool need = false;
    {   // refetch at most every 10 minutes, so packs added to the list show up without a restart
        std::lock_guard<std::mutex> lk(CM.mu);
        auto t = std::chrono::steady_clock::now();
        need = !CM.tried_once || t - CM.tried >= std::chrono::minutes(10);
        if (need) { CM.tried = t; CM.tried_once = true; }
    }
    if (need) community_fetch();   // best effort: a failure keeps the previous list
    std::vector<std::string> merged;
    { std::lock_guard<std::mutex> lk(CM.mu); merged = CM.ids; }
    for (const std::string& id : user) {
        if (!valid_id(id)) continue;
        bool dup = false;
        for (const std::string& m : merged) if (m == id) { dup = true; break; }
        if (!dup) merged.push_back(id);
    }
    *out = std::move(merged);
}

bool list_folder(const std::string& folder_id, std::vector<Entry>* out) {
    if (out) out->clear();
    if (folder_id.empty()) return false;
    if (!valid_id(folder_id)) return false;
    std::string body, err;
    if (!http_get(L"drive.google.com", (L"/embeddedfolderview?id=" + W(folder_id)).c_str(), &body, &err)) return false;
    if (out) *out = parse_folder_html(body);
    return true;
}

/* A word ending in "bios": "BIOS", "ps2Bios", "gba_bios.bin", not "Biosphere" / "BioShock". */
static bool bios_name(const std::string& name) {
    std::string w;
    auto end_bios = [&] { return w.size() >= 4 && w.compare(w.size() - 4, 4, "bios") == 0; };
    for (char c : name) {
        unsigned char u = (unsigned char)c;
        if (std::isalnum(u)) w += (char)std::tolower(u);
        else { if (end_bios()) return true; w.clear(); }
    }
    return end_bios();
}

SubKind sub_kind(const std::string& name) {
    std::string l;   // lower case letters and digits only: "Super Nintendo" -> "supernintendo"
    std::vector<std::string> ws; std::string w;
    for (char c : name) {
        unsigned char u = (unsigned char)c;
        if (std::isalnum(u)) { l += (char)std::tolower(u); w += (char)std::tolower(u); }
        else if (!w.empty()) { ws.push_back(w); w.clear(); }
    }
    if (!w.empty()) ws.push_back(w);
    for (const char* x : {"emulat", "macosx", "plugin"}) if (l.find(x) != std::string::npos) return SubKind::Skip;
    if (bios_name(name)) return SubKind::Skip;   // "BIOS", "ps2Bios", "GBA BIOS" but not "Biosphere"
    for (const char* x : {"tools", "tool", "utilities", "utils", "programs", "saves", "cheats", "patches"}) if (l == x) return SubKind::Skip;
    if (!console_alias(name).empty()) return SubKind::Collection;   // "N64" inside the N64 folder, "Super Nintendo" inside SNES
    for (const char* x : {"roms", "rom", "games", "game", "nintendo", "sega", "sony", "all", "allgames", "allroms", "mygames", "romset", "fullset"})
        if (l == x) return SubKind::Collection;
    for (const std::string& x : ws)   // whole words only ("From Software" is not "roms")
        if (x == "roms" || x == "romset" || x == "romsets" || x == "megapack" || x == "fullset") return SubKind::Collection;
    return SubKind::Game;
}

bool flatten_console(const std::string& folder_id, const std::function<bool(const std::string&, std::vector<Entry>*)>& lister, std::vector<Entry>* out) {
    out->clear();
    std::vector<Entry> top;
    if (!lister(folder_id, &top)) return false;
    std::set<std::string> seen{folder_id};   // shortcuts can loop back: open each folder once
    std::function<void(const std::vector<Entry>&, int)> add = [&](const std::vector<Entry>& es, int depth) {
        for (const Entry& e : es) {
            if (!e.is_folder) { out->push_back(e); continue; }
            SubKind k = sub_kind(e.name);
            if (k == SubKind::Skip) continue;
            if (k == SubKind::Game) { out->push_back(e); continue; }
            if (depth >= 3 || !seen.insert(e.id).second) continue;   // too deep, or already opened: a collection is never itself a game
            std::vector<Entry> inner;
            if (lister(e.id, &inner)) add(inner, depth + 1);   // a collection that fails to list adds nothing (never a fake game named "ROMS")
        }
    };
    add(top, 1);
    return true;
}

bool list_console(const std::string& folder_id, std::vector<Entry>* out) {
    return flatten_console(folder_id, [](const std::string& id, std::vector<Entry>* o) { return list_folder(id, o); }, out);
}

/* The id of `sys`'s subfolder inside pack root `root_id` ("" when absent or on error). */
static std::string sys_subfolder(const std::string& root_id, const std::string& sys) {
    if (root_id.empty()) return "";
    std::vector<Entry> entries;
    if (!list_folder(root_id, &entries)) return "";
    for (const Entry& e : entries)
        if (e.is_folder && console_alias(e.name) == sys) return e.id;
    return "";
}

std::string match_game(const std::string& sys_short, const std::string& title, const std::vector<std::string>& roots) {
    std::string want = pack_key(title);
    if (want.empty()) return "";
    std::vector<std::string> sources;
    for (const std::string& c : pack_consoles(console_alias(sys_short))) {
        const char* sf = sys_folder(c);
        if (sf[0]) sources.push_back(sf);
        for (const std::string& r : roots) {
            std::string sub = sys_subfolder(r, c);
            if (!sub.empty()) sources.push_back(sub);
        }
    }
    std::vector<Entry> all; std::vector<std::string> keys;
    for (const std::string& s : sources) {
        std::vector<Entry> entries;
        if (!list_console(s, &entries)) continue;
        for (const Entry& e : entries) { all.push_back(e); keys.push_back(entry_key(e)); }
    }
    int i = pack_pick(keys, want);
    return i < 0 ? "" : all[(size_t)i].id;
}

bool list_files(const std::string& game_folder_id, std::vector<Entry>* out) {
    if (out) out->clear();
    std::vector<Entry> entries;
    if (!list_folder(game_folder_id, &entries)) return false;
    for (const Entry& e : entries)
        if (!e.is_folder) out->push_back(e);
    return true;
}

/* ---- pure helpers: Drive's big-file pages, ranges, messages ---- */

static std::string lower_str(std::string s) { for (char& c : s) c = (char)std::tolower((unsigned char)c); return s; }

static std::string url_enc(const std::string& v) {
    static const char* hex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : v) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c;
        else { o += '%'; o += hex[c >> 4]; o += hex[c & 15]; }
    }
    return o;
}

/* the value of attribute `attr` inside one tag's text ("" when absent) */
static std::string tag_attr(const std::string& tag, const std::string& attr) {
    std::string lt = lower_str(tag);
    size_t p = 0;
    for (;;) {
        p = lt.find(attr, p);
        if (p == std::string::npos) return "";
        bool left_ok = p > 0 && (lt[p - 1] == ' ' || lt[p - 1] == '\t' || lt[p - 1] == '\n' || lt[p - 1] == '\r');
        size_t q = p + attr.size();
        while (q < lt.size() && lt[q] == ' ') ++q;
        if (left_ok && q < lt.size() && lt[q] == '=') {
            ++q;
            while (q < lt.size() && lt[q] == ' ') ++q;
            if (q >= tag.size()) return "";
            char quote = tag[q];
            if (quote == '"' || quote == '\'') {
                size_t e = tag.find(quote, q + 1);
                return e == std::string::npos ? "" : decode_entities(tag.substr(q + 1, e - q - 1));
            }
            size_t e = q;
            while (e < tag.size() && tag[e] != ' ' && tag[e] != '>' && tag[e] != '/') ++e;
            return decode_entities(tag.substr(q, e - q));
        }
        p += attr.size();
    }
}

bool parse_confirm_form(const std::string& html, std::string* path_query) {
    std::string lh = lower_str(html);
    size_t f = lh.find("<form");
    while (f != std::string::npos) {
        size_t fe = lh.find('>', f);
        if (fe == std::string::npos) return false;
        std::string ftag = html.substr(f, fe - f + 1);
        size_t end = lh.find("</form>", fe);
        if (end == std::string::npos) end = html.size();
        std::string action = tag_attr(ftag, "action");
        if (action.find("download") != std::string::npos || lower_str(tag_attr(ftag, "id")).find("download") != std::string::npos) {
            std::string q;
            bool has_id = false;
            size_t i = lh.find("<input", fe);
            while (i != std::string::npos && i < end) {
                size_t ie = lh.find('>', i);
                if (ie == std::string::npos) break;
                std::string itag = html.substr(i, ie - i + 1);
                std::string ty = lower_str(tag_attr(itag, "type"));
                std::string name = tag_attr(itag, "name");
                if ((ty == "hidden" || ty.empty()) && !name.empty()) {
                    if (name == "id") has_id = true;
                    if (!q.empty()) q += '&';
                    q += url_enc(name) + "=" + url_enc(tag_attr(itag, "value"));
                }
                i = lh.find("<input", ie);
            }
            if (!has_id) return false;
            if (path_query) *path_query = "/download?" + q;   // always our own host: the action's host is ignored
            return true;
        }
        f = lh.find("<form", fe);
    }
    return false;
}

std::string drive_html_kind(const std::string& html) {
    std::string l = lower_str(html.substr(0, 400000));
    if (l.find("quota exceeded") != std::string::npos || l.find("too many users have viewed or downloaded") != std::string::npos ||
        l.find("download quota") != std::string::npos || l.find("downloaded this file too many") != std::string::npos) return "quota";
    if (l.find("download-form") != std::string::npos || l.find("scan this file for viruses") != std::string::npos ||
        l.find("can't scan this file") != std::string::npos || l.find("can&#39;t scan this file") != std::string::npos) return "confirm";
    if (l.find("servicelogin") != std::string::npos || l.find("accounts.google.com") != std::string::npos || l.find("you need access") != std::string::npos ||
        l.find("request access") != std::string::npos) return "signin";
    return "";
}

bool parse_content_range(const std::string& v, uint64_t* start, uint64_t* end, uint64_t* total) {
    unsigned long long a = 0, b = 0, t = 0;
    char star = 0;
    if (std::sscanf(v.c_str(), " bytes %llu-%llu/%llu", &a, &b, &t) == 3) {}
    else if (std::sscanf(v.c_str(), " bytes %llu-%llu/%c", &a, &b, &star) == 3 && star == '*') t = 0;
    else return false;
    if (b < a) return false;
    if (start) *start = a;
    if (end) *end = b;
    if (total) *total = t;
    return true;
}

std::string friendly_error(const std::string& raw) {
    if (raw.empty()) return "Something went wrong. Please try again.";
    if (raw == "cancelled") return "Cancelled.";
    if (raw.back() == '.' && raw.size() > 24 && raw.find(' ') != std::string::npos && std::isupper((unsigned char)raw[0])) return raw;   // already a plain sentence
    const char* quota = "The shared pack is busy (its download limit was reached). Try again later, usually within a day.";
    if (raw == "quota") return quota;
    if (raw == "signin") return "The shared pack is no longer public. Ask whoever shares it to share it again.";
    if (raw == "network unavailable" || raw == "could not reach Google Drive")
        return "RetroHub could not reach the shared pack. Check your internet connection and try again.";
    if (raw == "download interrupted" || raw == "download incomplete")
        return "The connection dropped while downloading. Try again: it continues where it stopped.";
    if (raw == "disk write failed" || raw.rfind("cannot write", 0) == 0)
        return "RetroHub could not save the game files. Check that the disk is not full and the games folder is writable.";
    if (raw.rfind("server answered ", 0) == 0) {
        int code = std::atoi(raw.c_str() + 16);
        if (code == 404 || code == 410) return "This game's file was removed from the shared folder. Ask the owner to add it again.";
        if (code == 403 || code == 429) return quota;
        if (code >= 500) return "The shared pack's server is having trouble right now. Try again in a few minutes.";
        return "The shared pack refused the download (error " + std::to_string(code) + "). Try again later.";
    }
    if (raw.find("quota or permission") != std::string::npos) return quota;
    if (raw == "this console is not in the shared pack") return "The shared packs have no games for this console.";
    if (raw == "not in the shared pack") return "This game is no longer in the shared pack.";
    if (raw == "could not list the shared pack" || raw == "could not list the game's files")
        return "RetroHub could not read the shared pack. Check your internet connection and try again.";
    if (raw == "the shared copy has no files") return "The shared copy of this game has no files in it. Ask the owner to check the folder.";
    if (raw == "bad file id") return "The shared file's link looks damaged. Ask the owner to share it again.";
    return "Something went wrong (" + raw + "). Please try again.";
}

std::string fmt_size(uint64_t b) {
    char t[32];
    if (b >= (1ull << 30)) std::snprintf(t, sizeof t, "%.1f GB", b / 1073741824.0);
    else if (b >= (1ull << 20) * 10) std::snprintf(t, sizeof t, "%.0f MB", b / 1048576.0);
    else if (b >= (1ull << 20)) std::snprintf(t, sizeof t, "%.1f MB", b / 1048576.0);
    else if (b > 0 && b < 1024) return "under 1 KB";
    else std::snprintf(t, sizeof t, "%.0f KB", b / 1024.0);
    return t;
}

std::string fmt_eta(double s) {
    if (!(s > 0) || s > 99.0 * 3600) return "";
    char t[48];
    if (s < 5) return "almost done";
    if (s < 90) { std::snprintf(t, sizeof t, "about %d sec left", (int)(s / 5 + 0.5) * 5); return t; }
    if (s < 3600) { std::snprintf(t, sizeof t, "about %d min left", (int)(s / 60.0 + 0.5)); return t; }
    int m = (int)(s / 60.0 + 0.5);
    std::snprintf(t, sizeof t, "%d h %d min left", m / 60, m % 60);
    return t;
}

std::string fmt_rate(double r) {
    if (!(r > 0)) return "";
    char t[32];
    if (r >= 1048576.0) std::snprintf(t, sizeof t, "%.1f MB/s", r / 1048576.0);
    else std::snprintf(t, sizeof t, "%.0f KB/s", r / 1024.0);
    return t;
}

void SpeedMeter::add(double t, uint64_t bytes) {
    if (!have_ || bytes < b_) { have_ = true; t_ = t; b_ = bytes; rate_ = 0; return; }
    double dt = t - t_;
    if (dt < 0.5) return;   // sample at most twice a second
    double inst = (double)(bytes - b_) / dt;
    rate_ = rate_ > 0 ? rate_ * 0.8 + inst * 0.2 : inst;
    t_ = t;
    b_ = bytes;
}

/* ---- the transfer ---- */

static std::map<std::string, uint64_t> g_sizes;   // file id -> bytes (probed once)
static std::mutex g_sizes_mu;

#if defined(_WIN32)
/* One Drive download request, following the big-file confirm page. probe_only: stop after the headers and report the size. */
static bool fetch_file(const std::string& file_id, const std::string& out_path, std::atomic<uint64_t>* got, std::atomic<uint64_t>* total,
                       std::atomic<bool>* stop, std::string* err, bool probe_only, uint64_t* size_out) {
    if (!valid_id(file_id)) { *err = "bad file id"; return false; }
    HINTERNET ses = WinHttpOpen(L"RetroHub", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (!ses) { *err = "network unavailable"; return false; }
    bool ok = false;
    std::wstring part = W(out_path + ".part");   // written here, renamed over out_path only once complete
    INTERNET_PORT qp = 0;
    const bool qa = qa_base(&qp);
    HINTERNET con = WinHttpConnect(ses, qa ? L"127.0.0.1" : L"drive.usercontent.google.com", qa ? qp : INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!con) { WinHttpCloseHandle(ses); *err = "network unavailable"; return false; }
    std::string pq = "/download?id=" + file_id + "&export=download&confirm=t";
    bool dropped_part = false;
    for (int attempt = 0; attempt < 4; ++attempt) {
        uint64_t offset = 0;
        if (!probe_only) {
            WIN32_FILE_ATTRIBUTE_DATA d{};
            if (GetFileAttributesExW(part.c_str(), GetFileExInfoStandard, &d)) offset = ((uint64_t)d.nFileSizeHigh << 32) | d.nFileSizeLow;
        }
        HINTERNET req = WinHttpOpenRequest(con, L"GET", W(pq).c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, qa ? 0 : WINHTTP_FLAG_SECURE);
        if (!req) { *err = "network unavailable"; break; }
        std::wstring hdr = offset ? L"Range: bytes=" + std::to_wstring(offset) + L"-" : L"";
        bool sent = WinHttpSendRequest(req, hdr.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : hdr.c_str(), hdr.empty() ? 0 : (DWORD)-1L, nullptr, 0, 0, 0) &&
                    WinHttpReceiveResponse(req, nullptr);
        if (!sent) { *err = "could not reach Google Drive"; WinHttpCloseHandle(req); break; }
        DWORD status = 0, sz = sizeof status;
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &sz, nullptr);
        wchar_t lenb[32] = {0};
        sz = sizeof lenb;
        uint64_t clen = 0;
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH, nullptr, lenb, &sz, nullptr)) clen = (uint64_t)_wtoi64(lenb);
        wchar_t ctype[128] = {0};
        sz = sizeof ctype;
        const bool html = WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_TYPE, nullptr, ctype, &sz, nullptr) && wcsstr(ctype, L"text/html");
        wchar_t crange[96] = {0};
        sz = sizeof crange;
        uint64_t r0 = 0, r1 = 0, rt = 0;
        const bool have_range = status == 206 && WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_RANGE, nullptr, crange, &sz, nullptr) &&
                                parse_content_range(std::string(crange, crange + wcslen(crange)), &r0, &r1, &rt);
        auto read_page = [&]() {   // the (small) HTML answer
            std::string page;
            std::vector<char> b(16 * 1024);
            DWORD n = 0;
            while (page.size() < (512u << 10) && WinHttpReadData(req, b.data(), (DWORD)b.size(), &n) && n) page.append(b.data(), n);
            return page;
        };
        if (status == 416 && offset && !dropped_part) {   // the partial file does not fit the server's copy: start over
            DeleteFileW(part.c_str());
            dropped_part = true;
            WinHttpCloseHandle(req);
            continue;
        }
        if (html || status == 403 || status == 429) {
            std::string page = read_page();
            WinHttpCloseHandle(req);
            std::string kind = drive_html_kind(page);
            std::string next;
            if ((kind == "confirm" || kind.empty()) && attempt < 3 && parse_confirm_form(page, &next) && next != pq) { pq = next; continue; }
            if (kind == "quota" || status == 429 || status == 403) *err = kind == "signin" ? "signin" : "quota";
            else if (kind == "signin") *err = "signin";
            else if (status != 200 && status != 206) *err = "server answered " + std::to_string(status);
            else *err = "quota";
            break;
        }
        if (status != 200 && status != 206) { *err = "server answered " + std::to_string(status); WinHttpCloseHandle(req); break; }
        const bool resume = status == 206 && have_range && r0 == offset;
        const uint64_t full = resume ? (rt ? rt : offset + clen) : clen;   // the whole file's size
        if (probe_only) {
            if (size_out) *size_out = full;
            ok = true;
            WinHttpCloseHandle(req);   // headers are enough: the body is never read
            break;
        }
        if (total) *total = full;
        uint64_t mine = resume ? offset : 0;
        if (got) *got = mine;
        HANDLE f = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, resume ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) { *err = "cannot write " + out_path; WinHttpCloseHandle(req); break; }
        if (resume) SetFilePointer(f, 0, nullptr, FILE_END);
        std::vector<char> buf(64 * 1024);
        ok = true;
        bool cancelled = false;
        for (;;) {
            if (stop && stop->load()) { ok = false; cancelled = true; *err = "cancelled"; break; }
            DWORD n = 0;
            if (!WinHttpReadData(req, buf.data(), (DWORD)buf.size(), &n)) { ok = false; *err = "download interrupted"; break; }
            if (n == 0) break;
            DWORD w = 0;
            if (!WriteFile(f, buf.data(), n, &w, nullptr) || w != n) { ok = false; *err = "disk write failed"; break; }
            mine += n;
            if (got) *got += n;
        }
        CloseHandle(f);
        WinHttpCloseHandle(req);
        if (ok && full && mine != full) { ok = false; *err = "download incomplete"; }
        if (ok && !MoveFileExW(part.c_str(), W(out_path).c_str(), MOVEFILE_REPLACE_EXISTING)) { ok = false; *err = "cannot write " + out_path; }
        if (!ok && (cancelled || *err == "disk write failed")) DeleteFileW(part.c_str());   // an interrupted network keeps the .part for a resume
        break;
    }
    WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return ok;
}
#else
/* macOS: one Drive download request on plat::http, following the big-file confirm page (same flow as the Windows code above). */
static bool fetch_file(const std::string& file_id, const std::string& out_path, std::atomic<uint64_t>* got, std::atomic<uint64_t>* total,
                       std::atomic<bool>* stop, std::string* err, bool probe_only, uint64_t* size_out) {
    if (!valid_id(file_id)) { *err = "bad file id"; return false; }
    bool ok = false;
    const fs::path part = P(out_path + ".part");   // written here, renamed over out_path only once complete
    INTERNET_PORT qp = 0;
    const bool qa = qa_base(&qp);
    const std::string base = qa ? "http://127.0.0.1:" + std::to_string(qp) : std::string("https://drive.usercontent.google.com");
    std::string pq = "/download?id=" + file_id + "&export=download&confirm=t";
    bool dropped_part = false;
    for (int attempt = 0; attempt < 4; ++attempt) {
        uint64_t offset = 0;
        if (!probe_only) {
            std::error_code ec;
            const auto sz = fs::file_size(part, ec);
            if (!ec) offset = (uint64_t)sz;
        }
        plat::http::Request rq;
        rq.url = base + pq;
        rq.headers.push_back({"User-Agent", "RetroHub"});
        if (offset) rq.headers.push_back({"Range", "bytes=" + std::to_string(offset) + "-"});
        plat::http::Response rs;
        std::string page;
        FILE* f = nullptr;
        bool decided = false, is_page = false, stopped_probe = false, cancelled = false, write_failed = false;
        uint64_t mine = 0, full = 0;
        bool resume = false;
        auto header = [&](const char* k) { auto it = rs.headers.find(k); return it == rs.headers.end() ? std::string() : it->second; };
        auto classify = [&]() {   // from the response headers (they arrive before the first body byte)
            const std::string ct = header("content-type");
            is_page = ct.find("text/html") != std::string::npos || rs.status == 403 || rs.status == 429 || rs.status == 416;
            const uint64_t clen = (uint64_t)std::strtoull(header("content-length").c_str(), nullptr, 10);
            uint64_t r0 = 0, r1 = 0, rt = 0;
            const bool have_range = rs.status == 206 && parse_content_range(header("content-range"), &r0, &r1, &rt);
            resume = rs.status == 206 && have_range && r0 == offset;
            full = resume ? (rt ? rt : offset + clen) : clen;   // the whole file's size
        };
        rq.on_data = [&](const char* d, size_t n) {
            if (!decided) {
                decided = true;
                classify();
                if (!is_page && rs.status != 200 && rs.status != 206) return false;   // an error status: its body is not wanted
                if (!is_page) {
                    if (probe_only) { stopped_probe = true; return false; }   // headers are enough: the body is never read
                    if (total) *total = full;
                    mine = resume ? offset : 0;
                    if (got) *got = mine;
                    f = plat::fopen_path(part, resume ? "ab" : "wb");
                    if (!f) { write_failed = true; return false; }
                }
            }
            if (is_page) { if (page.size() < (512u << 10)) page.append(d, n); return true; }
            if (stop && stop->load()) { cancelled = true; return false; }
            if (std::fwrite(d, 1, n, f) != n) { write_failed = true; return false; }
            mine += n;
            if (got) *got += n;
            return true;
        };
        const bool done = plat::http::perform(rq, &rs);
        if (f) { std::fclose(f); f = nullptr; }
        if (!decided && rs.status) classify();   // no body at all (empty file, 416, a HEAD-like answer)
        if (rs.status == 0) { *err = "could not reach Google Drive"; break; }
        if (rs.status == 416 && offset && !dropped_part) {   // the partial file does not fit the server's copy: start over
            std::error_code ec;
            fs::remove(part, ec);
            dropped_part = true;
            continue;
        }
        if (is_page || rs.status == 403 || rs.status == 429) {
            std::string kind = drive_html_kind(page);
            std::string next;
            if ((kind == "confirm" || kind.empty()) && attempt < 3 && parse_confirm_form(page, &next) && next != pq) { pq = next; continue; }
            if (kind == "quota" || rs.status == 429 || rs.status == 403) *err = kind == "signin" ? "signin" : "quota";
            else if (kind == "signin") *err = "signin";
            else if (rs.status != 200 && rs.status != 206) *err = "server answered " + std::to_string(rs.status);
            else *err = "quota";
            break;
        }
        if (rs.status != 200 && rs.status != 206) { *err = "server answered " + std::to_string(rs.status); break; }
        if (probe_only) {
            if (size_out) *size_out = full;
            ok = true;
            break;
        }
        if (cancelled) { *err = "cancelled"; std::error_code ec; fs::remove(part, ec); break; }
        if (write_failed) { *err = "disk write failed"; std::error_code ec; fs::remove(part, ec); break; }
        if (!decided) {   // an empty 200: nothing to write, but an empty file is still a file
            if (total) *total = full;
            f = plat::fopen_path(part, "wb");
            if (!f) { *err = "cannot write " + out_path; break; }
            std::fclose(f);
            mine = 0;
        } else if (!done) { *err = "download interrupted"; break; }   // an interrupted network keeps the .part for a resume
        (void)stopped_probe;
        if (full && mine != full) { *err = "download incomplete"; break; }
        std::error_code ec;
        fs::rename(part, P(out_path), ec);   // replaces an existing file
        if (ec) { *err = "cannot write " + out_path; break; }
        ok = true;
        break;
    }
    return ok;
}
#endif

#if defined(_WIN32)
static void plat_sleep(unsigned ms) { Sleep(ms); }
#else
static void plat_sleep(unsigned ms) { plat::sleep_ms(ms); }
#endif

bool download_file(const std::string& file_id, const std::string& out_path,
                   std::atomic<uint64_t>* got, std::atomic<uint64_t>* total,
                   std::atomic<bool>* stop, std::string* err) {
    std::string e;
    for (int tries = 0; tries < 3; ++tries) {   // a dropped connection continues from the .part a couple of times before giving up
        e.clear();
        if (fetch_file(file_id, out_path, got, total, stop, &e, false, nullptr)) return true;
        if (e != "download interrupted" && e != "could not reach Google Drive") break;
        if (stop && stop->load()) { e = "cancelled"; break; }
        for (int i = 0; i < 10 && !(stop && stop->load()); ++i) plat_sleep(100 * (tries + 1));
    }
    *err = e;
    return false;
}

uint64_t file_size(const std::string& file_id) {
    { std::lock_guard<std::mutex> lk(g_sizes_mu); auto it = g_sizes.find(file_id); if (it != g_sizes.end()) return it->second; }
    uint64_t sz = 0;
    std::string e;
    if (!fetch_file(file_id, "", nullptr, nullptr, nullptr, &e, true, &sz)) return 0;
    std::lock_guard<std::mutex> lk(g_sizes_mu);
    g_sizes[file_id] = sz;
    return sz;
}

std::string pack_hint(const std::string& name) {
    std::string n = name;
    size_t dot = n.find_last_of('.');
    if (dot != std::string::npos && dot > 0) {
        static const char* exts[] = {"zip", "7z", "rar", "z64", "n64", "v64", "gba", "gb", "gbc", "nds", "iso", "rvz", "cue", "bin", "chd", "gcm", "ciso",
                                     "wbfs", "3ds", "cia", "wua", "wud", "wux", "nes", "sfc", "smc", "pbp", "gcz", "ndd", "cso", "cci", "cxi", "3dsx", "img", "m3u",
                                     "nsp", "xci", "nsz", "xcz"};   // every format the library opens: "Game.cso" is titled "Game"
        std::string ext = lower_name(n.substr(dot + 1));
        for (const char* x : exts) if (ext == x) { n.erase(dot); break; }
    }
    while (!n.empty() && n.back() == ' ') n.pop_back();
    return n;
}

std::string display_title(const std::string& name) {
    std::string n = pack_hint(name);
    std::string o; int depth = 0;
    for (char ch : n) {
        if (ch == '(' || ch == '[') { ++depth; continue; }
        if (ch == ')' || ch == ']') { if (depth > 0) --depth; continue; }
        if (depth) continue;
        o += ch == '_' ? ' ' : ch;
    }
    auto tidy = [](const std::string& s) {
        std::string r;
        for (char c : s) { if (c == ' ' || c == '\t') { if (!r.empty() && r.back() != ' ') r += ' '; } else r += c; }
        while (!r.empty() && (r.back() == ' ' || r.back() == '-')) r.pop_back();
        size_t b = 0; while (b < r.size() && r[b] == ' ') ++b;
        return r.substr(b);
    };
    o = tidy(o);
    size_t c = o.find(", The");
    while (c != std::string::npos) {
        size_t e = c + 5;
        if (e == o.size() || o[e] == ' ') { o = "The " + o.substr(0, c) + o.substr(e); break; }
        c = o.find(", The", c + 1);
    }
    return tidy(o);
}

std::vector<hubui::fg::Ghost> pack_only_ghosts(const std::vector<hubui::fg::Owned>& mine,
                                               const std::vector<hubui::fg::Ghost>& friend_ghosts,
                                               const std::vector<PackGame>& pack, size_t room) {
    std::map<std::string, std::vector<std::string>> own_keys, fr_keys, add_keys;   // sys -> pack keys
    for (const auto& o : mine) own_keys[o.sys].push_back(pack_key(o.title));
    for (const auto& g : friend_ghosts) fr_keys[g.sys].push_back(pack_key(g.title));
    auto covered = [&](std::map<std::string, std::vector<std::string>>& m, const PackGame& p) {
        std::vector<std::string> keys;
        for (const std::string& c : pack_consoles(p.sys)) { auto it = m.find(c); if (it != m.end()) keys.insert(keys.end(), it->second.begin(), it->second.end()); }
        return pack_pick(keys, p.key) >= 0;
    };
    std::vector<hubui::fg::Ghost> out;
    std::set<std::string> ids;
    for (const PackGame& p : pack) {
        if (out.size() >= room) break;
        if (p.sys.empty() || p.title.empty() || p.key.empty()) continue;
        if (covered(own_keys, p) || covered(fr_keys, p) || covered(add_keys, p)) continue;
        hubui::fg::Ghost g;
        g.id = hubui::fg::identity(p.sys, "", p.title);
        if (!ids.insert(g.id).second) continue;
        g.sys = p.sys; g.title = p.title; g.hint = p.hint;
        add_keys[p.sys].push_back(p.key);
        out.push_back(std::move(g));
    }
    auto low = [](std::string s) { for (auto& c : s) c = (char)std::tolower((unsigned char)c); return s; };
    std::sort(out.begin(), out.end(), [&](const hubui::fg::Ghost& a, const hubui::fg::Ghost& b) {
        std::string x = low(a.title), y = low(b.title);
        return x != y ? x < y : a.id < b.id;
    });
    return out;
}

#if defined(_WIN32)
#define GP_SEP "\\"
#else
#define GP_SEP "/"
#endif
std::string pack_root() { return hub::data_dir() + "gamepack" GP_SEP; }

bool installed(const std::string& sys_short, const std::string& title) {
    if (sys_short.empty()) return false;
    fs::path d = P(pack_root()) / sys_short / safe_name(title);
    std::error_code ec;   // the marker is written only when every file finished: a cancelled install can be retried
    return fs::is_regular_file(d / "gamepack.done", ec);
}

std::string installed_folder_title(const std::string& path, const std::string& root) {
    auto norm = [](std::string s) { for (char& c : s) { if (c == '/') c = '\\'; } return s; };
    auto low = [](unsigned char c) { return (char)std::tolower(c); };
    std::string p = norm(path), r = norm(root);
    if (r.empty()) return "";
    if (r.back() != '\\') r += '\\';
    if (p.size() <= r.size()) return "";
    for (size_t i = 0; i < r.size(); ++i) if (low((unsigned char)p[i]) != low((unsigned char)r[i])) return "";
    std::string rest = p.substr(r.size());   // <console>\<game folder>\...
    size_t a = rest.find('\\');
    if (a == std::string::npos || a == 0) return "";
    size_t b = rest.find('\\', a + 1);
    if (b == std::string::npos || b == a + 1) return "";   // a file straight in the console folder is not an installed game
    return rest.substr(a + 1, b - a - 1);
}

std::string installed_folder_console(const std::string& path, const std::string& root) {
    std::string t = installed_folder_title(path, root);
    if (t.empty()) return "";
    auto norm = [](std::string s) { for (char& c : s) { if (c == '/') c = '\\'; } return s; };
    std::string p = norm(path), r = norm(root);
    if (!r.empty() && r.back() != '\\') r += '\\';
    std::string rest = p.substr(r.size());
    return rest.substr(0, rest.find('\\'));
}

std::vector<hubui::fg::Owned> pack_owned_aliases(const hub::GameEntry& e, const std::string& root) {
    std::vector<hubui::fg::Owned> v;
    std::string t = installed_folder_title(e.path, root), c = installed_folder_console(e.path, root);
    if (t.empty() || c.empty()) return v;
    v.push_back({c, e.key, e.catalog_id, t});
    return v;
}

/* ------------------------------------------------------------------ */
/* pack index: which games are installable (built-in pack + extra roots) */
/* ------------------------------------------------------------------ */

static long long now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

static struct {
    std::mutex mu;
    std::map<std::string, int> state;   // sys -> 0 pending, 1 ok (membership known), 2 failed
    std::map<std::string, std::set<std::string>> titles;   // sys -> normalized game folder names
    std::map<std::string, bool> extra;   // sys -> an extra root has this console
    std::map<std::string, std::map<std::string, std::string>> games;   // sys -> pack key -> display title
    std::map<std::string, std::map<std::string, std::string>> hints;   // sys -> pack key -> entry name without extension
    unsigned epoch = 0;                 // bumps when `games` grew
    long long last_ms = 0;
    bool finished = true;               // the job in `th` has ended (mu)
    std::atomic<bool> stop{false};      // index_shutdown(): the job stops between listings
    std::thread th;
} IX;

void index_refresh(const std::vector<std::string>& roots) {
    bool run = false;
    {
        std::lock_guard<std::mutex> lk(IX.mu);
        if (IX.th.joinable() && !IX.finished) return;   // one job at a time
        if (IX.th.joinable()) IX.th.join();             // the previous job ended: reclaim its thread
        IX.finished = false;
        IX.last_ms = now_ms();
        run = true;
    }
    if (!run) return;
    IX.th = std::thread([roots] {
        std::vector<std::string> all;   // community packs (fetched if not known yet) + the user's extra roots
        all_roots(roots, &all);
        auto list_into = [&](const char* folder_id, const std::string& sys) {
            if (!folder_id || !folder_id[0] || IX.stop.load()) return false;
            std::vector<Entry> entries;
            if (!list_console(folder_id, &entries)) return false;
            std::lock_guard<std::mutex> lk(IX.mu);
            for (const Entry& e : entries) {
                std::string k = entry_key(e);
                if (k.empty()) continue;
                IX.titles[sys].insert(k);
                if (bios_name(e.name)) continue;   // a BIOS folder / file is not a game ("BioShock" is)
                std::string t = e.is_folder ? xbox_alias(e.name) : std::string();
                if (t.empty()) t = display_title(e.name);
                if (t.empty()) continue;
                auto& m = IX.games[sys];
                if (m.find(k) == m.end()) { m[k] = t; IX.hints[sys][k] = pack_hint(e.name); ++IX.epoch; }
            }
            return true;
        };
        static const char* builtin[] = {"n64", "gc", "gba", "gbc", "nds", "ps1", "switch"};
        for (const char* s : builtin) {   // the built-in pack first: its consoles are known even before any listing
            { std::lock_guard<std::mutex> lk(IX.mu); IX.state[s] = 0; }
            bool ok = list_into(sys_folder(s), s);
            { std::lock_guard<std::mutex> lk(IX.mu); IX.state[s] = ok ? 1 : 2; }
        }
        for (const std::string& root : all) {   // extra roots: same layout as the built-in pack (a subfolder per console)
            if (IX.stop.load()) break;
            std::vector<Entry> entries;
            if (!list_folder(root, &entries)) continue;
            for (const Entry& e : entries) {
                if (!e.is_folder) continue;
                std::string sys = console_alias(e.name);
                if (sys.empty()) continue;
                { std::lock_guard<std::mutex> lk(IX.mu); IX.extra[sys] = true; }
                if (list_into(e.id.c_str(), sys)) {
                    std::lock_guard<std::mutex> lk(IX.mu); IX.state[sys] = 1;   // a listed extra root makes the console known even if the built-in listing failed
                } else {
                    std::lock_guard<std::mutex> lk(IX.mu); IX.state[sys] = 2;
                }
            }
        }
        std::lock_guard<std::mutex> lk(IX.mu); IX.finished = true; ++IX.epoch;
    });
}

void index_shutdown() {   // app exit: stop the job and join it (it ends between listings)
    IX.stop = true;
    std::thread th;
    { std::lock_guard<std::mutex> lk(IX.mu); if (IX.th.joinable()) th = std::move(IX.th); }
    if (th.joinable()) th.join();
}

long long index_last_attempt_ms() {
    std::lock_guard<std::mutex> lk(IX.mu);
    return IX.last_ms;
}

IndexState index_state(const std::string& sys_short) {
    std::lock_guard<std::mutex> lk(IX.mu);
    auto it = IX.state.end();
    for (const std::string& c : pack_consoles(sys_short)) {   // a Game Boy game can be known through the GBC pack
        auto f = IX.state.find(c);
        if (f != IX.state.end() && (it == IX.state.end() || f->second == 1)) it = f;
    }
    if (it == IX.state.end()) return IndexState::Unknown;   // no source known for this console
    if (it->second == 1) return IndexState::Ready;
    if (IX.th.joinable() && !IX.finished) return IndexState::Checking;
    return IndexState::Unknown;   // failed (or pending with no job running): membership unknown
}

bool index_has(const std::string& sys_short, const std::string& title) {
    std::string want = pack_key(title);
    if (want.empty()) return false;
    std::lock_guard<std::mutex> lk(IX.mu);
    std::vector<std::string> keys;
    for (const std::string& c : pack_consoles(sys_short)) {
        auto it = IX.state.find(c);
        if (it == IX.state.end() || it->second != 1) continue;
        auto t = IX.titles.find(c);
        if (t != IX.titles.end()) keys.insert(keys.end(), t->second.begin(), t->second.end());
    }
    return pack_pick(keys, want) >= 0;
}

std::vector<PackGame> index_games() {
    std::vector<PackGame> v;
    std::lock_guard<std::mutex> lk(IX.mu);
    for (const auto& s : IX.games) {
        const auto h = IX.hints.find(s.first);
        for (const auto& g : s.second) {
            std::string hint;
            if (h != IX.hints.end()) { auto f = h->second.find(g.first); if (f != h->second.end()) hint = f->second; }
            v.push_back({s.first, g.second, g.first, hint});
        }
    }
    return v;
}

unsigned index_epoch() { std::lock_guard<std::mutex> lk(IX.mu); return IX.epoch; }

void index_test_set(const std::vector<PackGame>& games) {
    std::lock_guard<std::mutex> lk(IX.mu);
    IX.games.clear();
    IX.hints.clear();
    for (const PackGame& g : games) { IX.games[g.sys][g.key] = g.title; if (!g.hint.empty()) IX.hints[g.sys][g.key] = g.hint; IX.titles[g.sys].insert(g.key); IX.state[g.sys] = 1; }
    ++IX.epoch;
}

bool index_source(const std::string& sys_short) {
    for (const std::string& c : pack_consoles(sys_short)) {
        if (sys_folder(c)[0]) return true;
        std::lock_guard<std::mutex> lk(IX.mu);
        auto it = IX.extra.find(c);
        if (it != IX.extra.end() && it->second) return true;
    }
    return false;
}

/* ------------------------------------------------------------------ */
/* background install job                                              */
/* ------------------------------------------------------------------ */

std::string staging_root() { return hub::data_dir() + "gamepack-tmp" GP_SEP; }
std::string install_dir(const std::string& sys_short, const std::string& title) { return S(P(pack_root()) / sys_short / safe_name(title)); }

/* ---- Xbox Series pack games (see gamepack.h) ---- */
static bool xbox_noise_exe(const std::string& lname) {
    for (const char* x : {"setup", "unins", "vc_redist", "vcredist", "dxsetup", "dxwebsetup", "directx", "dotnet", "oalinst", "crashpad", "crashreport", "uninstall"})
        if (lname.rfind(x, 0) == 0) return true;
    return lname.find("redist") != std::string::npos;
}

std::string xbox_setup_exe(const std::string& game_dir) {
    std::error_code ec;
    for (fs::directory_iterator it(P(game_dir), ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        std::string n = lower_name(S(it->path().filename()));
        if (n.size() > 8 && n.rfind("setup", 0) == 0 && n.compare(n.size() - 4, 4, ".exe") == 0) return S(it->path());
        if (n == "setup.exe") return S(it->path());
    }
    return "";
}

std::string xbox_game_dir(const std::string& game_dir) { return S(P(game_dir) / "Game"); }

static std::string xbox_find_launcher(const std::string& dir);

std::string xbox_launcher_exe(const std::string& game_dir) {
    std::error_code ec;
    {   // an explicit launcher.txt: first line, absolute or relative to the game folder
        std::ifstream f(P(game_dir) / "launcher.txt", std::ios::binary);
        std::string line;
        if (f && std::getline(f, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) line.pop_back();
            if (!line.empty()) {
                fs::path p = P(line);
                if (p.is_relative()) p = P(game_dir) / p;
                if (fs::is_regular_file(p, ec)) return S(p);
            }
        }
    }
    return xbox_find_launcher(xbox_game_dir(game_dir));
}

/* The best "americas ... launcher" exe under `dir` (4 folders deep at most), "" when there is none. */
static std::string xbox_find_launcher(const std::string& dir) {
    std::error_code ec;
    const fs::path root = P(dir);
    std::string best;
    int best_score = 0;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        if (it.depth() > 4) { it.disable_recursion_pending(); continue; }
        if (!it->is_regular_file(ec)) continue;
        std::string n = lower_name(S(it->path().filename()));
        if (n.size() < 5 || n.compare(n.size() - 4, 4, ".exe") != 0 || xbox_noise_exe(n)) continue;
        int score = (n.find("americas") != std::string::npos ? 2 : 0) + (n.find("launch") != std::string::npos ? 1 : 0);
        if (n.find("americas") != std::string::npos && n.find("launch") == std::string::npos) score = 2;
        if (score > best_score || (score == best_score && score > 0 && it.depth() < 1)) { best_score = score; best = S(it->path()); }
    }
    return best_score > 0 ? best : "";
}

hub::GameEntry xbox_entry(const std::string& game_dir, const std::string& title) {
    hub::GameEntry e;
    e.system = hub::System::Xbox;
    e.title = title;
    std::string slug;
    for (char c : title) { unsigned char u = (unsigned char)c; if (std::isalnum(u)) slug += (char)std::tolower(u); else if (!slug.empty() && slug.back() != '-') slug += '-'; }
    while (!slug.empty() && slug.back() == '-') slug.pop_back();
    e.key = "xbox:" + slug;
    e.path = xbox_setup_exe(game_dir);
    if (e.path.empty()) e.path = S(P(game_dir) / "gamepack.done");
    std::error_code ec;
    auto sz = fs::file_size(P(e.path), ec);
    e.size = ec ? 0 : (uint64_t)sz;
    return e;
}

std::vector<std::string> xbox_titles() { return {xbox_alias("SecretSauce")}; }

hub::GameEntry xbox_installed_entry(const std::string& display_name, const std::string& install_dir) {
    hub::GameEntry none;
    if (display_name.empty() || install_dir.empty()) return none;
    std::string title;
    for (const std::string& t : xbox_titles()) if (pack_key(t) == pack_key(display_name)) title = t;
    if (title.empty()) return none;
    std::error_code ec;
    if (!fs::is_directory(P(install_dir), ec)) return none;
    const std::string launcher = xbox_find_launcher(install_dir);   // the install folder itself (a repack run by hand has no Game subfolder)
    if (launcher.empty()) return none;
    hub::GameEntry e = xbox_entry(install_dir, title);   // same key as a pack install, so the shared-pack card counts it as owned
    e.path = launcher;
    auto sz = fs::file_size(P(launcher), ec);
    e.size = ec ? 0 : (uint64_t)sz;
    return e;
}

bool xbox_path_is_launcher(const hub::GameEntry& e) {
    if (e.system != hub::System::Xbox || e.path.empty()) return false;
    std::string n = lower_name(S(P(e.path).filename()));
    if (n.size() < 5 || n.compare(n.size() - 4, 4, ".exe") != 0 || xbox_noise_exe(n)) return false;
    return n.find("americas") != std::string::npos || n.find("launch") != std::string::npos;
}

#if defined(_WIN32)
/* (DisplayName, InstallLocation) of every program in Windows' installed-programs list (machine 64/32-bit views + this user). */
static std::vector<std::pair<std::string, std::string>> uninstall_list() {
    std::vector<std::pair<std::string, std::string>> out;
    const wchar_t* sub = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
    struct View { HKEY root; REGSAM sam; };
    for (const View& v : {View{HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY}, View{HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY}, View{HKEY_CURRENT_USER, 0}}) {
        HKEY k = nullptr;
        if (RegOpenKeyExW(v.root, sub, 0, KEY_READ | v.sam, &k) != ERROR_SUCCESS) continue;
        for (DWORD i = 0;; ++i) {
            wchar_t name[256];
            DWORD nl = 256;
            const LONG r = RegEnumKeyExW(k, i, name, &nl, nullptr, nullptr, nullptr, nullptr);
            if (r == ERROR_MORE_DATA) continue;   // an over-long key name: skip it, keep listing the rest
            if (r != ERROR_SUCCESS) break;
            auto val = [&](const wchar_t* field) {
                wchar_t buf[1024];
                DWORD bl = sizeof buf;
                if (RegGetValueW(k, name, field, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, buf, &bl) != ERROR_SUCCESS) return std::string();
                return S(fs::path(std::wstring(buf)));
            };
            std::string dn = val(L"DisplayName"), loc = val(L"InstallLocation");
            if (!dn.empty() && !loc.empty()) out.emplace_back(dn, loc);
        }
        RegCloseKey(k);
    }
    return out;
}
#endif

std::vector<hub::GameEntry> xbox_entries(bool include_outside) {
    std::vector<hub::GameEntry> v;
    std::set<std::string> keys;
    std::error_code ec;
    const fs::path root = P(pack_root()) / "xbox";
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_directory(e2) || !fs::is_regular_file(it->path() / "gamepack.done", e2)) continue;
        v.push_back(xbox_entry(S(it->path()), S(it->path().filename())));
        keys.insert(v.back().key);
    }
#if defined(_WIN32)
    if (include_outside) for (const auto& p : uninstall_list()) {   // copies installed outside RetroHub (e.g. the repack run by hand into D:\Games)
        hub::GameEntry e = xbox_installed_entry(p.first, p.second);
        if (!e.key.empty() && keys.insert(e.key).second) v.push_back(e);
    }
#endif
    return v;
}

std::string xbox_game_dir_of(const hub::GameEntry& e) {
    if (e.system != hub::System::Xbox || e.path.empty()) return "";
    return S(P(e.path).parent_path());
}

bool uninstall(const std::string& sys_short, const std::string& title) {
    if (sys_short.empty() || safe_name(title).empty()) return false;
    std::error_code ec;
    bool any = false;
    for (const fs::path& d : {P(pack_root()) / sys_short / safe_name(title), P(staging_root()) / sys_short / safe_name(title)}) {
        if (fs::exists(d, ec)) { fs::remove_all(d, ec); any = true; }
    }
    return any;
}

/* The files of the shared copy of a game (built-in pack, community packs, extra roots). false + *err (raw reason) when absent. */
static bool resolve_game(const std::string& sys, const std::string& title, const std::vector<std::string>& roots, std::vector<Entry>* files, std::string* err) {
    std::string want = pack_key(title);
    std::vector<std::string> sources;   // the built-in pack first, then every extra root that has this console
    std::vector<std::string> all;       // community packs (fetched if not known yet) + the user's extra roots
    all_roots(roots, &all);
    for (const std::string& c : pack_consoles(console_alias(sys))) {
        const char* cf = sys_folder(c);
        if (cf[0]) sources.push_back(cf);
        for (const std::string& root : all) {
            std::string sub = sys_subfolder(root, c);
            if (!sub.empty()) sources.push_back(sub);
        }
    }
    if (sources.empty()) { *err = "this console is not in the shared pack"; return false; }
    bool any_listed = false;
    std::vector<Entry> cands;
    std::vector<std::string> keys;
    for (const std::string& s : sources) {
        std::vector<Entry> games;
        if (!list_console(s, &games)) continue;
        any_listed = true;
        for (const Entry& g : games) { cands.push_back(g); keys.push_back(entry_key(g)); }
    }
    int pick = pack_pick(keys, want);
    if (pick < 0) { *err = any_listed ? "not in the shared pack" : "could not list the shared pack"; return false; }
    const Entry& g = cands[(size_t)pick];
    files->clear();
    if (!g.is_folder) files->push_back(g);   // a loose game file: the file is the whole game
    else if (!list_files(g.id, files)) { *err = "could not list the game's files"; return false; }
    files->erase(std::remove_if(files->begin(), files->end(), [](const Entry& f) { return safe_name(f.name) == "gamepack.done"; }), files->end());   // never let a remote file fake the marker
    if (files->empty()) { *err = "the shared copy has no files"; return false; }
    return true;
}

uint64_t game_download_size(const std::string& sys, const std::string& title, const std::vector<std::string>& roots, std::string* err) {
    std::vector<Entry> files;
    std::string e;
    if (!resolve_game(sys, title, roots, &files, &e)) { if (err) *err = e; return 0; }
    uint64_t sum = 0;
    for (const Entry& f : files) { uint64_t z = file_size(f.id); if (!z) return 0; sum += z; }
    return sum;
}

Installer::~Installer() { if (th.joinable()) th.join(); }

void Installer::request_cancel() { cancel = true; }

float Installer::fraction() {
    uint64_t t = all_total.load();
    int ph = phase.load();
    if (ph >= Finishing) return 1.f;
    if (!t) return -1.f;
    return (float)std::min(1.0, (double)bytes_so_far() / (double)t);
}

void Installer::start(const std::string& sys, const std::string& title, const std::vector<std::string>& roots, bool prepare) {
    if (state == Working || th.joinable()) return;   // one job at a time
    this->sys = sys;
    this->title = title;
    done = false;
    ok = false;
    cancel = false;
    phase = Looking;
    got = 0;
    total = 0;
    done_bytes = 0;
    all_total = 0;
    prep_got = 0;
    prep_total = 0;
    resumed = false;
    file_idx = 0;
    file_count = 0;
    speed.reset();
    { std::lock_guard<std::mutex> lk(mu); current.clear(); error.clear(); note.clear(); entries.clear(); }
    state = Working;
    th = std::thread([this, roots, prepare] {
        bool r = false;
        std::string e;
        {
            std::vector<Entry> files;
            if (resolve_game(this->sys, this->title, roots, &files, &e)) {
                {
                    {
                        std::error_code ec;
                        const fs::path stage = P(staging_root()) / this->sys / safe_name(this->title);
                        const fs::path final_dir = P(pack_root()) / this->sys / safe_name(this->title);
                        fs::create_directories(stage, ec);
                        file_count = (int)files.size();
                        uint64_t sum = 0; bool all_known = true;
                        for (const Entry& f : files) {   // sizes up front (headers only), so the total and the disk check are known before a byte moves
                            if (cancel.load()) break;
                            uint64_t sz = file_size(f.id);
                            if (!sz) all_known = false;
                            sum += sz;
                            all_total = sum;
                        }
                        if (!all_known) all_total = 0;
                        if (cancel.load()) e = "cancelled";
                        else {
                            uint64_t have_part = 0;
                            for (const Entry& f : files) { std::error_code e3; auto sz = fs::file_size(stage / (safe_name(f.name) + ".part"), e3); if (!e3) have_part += sz; }
                            resumed = have_part > 0;
                            fs::space_info sp = fs::space(P(hub::data_dir()), ec);
                            uint64_t need = sum > have_part ? sum - have_part : 0;
                            if (!ec && sum && sp.available < need + (64ull << 20))
                                e = "Not enough free disk space: this game needs about " + fmt_size(need) + " and the drive has " + fmt_size(sp.available) + " free.";
                        }
                        if (e.empty()) {
                            phase = Downloading;
                            r = true;
                            for (size_t i = 0; i < files.size() && r; ++i) {
                                if (cancel.load()) { r = false; e = "cancelled"; break; }
                                file_idx = (int)i + 1;
                                got = 0;
                                total = 0;
                                { std::lock_guard<std::mutex> lk(mu); current = files[i].name; }
                                std::string fe;
                                r = download_file(files[i].id, S(stage / safe_name(files[i].name)), &got, &total, &cancel, &fe);
                                if (!r) e = fe;
                                else done_bytes += total.load() ? total.load() : got.load();
                            }
                        }
                        if (r) {   // every file is in: one rename into the library folder
                            phase = Finishing;
                            std::error_code e4;
                            fs::remove_all(final_dir, e4);
                            fs::create_directories(final_dir.parent_path(), e4);
                            fs::rename(stage, final_dir, e4);
                            if (e4) { r = false; e = "cannot write " + S(final_dir); }
                        }
                        if (!r && e == "cancelled" && !keep.load()) { std::error_code e5; fs::remove_all(stage, e5); }   // a failure keeps the .part files for a resume; a cancel is a clean slate
                        std::vector<hub::GameEntry> found;
                        if (r && this->sys == "xbox") {   // a repack with its own installer: nothing to identify, the installer exe is the proof
                            if (xbox_setup_exe(S(final_dir)).empty()) {
                                std::error_code e6;
                                fs::remove_all(final_dir, e6);
                                r = false;
                                e = "The shared copy of " + this->title + " has no installer in it yet (it may still be uploading). Try again later.";
                            } else {
                                { std::ofstream m(S(final_dir / "gamepack.done"), std::ios::binary); m << "ok"; }
                                found.push_back(xbox_entry(S(final_dir), this->title));
                                std::lock_guard<std::mutex> lk(mu);
                                note = "Downloaded. Press \"Continue with installer\" to finish setting " + this->title + " up.";
                            }
                        } else if (r) {   // find what is in the folder; unpack archived disc games now so the first Play starts at once
                            found = hub::scan_library({S(final_dir)}, nullptr);
                            if (found.empty()) {   // the files are not a game RetroHub can identify: say so, keep nothing, no marker
                                bool disc = false;
                                std::error_code e6;
                                for (fs::recursive_directory_iterator it(final_dir, e6), end; !e6 && it != end; it.increment(e6)) {
                                    std::string x = lower_name(S(it->path().extension()));
                                    if (x == ".bin" || x == ".cue" || x == ".img" || x == ".7z" || x == ".zip" || x == ".rar") disc = true;
                                }
                                fs::remove_all(final_dir, e6);
                                r = false;
                                e = "The shared pack's copy of " + this->title + " is not a game RetroHub can play" + (disc ? " (it may be a .bin/.cue disc or another format RetroHub cannot identify)." : ".") + " Tell whoever shares the pack.";
                            } else {
                                std::ofstream m(final_dir / "gamepack.done", std::ios::binary);   // written only once the files proved to be a game (a wide path: a UTF-8 string would be read in the ANSI code page)
                                m << "ok";
                                const hub::System want_sys = hub::system_from_short(this->sys);
                                bool any_same = false;
                                for (const hub::GameEntry& g : found) if (g.system == want_sys) any_same = true;
                                if (!any_same) {   // filed under the wrong console in the pack: it is kept and listed under its real one
                                    std::lock_guard<std::mutex> lk(mu);
                                    note = this->title + " is a " + hub::full_name(found[0].system) + " game (the pack had it under " + hub::full_name(want_sys) + "). It is in your library as " + hub::full_name(found[0].system) + ".";
                                }
                            }
                        }
                        if (r) {
                            if (prepare && !cancel.load()) {
                                phase = Preparing;
                                for (hub::GameEntry& g : found) {
                                    if (g.issue != "extract" || !hub::extracted_3ds_path(g).empty()) continue;
                                    uint64_t need = g.unpacked ? g.unpacked : hub::zip_3ds_unpacked_size(g);
                                    uint64_t lim = hub::rom_cache_limit();
                                    if (lim && need > lim) { std::lock_guard<std::mutex> lk(mu); note = g.title + " will unpack the first time you press Play (it is bigger than the unpacked-games limit)."; continue; }
                                    prep_got = 0; prep_total = need;
                                    std::string out, perr;
                                    bool x = hub::extract_3ds_zip(g, [this](uint64_t d, uint64_t t) { prep_got = d; prep_total = t; return !cancel.load(); }, &out, &perr);
                                    if (!x) {
                                        std::lock_guard<std::mutex> lk(mu);
                                        note = perr == "cancelled" ? g.title + " is installed. It unpacks the first time you press Play."
                                                                   : g.title + " is installed, but unpacking failed (" + perr + "). It will try again when you press Play.";
                                    }
                                }
                            }
                            std::lock_guard<std::mutex> lk(mu);
                            entries = std::move(found);
                        }
                    }
                }
            }
        }
        if (!r && e.empty()) e = "unknown error";
        if (!r) { std::lock_guard<std::mutex> lk(mu); error = e; }
        ok = r;
        done = true;
    });
}

bool Installer::poll(bool* success) {
    if (state != Working || !done.load()) return false;
    if (th.joinable()) th.join();
    if (success) *success = ok.load();
    state = ok.load() ? Idle : Failed;
    return true;
}

} // namespace hubgp
