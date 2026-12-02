/* GamePack2 layout: scan_library() over a synthetic copy of the user's real "GamePack2" Google Drive folder (odd spellings, nested
 * ROMS / EMULATEURS / ps2Bios / __MACOSX folders, zip + 7z of every system). Every game must be listed exactly once with the right
 * system and a recognisable title, the same key on a rescan; emulator folders, BIOS .DIFF files, __MACOSX forks and .txt notes must not
 * produce games. One PASS / FAIL line per game and per junk check. Tiny synthetic files in the temp dir, 7z written by bsdtar. */
#include "plat/plat.h"
#include "test_platform_paths.h"
#if RH_WIN
#include <windows.h>
#endif

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "library.h"
#include "miniz.h"

namespace fs = std::filesystem;
using namespace hub;
typedef std::vector<uint8_t> Bytes;
typedef std::vector<std::pair<std::string, Bytes>> Members;

static int g_fail = 0;
static void line(bool ok, const std::string& what, const std::string& note = std::string()) {
    std::printf("%s  %s%s%s\n", ok ? "PASS" : "FAIL", what.c_str(), note.empty() ? "" : "  -- ", note.c_str());
    if (!ok) ++g_fail;
}

/* ---- byte helpers (formats matrix) ---- */
static void put_be32(Bytes& v, size_t o, uint32_t x) { v[o] = uint8_t(x >> 24); v[o + 1] = uint8_t(x >> 16); v[o + 2] = uint8_t(x >> 8); v[o + 3] = uint8_t(x); }
static void put_be64(Bytes& v, size_t o, uint64_t x) { put_be32(v, o, uint32_t(x >> 32)); put_be32(v, o + 4, uint32_t(x)); }
static void put_le32(Bytes& v, size_t o, uint32_t x) { for (int i = 0; i < 4; ++i) v[o + i] = uint8_t(x >> (8 * i)); }
static void put_le64(Bytes& v, size_t o, uint64_t x) { put_le32(v, o, uint32_t(x)); put_le32(v, o + 4, uint32_t(x >> 32)); }
static void put_le16(Bytes& v, size_t o, uint32_t x) { v[o] = uint8_t(x); v[o + 1] = uint8_t(x >> 8); }
static void put(Bytes& v, size_t o, const std::string& s) { if (o + s.size() > v.size()) v.resize(o + s.size()); std::memcpy(&v[o], s.data(), s.size()); }
/* compressible but not constant: archives stay small, content differs per seed */
static Bytes filler(size_t n, uint32_t seed) { Bytes v(n); for (size_t i = 0; i < n; ++i) v[i] = uint8_t(((i >> 5) * 7 + seed * 31 + (i & 3)) & 0xFF); return v; }
static Bytes noise(size_t n, uint32_t seed) { Bytes v(n); uint32_t x = seed * 2654435761u + 1; for (auto& b : v) { x = x * 1103515245u + 12345u; b = uint8_t(x >> 16); } return v; }
static Bytes text(const std::string& s) { return Bytes(s.begin(), s.end()); }

/* ------------------------------------------------------------------ cartridge fixtures */
static Bytes make_n64_z64(const std::string& title, uint32_t seed, const char* id = "NQ0E") {
    Bytes v = filler(1024 * 1024, seed);
    put_be32(v, 0, 0x80371240u);
    for (size_t i = 0x20; i < 0x34; ++i) v[i] = ' ';
    put(v, 0x20, title); put(v, 0x3B, id);
    return v;
}
static Bytes swap_pairs(Bytes v) { for (size_t i = 0; i + 1 < v.size(); i += 2) std::swap(v[i], v[i + 1]); return v; }                 // .v64
static Bytes swap_words(Bytes v) { for (size_t i = 0; i + 3 < v.size(); i += 4) { std::swap(v[i], v[i + 3]); std::swap(v[i + 1], v[i + 2]); } return v; }   // .n64 (little endian)
static Bytes make_gba(const std::string& title, const std::string& code, uint32_t seed) {
    Bytes v = filler(128 * 1024, seed);
    std::memset(&v[0xA0], 0, 12);
    put(v, 0xA0, title); put(v, 0xAC, code); put(v, 0xB0, "01");
    v[0xB2] = 0x96;
    unsigned s = 0;
    for (int i = 0xA0; i <= 0xBC; ++i) s += v[i];
    v[0xBD] = uint8_t(-(int)s - 0x19);
    return v;
}
static uint16_t crc16m(const Bytes& v, size_t n) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < n; ++i) { crc ^= v[i]; for (int b = 0; b < 8; ++b) crc = (crc & 1) ? uint16_t((crc >> 1) ^ 0xA001) : uint16_t(crc >> 1); }
    return crc;
}
static Bytes make_nds(const std::string& title, const std::string& code, uint32_t seed) {
    Bytes v = filler(64 * 1024, seed);
    std::memset(&v[0], 0, 0x20);
    put(v, 0, title); put(v, 0x0C, code);
    v[0x1E] = 1; v[0x15C] = 0x56; v[0x15D] = 0xCF;
    uint16_t c = crc16m(v, 0x15E);
    v[0x15E] = uint8_t(c); v[0x15F] = uint8_t(c >> 8);
    return v;
}
static Bytes make_gb(const std::string& title, uint8_t cgb, uint16_t global, uint32_t seed) {
    Bytes v = filler(32 * 1024, seed);
    std::memset(&v[0x134], 0, 16);
    put(v, 0x134, title);
    v[0x143] = cgb;
    std::memset(&v[0x13F], 0, 4);
    v[0x14E] = uint8_t(global >> 8); v[0x14F] = uint8_t(global);
    uint8_t x = 0;
    for (int i = 0x134; i <= 0x14C; ++i) x = uint8_t(x - v[i] - 1);
    v[0x14D] = x;
    return v;
}
static Bytes make_nes(uint32_t seed) {
    Bytes v(16 + 16384 + 8192);
    Bytes body = filler(v.size() - 16, seed);
    std::memcpy(&v[16], body.data(), body.size());
    v[0] = 'N'; v[1] = 'E'; v[2] = 'S'; v[3] = 0x1A; v[4] = 1; v[5] = 1; v[6] = 2;
    for (int i = 7; i < 16; ++i) v[i] = 0;
    return v;
}
static Bytes make_snes(uint32_t seed) {
    Bytes v = filler(128 * 1024, seed);
    size_t off = 0x7FC0;
    std::memset(&v[off], ' ', 21);
    std::memcpy(&v[off], "FAKELAND SNES", 13);
    v[off + 0x15] = 0x20; v[off + 0x16] = 0x02; v[off + 0x17] = 0x07; v[off + 0x18] = 0x01;
    unsigned sum = 0x1234, comp = sum ^ 0xFFFF;
    v[off + 0x1C] = uint8_t(comp); v[off + 0x1D] = uint8_t(comp >> 8); v[off + 0x1E] = uint8_t(sum); v[off + 0x1F] = uint8_t(sum >> 8);
    return v;
}

/* ------------------------------------------------------------------ Nintendo discs / 3DS / Wii U */
static Bytes gc_header(const std::string& id6, const std::string& title) {
    Bytes h(0x440, 0);
    put(h, 0, id6); put_be32(h, 0x1C, 0xC2339F3Du); put(h, 0x20, title);
    return h;
}
static Bytes make_gc_iso(const std::string& id6, const std::string& title) { Bytes h = gc_header(id6, title); h.resize(0x4000, 0x11); return h; }
static Bytes make_rvz(const char* magic4, uint32_t disc_type, const std::string& id6, const std::string& title) {
    Bytes v(0x2000, 0x33);
    std::memcpy(&v[0], magic4, 4);
    put_be32(v, 0x48, disc_type); put_be32(v, 0x54, 0x200000);
    Bytes h = gc_header(id6, title);
    std::memcpy(&v[0x58], h.data(), 0x80);
    return v;
}
static Bytes make_ciso(const std::string& id6, const std::string& title) {
    Bytes v(0x8000, 0);
    put(v, 0, "CISO"); put_le32(v, 4, 0x200000); v[8] = 1;
    Bytes h = gc_header(id6, title);
    v.insert(v.end(), h.begin(), h.end());
    v.resize(0x8000 + 0x2000, 0x22);
    return v;
}
static Bytes make_ncsd(uint64_t tid, const std::string& product) {
    Bytes b(0x4400, 0);
    std::memcpy(&b[0x100], "NCSD", 4);
    put_le32(b, 0x120, 0x20); put_le32(b, 0x124, 0x1000);
    size_t n = 0x4000;
    std::memcpy(&b[n + 0x100], "NCCH", 4);
    put_le64(b, n + 0x108, tid); put_le64(b, n + 0x118, tid);
    std::memcpy(&b[n + 0x150], product.data(), product.size());
    b[n + 0x188 + 7] = 0x04;   // decrypted
    b.resize(0x6000, 0x55);    // above the 17 KB header read
    return b;
}

static Bytes make_wua(const std::string& base_dir) {
    std::string a = base_dir, c = "0005000e1fffe500_v0";
    Bytes names; names.push_back((uint8_t)a.size()); names.insert(names.end(), a.begin(), a.end());
    size_t second = names.size();
    names.push_back((uint8_t)c.size()); names.insert(names.end(), c.begin(), c.end());
    Bytes tree(48, 0);
    put_be32(tree, 0, 0x7FFFFFFFu); put_be32(tree, 4, 1); put_be32(tree, 8, 2);
    put_be32(tree, 16, 0); put_be32(tree, 20, 3); put_be32(tree, 24, 0);
    put_be32(tree, 32, (uint32_t)second); put_be32(tree, 36, 3); put_be32(tree, 40, 0);
    Bytes f(8000, 0xAB);
    size_t names_off = f.size();
    f.insert(f.end(), names.begin(), names.end());
    size_t tree_off = f.size();
    f.insert(f.end(), tree.begin(), tree.end());
    size_t foot = f.size();
    f.resize(foot + 144, 0);
    put_be64(f, foot + 0, 0); put_be64(f, foot + 8, 8000);
    put_be64(f, foot + 32, names_off); put_be64(f, foot + 40, names.size());
    put_be64(f, foot + 48, tree_off); put_be64(f, foot + 56, tree.size());
    put_be64(f, foot + 128, f.size());
    put_be32(f, foot + 136, 0x61bf3a01u); put_be32(f, foot + 140, 0x169f52d6u);
    return f;
}

static void put32b(Bytes& b, size_t off, uint32_t v) { for (int i = 0; i < 4; i++) b[off + i] = (v >> (8 * i)) & 255; for (int i = 0; i < 4; i++) b[off + 4 + i] = (v >> (8 * (3 - i))) & 255; }
static Bytes dir_rec(const std::string& name, uint32_t extent, uint32_t size, uint8_t flags) {
    size_t nl = name.size(), rl = 33 + nl + (nl % 2 == 0 ? 1 : 0);
    Bytes r(rl, 0);
    r[0] = (uint8_t)rl; put32b(r, 2, extent); put32b(r, 10, size); r[25] = flags; r[28] = 1; r[31] = 1; r[32] = (uint8_t)nl;
    std::memcpy(&r[33], name.data(), nl);
    return r;
}
static Bytes make_cnf_iso(const std::string& cnf, size_t sectors, uint32_t filler_seed) {
    Bytes img(sectors * 2048, 0);
    uint8_t* pvd = &img[16 * 2048];
    pvd[0] = 1; std::memcpy(pvd + 1, "CD001", 5); pvd[6] = 1;
    Bytes root = dir_rec(std::string(1, '\0'), 20, 2048, 2);
    std::memcpy(pvd + 156, root.data(), root.size());
    Bytes dir;
    auto add = [&](const Bytes& r) { dir.insert(dir.end(), r.begin(), r.end()); };
    add(dir_rec(std::string(1, '\0'), 20, 2048, 2));
    add(dir_rec(std::string(1, '\1'), 20, 2048, 2));
    add(dir_rec("SYSTEM.CNF;1", 21, (uint32_t)cnf.size(), 0));
    std::memcpy(&img[20 * 2048], dir.data(), dir.size());
    std::memcpy(&img[21 * 2048], cnf.data(), cnf.size());
    for (size_t i = 24 * 2048; i < img.size(); ++i) img[i] = (uint8_t)(((i >> 6) * 13 + filler_seed) & 0xFF);
    return img;
}

static fs::path P8(const std::string& s) { return fs::u8path(s); }
static std::string S8(const fs::path& p) { auto u = p.u8string(); return std::string(u.begin(), u.end()); }
static void write_file(const fs::path& p, const Bytes& d) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write((const char*)d.data(), (std::streamsize)d.size());
}
static Bytes read_file(const fs::path& p) { std::ifstream f(p, std::ios::binary); return Bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); }
static bool make_zip(const fs::path& out, const Members& m) {
    std::error_code ec;
    fs::create_directories(out.parent_path(), ec);
    fs::remove(out, ec);
    mz_zip_archive z;
    std::memset(&z, 0, sizeof z);
    FILE* f = plat::fopen_path(out, "wb");
    if (!f) return false;
    if (!mz_zip_writer_init_cfile(&z, f, 0)) { std::fclose(f); return false; }
    bool ok = true;
    for (const auto& e : m) ok = mz_zip_writer_add_mem(&z, e.first.c_str(), e.second.data(), e.second.size(), MZ_DEFAULT_COMPRESSION) && ok;
    ok = mz_zip_writer_finalize_archive(&z) && ok;
    mz_zip_writer_end(&z);
    std::fclose(f);
    return ok;
}
static bool make_7z(const fs::path& out, const Members& m, const fs::path& stage) {
    std::error_code ec;
    fs::remove_all(stage, ec);
    fs::create_directories(stage, ec);
    for (const auto& e : m) write_file(stage / P8(e.first), e.second);
    fs::create_directories(out.parent_path(), ec);
    fs::remove(out, ec);
#if RH_WIN
    std::wstring cmd = L"\"" + std::wstring(_wgetenv(L"SystemRoot")) + L"\\System32\\tar.exe\" --format 7zip -cf \"" + out.wstring() + L"\" -C \"" + stage.wstring() + L"\"";
    for (const auto& e : m) cmd += L" \"" + P8(e.first).wstring() + L"\"";
    {   /* CreateProcessW directly: cmd.exe would squeeze the Unicode names through the OEM code page */
        STARTUPINFOW si{}; si.cb = sizeof si;
        si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            WaitForSingleObject(pi.hProcess, 120000);
            CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        }
    }
#else
    { std::vector<std::string> names; for (const auto& e : m) names.push_back(e.first); tar7z(out, stage, names); }
#endif
    fs::remove_all(stage, ec);
    return fs::exists(out) && is_7z_file(S8(out));
}

/* ------------------------------------------------------------------ names */

/* ---- minimal valid Lichii .nup: one base package with an ExeFS dir (child_count 1) and a meta record carrying the English title ---- */
static void put64(Bytes& b, size_t at, uint64_t v) { for (int i = 0; i < 8; ++i) b[at + i] = (uint8_t)(v >> (8 * i)); }
static Bytes make_nup(uint64_t tid, const std::string& title) {
    const uint64_t toc_size = 0x30 + 0x40 + 2 * 0x18;       // header + 1 package + 2 dir records
    const uint64_t blob = 0x80 + toc_size;                  // 0x120: meta records live here
    Bytes meta(8 + 0x30, 0);                                // type 5 = title string
    meta[0] = 5; put_le32(meta, 4, 0x30);
    std::memcpy(&meta[8], title.data(), std::min<size_t>(title.size(), 0x2F));
    Bytes nup(blob + meta.size(), 0);
    std::memcpy(&nup[0], "NUP\x01", 4);
    nup[4] = 0x80; nup[6] = 1;
    put64(nup, 0x08, 0x80); put64(nup, 0x10, toc_size); put64(nup, 0x38, blob); put64(nup, 0x40, nup.size());
    put_le32(nup, 0x48, 1); put_le32(nup, 0x4C, 0);
    uint8_t* toc = &nup[0x80];
    std::memcpy(toc, "TOC\x01", 4);
    put_le32(nup, 0x80 + 4, 1); put64(nup, 0x80 + 8, 2);    // 1 package, 2 dirs
    uint8_t* pk = toc + 0x30;
    put64(nup, 0x80 + 0x30, tid);
    put_le32(nup, 0x80 + 0x30 + 0x08, 0);                   // root dir
    put_le32(nup, 0x80 + 0x30 + 0x0C, 1);                   // exefs dir
    put_le32(nup, 0x80 + 0x30 + 0x10, 0xFFFFFFFFu);         // no romfs
    put64(nup, 0x80 + 0x30 + 0x20, blob); put_le32(nup, 0x80 + 0x30 + 0x28, (uint32_t)meta.size());
    pk[0x18] = 0;                                           // base
    put_le32(nup, 0x80 + 0x30 + 0x40 + 0x18 + 0x0C, 1);     // dir 1 (exefs): one child
    std::memcpy(&nup[blob], meta.data(), meta.size());
    return nup;
}

/* ---- the tree ---- */
static fs::path g_gp;
static void W(const std::string& rel, const Bytes& d) { write_file(g_gp / P8(rel), d); }
static void Z(const std::string& rel, const Members& m) { if (!make_zip(g_gp / P8(rel), m)) { std::printf("FAIL  could not write %s\n", rel.c_str()); ++g_fail; } }
static fs::path g_stage;
static void S7(const std::string& rel, const Members& m) { if (!make_7z(g_gp / P8(rel), m, g_stage)) { std::printf("FAIL  could not write %s (bsdtar 7z)\n", rel.c_str()); ++g_fail; } }

struct Exp { std::string label; System sys; std::vector<std::string> words; };
static std::string norm(const std::string& s) { std::string r; for (unsigned char c : s) if (std::isalnum(c)) r += (char)std::tolower(c); return r; }
static bool title_has(const GameEntry& e, const std::vector<std::string>& words) {
    std::string t = norm(e.title);
    for (const auto& w : words) if (t.find(norm(w)) == std::string::npos) return false;
    return true;
}
static std::string sysname(System s) { return system_short(s); }
static std::string describe(const GameEntry& e) { return "[" + sysname(e.system) + "] \"" + e.title + "\" key=" + e.key + " path=" + e.path; }

int main() {
    fs::path root = fs::temp_directory_path() / ("gamepack2_layout_test_" + std::to_string(plat::current_pid()));
    std::error_code ec;
    fs::remove_all(root, ec);
    library_set_data_dir(S8(root / "data"));
    g_gp = root / "GamePack2";
    g_stage = root / "stage";

    const bool have7z = make_7z(root / "probe.7z", {{"a.txt", Bytes(100, 'a')}}, g_stage);
    std::printf("7z writer: %s\n", have7z ? "yes" : "NO (7z archives fall back to .zip: results not representative)");

    auto A = [&](const std::string& rel_noext, const Members& m) {   // .7z when bsdtar can write it, else .zip
        if (have7z) S7(rel_noext + ".7z", m); else Z(rel_noext + ".zip", m);
    };

    /* Switch 2 */
    W("Switch2/The Legend of Zelda Ocarina of TIme [04004860224DEC000].nup", make_nup(0x0400486024DEC000ull, "The Legend of Zelda: Ocarina of Time"));
    /* GBA */
    W("GBA/ROMS/Lunar Legend (U) [!].gba", make_gba("LUNAR LEGEND", "ALLE", 11));
    W("GBA/ROMS/Tony Hawk's Pro Skater 2 # GBA.GBA", make_gba("TONY HAWK 2", "ATHE", 12));
    /* N64 */
    W("N64/N64/ROMS/Super Smash Bros. (U) [!].z64", make_n64_z64("SMASH BROS", 21, "NQ1E"));
    W("N64/N64/ROMS/Super Mario 64 - Shindou Edition (J) [!].v64", swap_pairs(make_n64_z64("SUPER MARIO 64", 22, "NQ2E")));
    W("N64/N64/ROMS/Top Gear Overdrive (U) (!).V64", swap_pairs(make_n64_z64("TOP GEAR OVERDRIVE", 23, "NQ3E")));
    W("N64/N64/ROMS/V-Rally 99 (J) (!).n64", swap_words(make_n64_z64("V-RALLY EDITION 99", 24, "NQ4E")));
    W("N64/N64/ROMS/Mario Kart 64 (U) [!].rom", make_n64_z64("MARIOKART64", 25, "NQ5E"));
    W("N64/N64/EMULATEURS/project 64 + plugin/Project64.exe", noise(3000, 1));
    W("N64/N64/EMULATEURS/project 64 + plugin/Plugin/x.dll", noise(2000, 2));
    W("N64/N64/EMULATEURS/N64 Rom Renamer 3.2/renamer.exe", noise(2500, 3));
    /* GameCube */
    A("GameCube/Animal Crossing (USA, Canada)", {{"Animal Crossing (USA, Canada).iso", make_gc_iso("GAFE01", "Animal Crossing")}});
    A("GameCube/Mario Power Tennis (USA) (Rev 1)", {{"Mario Power Tennis (USA) (Rev 1).rvz", make_rvz("RVZ\x01", 1, "GP5E01", "Mario Power Tennis")}});
    Z("GameCube/Pikmin.zip", {{"Pikmin.iso", make_gc_iso("GPIE01", "Pikmin")}});
    /* PS2 */
    A("PS2/Baldur's Gate - Dark Alliance II (USA)", {{"Baldur's Gate - Dark Alliance II (USA).iso", make_cnf_iso("BOOT2 = cdrom0:\\SLUS_999.38;1\r\nVER = 1.00\r\n", 40, 31)}});
    W("PS2/ps2Bios/ps2-bios-usa/ps2 bios usa/SCPH-39001_BIOS_V7_USA_160_(NTSC)/SCPH-39001_BIOS_V7_USA_160.DIFF", noise(4096, 4));
    W("PS2/ps2Bios/ps2-bios-usa/__MACOSX/ps2 bios usa/SCPH-39001_BIOS_V7_USA_160_(NTSC)/._SCPH-39001_BIOS_V7_USA_160.DIFF", noise(300, 5));
    /* Wii U */
    A("Wii u/New Super Mario Bros. U (USA) (En,Fr,Es) (Rev 2)", {{"New Super Mario Bros. U (USA) (En,Fr,Es) (Rev 2).wua", make_wua("0005000010101d00_v0")}});
    A("Wii u/Super Mario 3D World (USA) (En,Fr,Es) (Rev 2)", {
        {"Super Mario 3D World/code/x.rpx", filler(8192, 3)},
        {"Super Mario 3D World/meta/meta.xml", text("<?xml version=\"1.0\"?><menu><title_id type=\"hexBinary\" length=\"8\">0005000010145d00</title_id><longname_en>Super Mario 3D World</longname_en></menu>")},
        {"Super Mario 3D World/content/a.bin", filler(4096, 4)}});
    /* DS / 3DS */
    Z("DS/Pokemon Mystery Dungeon - Explorers of Sky (USA).zip", {{"Pokemon Mystery Dungeon - Explorers of Sky (USA).nds", make_nds("POKEDUN SORA", "C2SE", 41)}});
    Z("3ds/Pokemon X (USA) (En,Ja,Fr,De,Es,It,Ko).zip", {{"Pokemon X (USA) (En,Ja,Fr,De,Es,It,Ko).3ds", make_ncsd(0x0004000000055D00ull, "CTR-P-EKJA")}});
    /* NES / SNES */
    Z("NES/Nintendo/Tetris (Nintendo).zip", {{"Tetris (Nintendo).nes", make_nes(51)}});
    Z("NES/Nintendo/Yoshi.zip", {{"Yoshi.nes", make_nes(52)}});
    W("NES/Nintendo/Torrent downloaded from Demonoid.me.txt", text("Downloaded from Demonoid.me\r\n"));
    Z("SNES/Super Nintendo/Sonic Blastman 2.zip", {{"Sonic Blastman 2.sfc", make_snes(61)}});
    Z("SNES/Super Nintendo/Steel Talons.zip", {{"Steel Talons.smc", make_snes(62)}});
    W("SNES/Super Nintendo/Torrent downloaded from Demonoid.me.txt", text("Downloaded from Demonoid.me\r\n"));

    const std::vector<Exp> exp = {
        {"Switch2/Zelda Ocarina of Time (.nup)", System::Switch, {"Zelda", "Ocarina"}},
        {"GBA/Lunar Legend", System::GBA, {"Lunar", "Legend"}},
        {"GBA/Tony Hawk's Pro Skater 2", System::GBA, {"Tony", "Hawk"}},
        {"N64/Super Smash Bros. (.z64)", System::N64, {"Smash"}},
        {"N64/Super Mario 64 Shindou (.v64)", System::N64, {"Super", "Mario", "64"}},
        {"N64/Top Gear Overdrive (.V64)", System::N64, {"Top", "Gear"}},
        {"N64/V-Rally 99 (.n64)", System::N64, {"Rally"}},
        {"N64/Mario Kart 64 (.rom)", System::N64, {"Mario", "Kart"}},
        {"GameCube/Animal Crossing (7z iso)", System::GC, {"Animal", "Crossing"}},
        {"GameCube/Mario Power Tennis (7z rvz)", System::GC, {"Power", "Tennis"}},
        {"GameCube/Pikmin (zip iso)", System::GC, {"Pikmin"}},
        {"PS2/Baldur's Gate Dark Alliance II (7z iso)", System::PS2, {"Baldur", "Alliance"}},
        {"WiiU/New Super Mario Bros. U (7z wua)", System::WiiU, {"Super", "Mario", "Bros"}},
        {"DS/Pokemon Mystery Dungeon Explorers of Sky", System::NDS, {"Mystery", "Dungeon"}},
        {"3DS/Pokemon X", System::N3DS, {"Pokemon", "X"}},
        {"NES/Tetris", System::NES, {"Tetris"}},
        {"NES/Yoshi", System::NES, {"Yoshi"}},
        {"SNES/Sonic Blastman 2", System::SNES, {"Sonic", "Blastman"}},
        {"SNES/Steel Talons", System::SNES, {"Steel", "Talons"}},
    };

    auto s1 = scan_library({S8(g_gp)}, nullptr);
    auto s2 = scan_library({S8(g_gp)}, nullptr);
    std::printf("scan 1: %zu entries, scan 2: %zu entries\n", s1.size(), s2.size());
    for (const auto& e : s1) std::printf("   found %s\n", describe(e).c_str());

    std::vector<bool> used1(s1.size(), false), used2(s2.size(), false);
    for (const Exp& x : exp) {
        std::vector<size_t> m1, m2, bysys;
        for (size_t i = 0; i < s1.size(); ++i) {
            if (s1[i].system == x.sys && title_has(s1[i], x.words)) m1.push_back(i);
            else if (title_has(s1[i], x.words)) bysys.push_back(i);
        }
        for (size_t i = 0; i < s2.size(); ++i) if (s2[i].system == x.sys && title_has(s2[i], x.words)) m2.push_back(i);
        std::string why;
        if (m1.empty()) {
            if (!bysys.empty()) why = "wrong system: " + describe(s1[bysys[0]]);
            else {
                size_t same = 0; std::string t;
                for (size_t i = 0; i < s1.size(); ++i) if (s1[i].system == x.sys) { ++same; t += " " + describe(s1[i]); }
                why = "missing (no entry with those title words)";
            }
        } else if (m1.size() > 1) {
            why = "duplicate x" + std::to_string(m1.size());
            for (size_t i : m1) why += " " + describe(s1[i]);
        } else if (m2.size() != 1) why = "rescan listed it " + std::to_string(m2.size()) + " times";
        else if (s1[m1[0]].key != s2[m2[0]].key) why = "key changed on rescan: " + s1[m1[0]].key + " vs " + s2[m2[0]].key;
        else if (s1[m1[0]].key.empty()) why = "empty key";
        if (!m1.empty()) used1[m1[0]] = true;
        if (!m2.empty()) used2[m2[0]] = true;
        line(why.empty(), x.label, why.empty() ? describe(s1[m1[0]]) : why);
    }

    /* A Wii U game FOLDER inside an archive is not listed on purpose (Cemu runs it from a folder or a .wua): it must be reported with that reason. */
    {
        bool reported = false;
        for (const auto& k : scan_skipped_archives())
            if (k.path.find("Super Mario 3D World") != std::string::npos && k.reason.find("Wii U game folder") != std::string::npos) reported = true;
        line(reported, "WiiU/Super Mario 3D World (7z loadiine): skipped with the 'Wii U game folder' reason");
    }

    /* junk: nothing from the emulator folder, BIOS .DIFF, __MACOSX forks or .txt notes, and nothing unexpected at all */
    auto lc = [](std::string s) { for (auto& c : s) c = (char)std::tolower((unsigned char)c); return s; };
    auto junk = [&](const char* what, std::vector<std::string> needles) {
        std::string bad;
        for (const auto& e : s1) {
            std::string h = lc(e.path + "|" + e.title);
            for (const auto& n : needles) if (h.find(n) != std::string::npos) { bad += " " + describe(e); break; }
        }
        line(bad.empty(), std::string("junk: ") + what, bad);
    };
    junk("EMULATEURS (Project64 / plugin / Rom Renamer)", {"emulateurs", "project64", "project 64", "renamer", ".exe", ".dll"});
    junk("PS2 BIOS .DIFF", {"bios", ".diff", "scph"});
    junk("__MACOSX forks", {"__macosx", "/._", "\\._"});
    junk(".txt notes (Torrent downloaded from Demonoid.me)", {".txt", "torrent", "demonoid"});
    {
        std::string extra;
        for (size_t i = 0; i < s1.size(); ++i) if (!used1[i]) extra += " " + describe(s1[i]);
        line(extra.empty(), "junk: no unexpected / unmatched entries", extra);
        line(s1.size() == exp.size() && s2.size() == exp.size(), "entry count == " + std::to_string(exp.size()) + " on both scans", "got " + std::to_string(s1.size()) + " / " + std::to_string(s2.size()));
    }

    library_set_data_dir("");
    std::error_code e2;
    fs::remove_all(root, e2);
    if (g_fail) { std::printf("%d FAILED\n", g_fail); return 1; }
    std::printf("gamepack2_layout_test: ALL PASSED\n");
    return 0;
}
