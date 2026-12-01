// Console test for the 3DS (Azahar) / Wii U (Cemu) support: header parsers, library identification, save-folder
// mapping and the vault round trip, config generation, launch arguments.
// Usage: hub_emu_test                      offline unit checks (what ctest runs)
//        hub_emu_test --download <dir>     also download + verify + extract both emulators into <dir> (network, never launched)
#include "emu_formats.h"
#include "emu_saves.h"
#include "emulators.h"
#include "ppsspp.h"
#include "lichii.h"
#include "games.h"
#include "library.h"
#include "logic.h"
#include "real_boot.h"
#include "miniz.h"

#include <chrono>
#include <memory>
#include "plat/plat.h"
#if RH_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <process.h>
#else
#include <unistd.h>
#include <cstdlib>
/* macOS stand-ins for the few Win32 calls the checks below use. */
static int _getpid() { return (int)getpid(); }
static void Sleep(unsigned ms) { plat::sleep_ms(ms); }
/* LOCALAPPDATA (where the snapshots of a user's own install go) is RETROHUB_LOCALAPPDATA on macOS; an empty value = "nowhere to put one" (HOME goes too). */
static void _putenv_s(const char* name, const char* value) {
    const std::string n = std::string(name) == "LOCALAPPDATA" ? "RETROHUB_LOCALAPPDATA" : name;
    setenv(n.c_str(), value, 1);
    if (n == "RETROHUB_LOCALAPPDATA" && !*value) unsetenv("HOME");
}
using hubemu::ERROR_DISK_FULL; using hubemu::ERROR_HANDLE_DISK_FULL; using hubemu::ERROR_SHARING_VIOLATION; using hubemu::ERROR_ACCESS_DENIED;
#endif
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>
#include "dolphin_speed_logic.h"

using namespace hub;
namespace fs = std::filesystem;

static int g_fail = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            ++g_fail;                                                            \
        }                                                                        \
    } while (0)

typedef std::vector<uint8_t> Bytes;

static void put_le32(Bytes& b, size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (8 * i)); }
static void put_le64(Bytes& b, size_t at, uint64_t v) { for (int i = 0; i < 8; ++i) b[at + i] = uint8_t(v >> (8 * i)); }
static void put_be32(Bytes& b, size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (24 - 8 * i)); }
static void put_be64(Bytes& b, size_t at, uint64_t v) { for (int i = 0; i < 8; ++i) b[at + i] = uint8_t(v >> (56 - 8 * i)); }

static bool write_file(const fs::path& p, const Bytes& d) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(reinterpret_cast<const char*>(d.data()), (std::streamsize)d.size());
    return (bool)f;
}
static bool write_text(const fs::path& p, const std::string& t) { return write_file(p, Bytes(t.begin(), t.end())); }
static std::string read_text(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

/* NCSD image with partition 0 at 0x4000: 0x4400 bytes. */
static Bytes make_ncsd(uint64_t title_id, const char* product, bool nocrypto) {
    Bytes b(0x4400, 0);
    std::memcpy(&b[0x100], "NCSD", 4);
    put_le32(b, 0x120, 0x20);     // partition 0 offset (media units) = 0x4000
    put_le32(b, 0x124, 0x1000);
    size_t n = 0x4000;
    std::memcpy(&b[n + 0x100], "NCCH", 4);
    put_le64(b, n + 0x108, title_id);
    put_le64(b, n + 0x118, title_id);
    std::memcpy(&b[n + 0x150], product, std::strlen(product));
    b[n + 0x188 + 7] = nocrypto ? 0x04 : 0x00;
    return b;
}

static void test_3ds_header() {
    Bytes b = make_ncsd(0x0004000000055D00ull, "CTR-P-EKJA", true);
    N3dsInfo i;
    CHECK(parse_3ds_header(b.data(), b.size(), &i));
    CHECK(i.container == "ncsd" && i.serial == "EKJA" && i.product_code == "CTR-P-EKJA");
    CHECK(i.title_id == 0x0004000000055D00ull && i.decrypted && i.is_application);
    CHECK(n3ds_key(i) == "3ds:0004000000055d00");

    Bytes enc = make_ncsd(0x0004000000055D00ull, "CTR-P-EKJA", false);
    CHECK(parse_3ds_header(enc.data(), enc.size(), &i) && !i.decrypted);

    /* truncated: partition 0 lies beyond the buffer */
    CHECK(!parse_3ds_header(b.data(), 0x300, &i));
    /* update title (0004000E) is not an application */
    Bytes upd = make_ncsd(0x0004000E00055D00ull, "CTR-U-EKJA", true);
    CHECK(parse_3ds_header(upd.data(), upd.size(), &i) && !i.is_application);
    /* garbage */
    Bytes junk(0x4400, 0x5A);
    CHECK(!parse_3ds_header(junk.data(), junk.size(), &i));

    /* bare NCCH (.cxi) */
    Bytes cxi(0x400, 0);
    std::memcpy(&cxi[0x100], "NCCH", 4);
    put_le64(cxi, 0x118, 0x0004000000164800ull);
    std::memcpy(&cxi[0x150], "CTR-P-BNDA", 10);
    cxi[0x188 + 7] = 0x04;
    CHECK(parse_3ds_header(cxi.data(), cxi.size(), &i) && i.container == "ncch" && i.serial == "BNDA" && i.decrypted);

    /* 3DSX homebrew */
    Bytes hb(0x40, 0);
    std::memcpy(hb.data(), "3DSX", 4);
    CHECK(parse_3ds_header(hb.data(), hb.size(), &i) && i.container == "3dsx" && n3ds_key(i).empty());

    /* CIA: header 0x2020, cert 0x40, ticket 0x40, TMD (RSA-2048 sig) with the title id at hdr+0x4C */
    Bytes cia(0x2040 + 0x40 + 0x40 + 0x400, 0);
    put_le32(cia, 0, 0x2020);
    put_le32(cia, 8, 0x40);
    put_le32(cia, 0x0C, 0x40);
    put_le32(cia, 0x10, 0x300);
    size_t tmd = 0x2040 + 0x40 + 0x40;   // the header block (0x2020) is padded to 0x2040
    put_be32(cia, tmd, 0x010004);
    size_t hdr = tmd + 4 + 0x100 + 0x3C;
    put_be64(cia, hdr + 0x4C, 0x00040000001B5100ull);
    CHECK(parse_3ds_header(cia.data(), cia.size(), &i));
    CHECK(i.container == "cia" && i.title_id == 0x00040000001B5100ull && i.serial == "001B5100" && i.is_application);

    /* CIA whose TMD header ends exactly before the 8-byte title id: must not read past the buffer */
    CHECK(!parse_3ds_header(cia.data(), tmd + 4 + 0x100 + 0x3C + 0x50, &i));

    CHECK(is_3ds_extension(".3ds") && is_3ds_extension(".zcia") && !is_3ds_extension(".zip") && !is_3ds_extension(".gba"));
    CHECK(is_3ds_zip_entry(".cci") && !is_3ds_zip_entry(".zcci"));
}

/* ZArchive (.wua) with two title folders at the root. */
static Bytes make_wua(bool base_first) {
    std::string a = "000500001019e500_v81", c = "0005000e1019e500_v81";
    if (!base_first) std::swap(a, c);
    Bytes names;
    names.push_back((uint8_t)a.size());
    names.insert(names.end(), a.begin(), a.end());
    size_t second = names.size();
    names.push_back((uint8_t)c.size());
    names.insert(names.end(), c.begin(), c.end());
    Bytes tree(48, 0);
    put_be32(tree, 0, 0x7FFFFFFFu); put_be32(tree, 4, 1); put_be32(tree, 8, 2);          // root dir -> nodes 1..2
    put_be32(tree, 16, 0); put_be32(tree, 20, 3); put_be32(tree, 24, 0);                  // dir A
    put_be32(tree, 32, (uint32_t)second); put_be32(tree, 36, 3); put_be32(tree, 40, 0);   // dir B
    Bytes f(1000, 0xAB);   // fake compressed data
    size_t names_off = f.size();
    f.insert(f.end(), names.begin(), names.end());
    size_t tree_off = f.size();
    f.insert(f.end(), tree.begin(), tree.end());
    size_t foot = f.size();
    f.resize(foot + 144, 0);
    uint64_t total = f.size();
    put_be64(f, foot + 0, 0);   put_be64(f, foot + 8, 1000);              // data
    put_be64(f, foot + 32, names_off); put_be64(f, foot + 40, names.size());
    put_be64(f, foot + 48, tree_off);  put_be64(f, foot + 56, tree.size());
    put_be64(f, foot + 128, total);
    put_be32(f, foot + 136, 0x61bf3a01u);
    put_be32(f, foot + 140, 0x169f52d6u);
    return f;
}

static ReadAtFn reader_for(const Bytes& b) {
    return [&b](uint64_t off, void* buf, size_t n) {
        if (off + n > b.size()) return false;
        std::memcpy(buf, b.data() + off, n);
        return true;
    };
}

static void test_wiiu_formats() {
    for (bool base_first : {true, false}) {
        Bytes w = make_wua(base_first);
        WiiuInfo i;
        CHECK(parse_wua(reader_for(w), w.size(), &i));
        CHECK(i.title_id == 0x000500001019e500ull && i.serial == "000500001019E500" && i.container == "wua");   // base game wins over the update
        CHECK(wiiu_key(i) == "wiiu:000500001019e500");
    }
    Bytes w = make_wua(true);
    WiiuInfo i;
    w[w.size() - 1] ^= 0xFF;   // bad magic
    CHECK(!parse_wua(reader_for(w), w.size(), &i));
    Bytes tiny(10, 0);
    CHECK(!parse_wua(reader_for(tiny), tiny.size(), &i));

    uint64_t t = 0;
    CHECK(parse_meta_xml_title_id("<?xml?><menu><title_id type=\"hexBinary\" length=\"8\">0005000010145000</title_id></menu>", &t) &&
          t == 0x0005000010145000ull);
    CHECK(!parse_meta_xml_title_id("<title_id>123</title_id>", &t));
    CHECK(!parse_meta_xml_title_id("nothing", &t));

    Bytes wud(32, 0);
    std::memcpy(wud.data(), "WUP-P-ALZE", 10);
    CHECK(parse_wud_header(wud.data(), wud.size(), &i) && i.serial == "ALZE" && i.container == "wud" && wiiu_key(i) == "wiiu:wup-p-alze");
    Bytes nowud(32, 'x');
    CHECK(!parse_wud_header(nowud.data(), nowud.size(), &i));

    /* wux: header, one-sector index table, sector 0 */
    Bytes wux(0x20 + 0x8000 * 2, 0);
    std::memcpy(wux.data(), "WUX0", 4);
    put_le32(wux, 4, 0x1099d02e);
    put_le32(wux, 8, 0x8000);
    put_le64(wux, 12, 0x8000);   // one sector uncompressed
    put_le32(wux, 0x20, 0);      // sector 0 -> stored sector 0
    std::memcpy(&wux[0x8000], "WUP-P-AXZE", 10);   // data starts at the first sector-aligned offset after the table
    CHECK(parse_wux(reader_for(wux), wux.size(), &i) && i.serial == "AXZE" && i.container == "wux");
}

static void test_catalog() {
    const GameInfo* g = find_game_for("3ds", "EKJA", "");
    CHECK(g && g->id == "pokex" && g->engine == Engine::Azahar && g->max_players == 2 && g->online && g->genre == "RPG");
    g = find_game_for("3ds", "a2ba", "");
    CHECK(g && g->id == "pokeumoon");
    CHECK(find_game_for("3ds", "ECRA", "") && find_game_for("3ds", "ECLA", "") && find_game_for("3ds", "BNDA", "") &&
          find_game_for("3ds", "BNEA", "") && find_game_for("3ds", "EK2A", "") && find_game_for("3ds", "A2AA", ""));
    CHECK(find_game_for("gba", "EKJA", "") == nullptr);   // system scoped
    g = find_game_for("wiiu", "000500001019E500", "");
    CHECK(g && g->id == "tphd" && g->engine == Engine::Cemu && g->year == 2016 && g->genre == "Adventure");
    CHECK(system_from_short("3ds") == System::N3DS && system_from_short("wiiu") == System::WiiU);
    CHECK(std::string(system_short(System::N3DS)) == "3ds" && std::string(system_name(System::WiiU)) == "Wii U");
}

static void test_library_ids(const fs::path& dir) {
    fs::path games = dir / "games";
    write_file(games / "Pokemon X (USA).3ds", make_ncsd(0x0004000000055D00ull, "CTR-P-EKJA", true));
    write_file(games / "Pokemon Y (USA).cci", make_ncsd(0x0004000000055E00ull, "CTR-P-EK2A", false));   // encrypted
    write_file(games / "Update.3ds", make_ncsd(0x0004000E00055D00ull, "CTR-U-EKJA", true));
    write_file(games / "Zelda.wua", make_wua(true));
    /* loadiine folder */
    write_text(games / "Some Game" / "meta" / "meta.xml",
               "<menu><title_id type=\"hexBinary\" length=\"8\">0005000010145000</title_id></menu>");
    write_file(games / "Some Game" / "code" / "game.rpx", Bytes(64, 1));
    write_file(games / "Homebrew" / "code" / "app.rpx", Bytes(64, 1));   // no meta.xml: not listed
    /* zipped 3DS image */
    {
        Bytes img = make_ncsd(0x0004000000175E00ull, "CTR-P-BNEA", true);
        img.resize(0x20000, 0);
        fs::path z = games / "Pokemon Moon (USA).zip";
        fs::create_directories(z.parent_path());
        mz_zip_archive za;
        std::memset(&za, 0, sizeof za);
        CHECK(mz_zip_writer_init_file(&za, z.u8string().c_str(), 0));
        CHECK(mz_zip_writer_add_mem(&za, "Pokemon Moon (USA).3ds", img.data(), img.size(), MZ_DEFAULT_COMPRESSION));
        CHECK(mz_zip_writer_finalize_archive(&za));
        mz_zip_writer_end(&za);
    }
    library_set_data_dir((dir / "data").u8string());
    auto lib = scan_library({games.u8string()}, nullptr);
    auto find = [&](const std::string& key) -> const GameEntry* {
        for (auto& e : lib) if (e.key == key) return &e;
        return nullptr;
    };
    const GameEntry* x = find("3ds:0004000000055d00");
    CHECK(x && x->system == System::N3DS && x->serial == "EKJA" && x->catalog_id == "pokex" && x->issue.empty() && x->title == "Pokemon X");
    const GameEntry* y = find("3ds:0004000000055e00");
    CHECK(y && y->issue == "encrypted" && y->catalog_id == "pokey");
    CHECK(find("3ds:0004000e00055d00") == nullptr);   // update title: not a game
    const GameEntry* moon = find("3ds:0004000000175e00");
    CHECK(moon && moon->issue == "extract" && moon->path.size() > 4 && moon->path.substr(moon->path.size() - 4) == ".zip");
    CHECK(!fs::exists(dir / "data" / "rom-cache"));   // the zip was only read, nothing extracted
    if (moon) {   // explicit, player-confirmed unzip
        CHECK(extracted_3ds_path(*moon).empty());
        std::string out, err;
        uint64_t last = 0;
        CHECK(!extract_3ds_zip(*moon, [](uint64_t, uint64_t) { return false; }, &out, &err) && err == "cancelled" && extracted_3ds_path(*moon).empty());
        CHECK(extract_3ds_zip(*moon, [&](uint64_t done, uint64_t) { last = done; return true; }, &out, &err));
        CHECK(last == 0x20000 && fs::file_size(fs::u8path(out)) == 0x20000 && extracted_3ds_path(*moon) == out);
        GameEntry back;
        CHECK(identify_game(out, &back) && back.key == moon->key && back.issue.empty());   // the unpacked image is a normal .3ds
        std::error_code ec;
        fs::remove_all(fs::u8path(extract_3ds_dir(*moon)), ec);
    }
    const GameEntry* z = find("wiiu:000500001019e500");
    CHECK(z && z->system == System::WiiU && z->serial == "000500001019E500" && z->catalog_id == "tphd" && z->issue.empty());
    const GameEntry* rpx = find("wiiu:0005000010145000");
    CHECK(rpx && rpx->title == "Some Game");
    int wiiu = 0;
    for (auto& e : lib) if (e.system == System::WiiU) ++wiiu;
    CHECK(wiiu == 2);   // wua + the loadiine folder; the rpx without meta.xml is skipped
    library_set_data_dir("");
}

static void test_save_paths() {
    CHECK(n3ds_save_rel(0x0004000000055D00ull) == "title/00040000/00055d00/data");
    CHECK(n3ds_extdata_rel(0x0004000000055D00ull) == "extdata/00000000/00055d00");
    CHECK(wiiu_save_rel(0x000500001019E500ull) == "usr/save/00050000/1019e500");
    CHECK(hubemu::title_id_from_key("3ds:0004000000055d00") == 0x0004000000055D00ull);
    CHECK(hubemu::title_id_from_key("wiiu:000500001019e500") == 0x000500001019E500ull);
    CHECK(hubemu::title_id_from_key("3ds:file-homebrew") == 0);
    CHECK(hubemu::title_id_from_key("wiiu:wup-p-alze") == 0);

    /* Cemu data-dir rules, with a fake file system */
    std::set<std::string> dirs, files;
    std::map<std::string, std::string> text;
    FsProbe p;
    p.dir_exists = [&](const std::string& s) { return dirs.count(s) > 0; };
    p.file_exists = [&](const std::string& s) { return files.count(s) > 0; };
    p.read_text = [&](const std::string& s) { auto it = text.find(s); return it == text.end() ? std::string() : it->second; };
#if RH_WIN
    CemuDirs d = cemu_dirs_for("C:\\Cemu_2.6", "C:\\Users\\me\\AppData\\Roaming", p);
    CHECK(!d.portable && d.user_data == "C:\\Users\\me\\AppData\\Roaming\\Cemu" && d.mlc == "C:\\Users\\me\\AppData\\Roaming\\Cemu\\mlc01");
    files.insert("C:\\Cemu_2.6\\settings.xml");
    d = cemu_dirs_for("C:\\Cemu_2.6\\", "C:\\AppData", p);
    CHECK(d.portable && d.user_data == "C:\\Cemu_2.6" && d.mlc == "C:\\Cemu_2.6\\mlc01");
    dirs.insert("C:\\Cemu_2.6\\portable");
    d = cemu_dirs_for("C:\\Cemu_2.6", "C:\\AppData", p);
    CHECK(d.portable && d.user_data == "C:\\Cemu_2.6\\portable");
    text["C:\\Cemu_2.6\\portable\\settings.xml"] = "<content><mlc_path>D:\\Wiiu\\mlc</mlc_path></content>";
    d = cemu_dirs_for("C:\\Cemu_2.6", "C:\\AppData", p);
    CHECK(d.mlc == "D:\\Wiiu\\mlc");
#else
    CemuDirs d = cemu_dirs_for("/Apps/Cemu_2.6", "/Users/me/Library/Application Support", p);
    CHECK(!d.portable && d.user_data == "/Users/me/Library/Application Support/Cemu" && d.mlc == "/Users/me/Library/Application Support/Cemu/mlc01");
    files.insert("/Apps/Cemu_2.6/settings.xml");
    d = cemu_dirs_for("/Apps/Cemu_2.6/", "/AppData", p);
    CHECK(d.portable && d.user_data == "/Apps/Cemu_2.6" && d.mlc == "/Apps/Cemu_2.6/mlc01");
    dirs.insert("/Apps/Cemu_2.6/portable");
    d = cemu_dirs_for("/Apps/Cemu_2.6", "/AppData", p);
    CHECK(d.portable && d.user_data == "/Apps/Cemu_2.6/portable");
    text["/Apps/Cemu_2.6/portable/settings.xml"] = "<content><mlc_path>/Wiiu/mlc</mlc_path></content>";
    d = cemu_dirs_for("/Apps/Cemu_2.6", "/AppData", p);
    CHECK(d.mlc == "/Wiiu/mlc");
#endif
    CHECK(cemu_settings_mlc_path("<mlc_path></mlc_path>").empty() && cemu_settings_mlc_path("<mlc_path/>").empty());
}

static void set_mtime(const fs::path& p, int seconds_ago) {
    fs::last_write_time(p, fs::file_time_type::clock::now() - std::chrono::seconds(seconds_ago));
}

static void test_tree_sync(const fs::path& dir) {
    fs::path a = dir / "a", b = dir / "b", bk = dir / "bk";
    write_text(a / "x" / "one.sav", "AAAA");
    write_text(a / "two.sav", "BBBB");
    TreeSyncReport r = sync_tree_newest(a.u8string(), b.u8string(), bk.u8string(), "t1");
    CHECK(r.ok && r.copied == 2 && read_text(b / "x" / "one.sav") == "AAAA");
    r = sync_tree_newest(a.u8string(), b.u8string(), bk.u8string(), "t1");
    CHECK(r.copied == 0 && r.identical == 2);   // idempotent

    /* source newer: wins, old destination file kept as a backup */
    write_text(a / "two.sav", "NEW!");
    set_mtime(a / "two.sav", 0);
    set_mtime(b / "two.sav", 100);
    r = sync_tree_newest(a.u8string(), b.u8string(), bk.u8string(), "t2");
    CHECK(r.copied == 1 && r.backed_up == 1 && read_text(b / "two.sav") == "NEW!" && read_text(bk / "two.sav.t2") == "BBBB");

    /* destination newer: left alone */
    write_text(a / "x" / "one.sav", "OLD?");
    set_mtime(a / "x" / "one.sav", 500);
    r = sync_tree_newest(a.u8string(), b.u8string(), bk.u8string(), "t3");
    CHECK(r.kept == 1 && r.copied == 0 && read_text(b / "x" / "one.sav") == "AAAA");

    /* clock skew: with a manifest the side that changed since the last agreement wins, whatever its mtime says */
    {
        fs::path sa = dir / "sa", sb = dir / "sb";
        write_text(sa / "f.sav", "v1");
        SyncManifest man;
        CHECK(sync_tree_newest(sa.u8string(), sb.u8string(), "", "t", &man, "k/").copied == 1);
        write_text(sa / "f.sav", "v2-edited-on-skewed-pc");
        set_mtime(sa / "f.sav", 5000);   // its clock is far behind: older than sb's copy
        TreeSyncReport rr = sync_tree_newest(sa.u8string(), sb.u8string(), (dir / "skbk").u8string(), "local.20260101-000001", &man, "k/");
        CHECK(rr.copied == 1 && read_text(sb / "f.sav") == "v2-edited-on-skewed-pc");
        write_text(sa / "f.sav", "v1");   // without a manifest the older mtime loses
        set_mtime(sa / "f.sav", 9000);
        CHECK(sync_tree_newest(sa.u8string(), sb.u8string(), "", "t").kept == 1 && read_text(sb / "f.sav") == "v2-edited-on-skewed-pc");
        /* backups are pruned to the newest 10 per file; identical content makes no backup */
        fs::path pa = dir / "pa", pb = dir / "pb", pbk = dir / "pbk";
        write_text(pb / "g.sav", "start");
        for (int i = 0; i < 14; ++i) {
            write_text(pa / "g.sav", "ver" + std::to_string(i));
            set_mtime(pa / "g.sav", 100 - i);
            set_mtime(pb / "g.sav", 3000);
            char tg[40];
            std::snprintf(tg, sizeof tg, "local.20260101-0000%02d", i);
            sync_tree_newest(pa.u8string(), pb.u8string(), pbk.u8string(), tg);
        }
        int nb = 0;
        for (auto& de : fs::directory_iterator(pbk)) { (void)de; ++nb; }
        CHECK(nb == 10);
        CHECK(sync_tree_newest(pa.u8string(), pb.u8string(), pbk.u8string(), "local.zzz").identical == 1);
    }
    /* two backups of one file with the same stamp (two syncs into one _conflicts folder within a second) never replace each other */
    {
        fs::path ca = dir / "ca", cb = dir / "cb", cbk = dir / "cbk";
        write_text(cb / "h.sav", "first");
        set_mtime(cb / "h.sav", 300);
        write_text(ca / "h.sav", "second");
        set_mtime(ca / "h.sav", 200);
        CHECK(sync_tree_newest(ca.u8string(), cb.u8string(), cbk.u8string(), "local.20260101-000000").backed_up == 1);
        write_text(ca / "h.sav", "third");
        set_mtime(ca / "h.sav", 100);
        CHECK(sync_tree_newest(ca.u8string(), cb.u8string(), cbk.u8string(), "local.20260101-000000").backed_up == 1);
        CHECK(read_text(cb / "h.sav") == "third");
        bool first = false, second = false;
        int n = 0;
        for (auto& de : fs::directory_iterator(cbk)) { ++n; const std::string t = read_text(de.path()); first |= t == "first"; second |= t == "second"; }
        CHECK(n == 2 && first && second);   // the first backup used to be overwritten by the second
    }

    /* missing source is fine; nothing is ever deleted */
    r = sync_tree_newest((dir / "nope").u8string(), b.u8string(), "", "t");
    CHECK(r.ok && r.copied == 0);
    CHECK(tree_has_files(b.u8string()) && !tree_has_files((dir / "empty").u8string()));
    fs::create_directories(dir / "empty" / "sub");
    CHECK(!tree_has_files((dir / "empty").u8string()));
}

static void test_sessions(const fs::path& dir) {
    /* ---- 3DS: vault <-> <install>\user\sdmc\Nintendo 3DS\<id0>\<id1> ---- */
    fs::path inst3 = dir / "azahar";
    fs::path vault = dir / "vault";
    fs::path battery = vault / "3ds" / "3ds-0004000000055d00" / "battery";
    fs::create_directories(inst3);
    hubemu::Install ai;
    ai.dir = inst3.u8string();
    ai.exe = (inst3 / "azahar.exe").u8string();
    ai.managed = true;
    GameEntry e;
    e.system = System::N3DS;
    e.key = "3ds:0004000000055d00";
    std::string zeros(32, '0');
    fs::path sd = inst3 / "user" / "sdmc" / "Nintendo 3DS" / zeros / zeros;
    CHECK(n3ds_sd_root((inst3 / "user").u8string()) == sd.u8string());   // not created yet: the all-zero ids

    /* PC 1 played: save exists only in the emulator */
    write_text(sd / "title" / "00040000" / "00055d00" / "data" / "00000001.sav", "SAVE-PC1");
    hubemu::SaveSession s = hubemu::begin_session(e, ai, battery.u8string(), vault.u8string());
    CHECK(s.active && s.rels.size() == 2);
    hubemu::end_session(s);
    CHECK(read_text(battery / "title" / "00040000" / "00055d00" / "data" / "00000001.sav") == "SAVE-PC1");

    /* PC 2: fresh emulator dir, the vault copy is restored before launch */
    fs::remove_all(inst3 / "user");
    s = hubemu::begin_session(e, ai, battery.u8string(), vault.u8string());
    CHECK(read_text(sd / "title" / "00040000" / "00055d00" / "data" / "00000001.sav") == "SAVE-PC1");
    /* the game updates its save; after the session the vault follows */
    write_text(sd / "title" / "00040000" / "00055d00" / "data" / "00000001.sav", "SAVE-PC2");
    set_mtime(sd / "title" / "00040000" / "00055d00" / "data" / "00000001.sav", 0);
    set_mtime(battery / "title" / "00040000" / "00055d00" / "data" / "00000001.sav", 60);
    hubemu::end_session(s);
    CHECK(read_text(battery / "title" / "00040000" / "00055d00" / "data" / "00000001.sav") == "SAVE-PC2");
    CHECK(fs::exists(vault / "_conflicts" / "3ds" / "3ds-0004000000055d00" / "battery" / "title" / "00040000" / "00055d00" / "data"));   // old copy kept
    /* homebrew has no title id: no mapping */
    GameEntry hb;
    hb.system = System::N3DS;
    hb.key = "3ds:file-homebrew";
    CHECK(!hubemu::begin_session(hb, ai, battery.u8string(), vault.u8string()).active);

    /* ---- Wii U managed: <install>\portable\mlc01\usr\save\00050000\<lo> ---- */
    fs::path instc = dir / "cemu";
    fs::create_directories(instc);
    hubemu::Install ci;
    ci.dir = instc.u8string();
    ci.exe = (instc / "Cemu.exe").u8string();
    ci.managed = true;
    GameEntry w;
    w.system = System::WiiU;
    w.key = "wiiu:000500001019e500";
    fs::path vb = vault / "wiiu" / "wiiu-000500001019e500" / "battery";
    fs::path save = instc / "portable" / "mlc01" / "usr" / "save" / "00050000" / "1019e500" / "user" / "80000001" / "slot.sav";
    write_text(save, "ZELDA1");
    s = hubemu::begin_session(w, ci, vb.u8string(), vault.u8string());
    CHECK(s.active && s.rels.size() == 2 && s.rels[0] == "usr/save/00050000/1019e500" && s.rels[1] == "usr/save/0005000e/1019e500");
    hubemu::end_session(s);
    CHECK(read_text(vb / "usr" / "save" / "00050000" / "1019e500" / "user" / "80000001" / "slot.sav") == "ZELDA1");

    /* ---- Wii U in the user's own install: the newest save wins; their copy is snapshotted (never pruned) before it is replaced ---- */
    _putenv_s("LOCALAPPDATA", (dir / "localappdata").u8string().c_str());   // where the snapshots go (save-backups)
    const fs::path snaps = dir / "localappdata" / "RetroHub" / "save-backups";
    auto snap_files = [&]() { int n = 0; std::error_code ec; for (fs::recursive_directory_iterator it(snaps, ec), end; !ec && it != end; it.increment(ec)) if (it->is_regular_file(ec)) ++n; return n; };
    auto snap_has = [&](const char* text) { std::error_code ec; for (fs::recursive_directory_iterator it(snaps, ec), end; !ec && it != end; it.increment(ec)) if (it->is_regular_file(ec) && read_text(it->path()) == text) return true; return false; };
    fs::path user_inst = dir / "usercemu";
    fs::create_directories(user_inst / "portable");   // portable user data inside their install
    hubemu::Install ui;
    ui.dir = user_inst.u8string();
    ui.exe = (user_inst / "Cemu.exe").u8string();
    ui.managed = false;
    fs::path usave = user_inst / "portable" / "mlc01" / "usr" / "save" / "00050000" / "1019e500" / "user" / "80000001" / "slot.sav";
    fs::path vslot = vb / "usr" / "save" / "00050000" / "1019e500" / "user" / "80000001" / "slot.sav";
    s = hubemu::begin_session(w, ui, vb.u8string(), vault.u8string());   // empty: restored from the vault, nothing of theirs to snapshot
    CHECK(s.own_install && read_text(usave) == "ZELDA1" && snap_files() == 0);
    write_text(usave, "THEIR-OWN");   // now "their" newer progress exists
    set_mtime(vslot, 300);
    hubemu::end_session(s);
    CHECK(read_text(usave) == "THEIR-OWN");   // their save untouched
    CHECK(read_text(vslot) == "THEIR-OWN");   // copied into the vault
    /* the install is the newer side: it is left alone, no snapshot is needed */
    s = hubemu::begin_session(w, ui, vb.u8string(), vault.u8string());
    CHECK(read_text(usave) == "THEIR-OWN" && snap_files() == 0);
    hubemu::end_session(s);
    /* the vault holds a newer save (pulled from another PC): it is applied, and their copy is snapshotted first */
    write_text(vslot, "FROM-OTHER-PC");
    set_mtime(vslot, 0);
    set_mtime(usave, 600);
    s = hubemu::begin_session(w, ui, vb.u8string(), vault.u8string());
    CHECK(read_text(usave) == "FROM-OTHER-PC");
    CHECK(snap_files() == 1 && snap_has("THEIR-OWN"));   // <save-backups>\<game>\<stamp>-before-cemu-launch\...
    hubemu::end_session(s);
    CHECK(read_text(vslot) == "FROM-OTHER-PC");
    /* a later local edit is newer than the vault again: kept, and the earlier snapshot is still there */
    write_text(usave, "NEWER-LOCAL");
    set_mtime(vslot, 900);
    s = hubemu::begin_session(w, ui, vb.u8string(), vault.u8string());
    CHECK(read_text(usave) == "NEWER-LOCAL" && snap_files() == 1 && snap_has("THEIR-OWN"));
    hubemu::end_session(s);
    CHECK(read_text(vslot) == "NEWER-LOCAL");

    /* no snapshot, no overwrite: when the snapshot cannot be made, their save is left exactly as it is */
    write_text(vslot, "VAULT-X");
    set_mtime(vslot, 0);
    set_mtime(usave, 700);
    _putenv_s("LOCALAPPDATA", "");   // removes the variable: nowhere to put a snapshot
    s = hubemu::begin_session(w, ui, vb.u8string(), vault.u8string());
    CHECK(read_text(usave) == "NEWER-LOCAL" && !s.error.empty() && snap_files() == 1);
    hubemu::end_session(s);
    write_text(vslot, "VAULT-X");
    set_mtime(vslot, 0);
    fs::create_directories(dir / "blocked");
    write_text(dir / "blocked" / "RetroHub", "i am a file, so RetroHub\\save-backups cannot be created");
    _putenv_s("LOCALAPPDATA", (dir / "blocked").u8string().c_str());
    s = hubemu::begin_session(w, ui, vb.u8string(), vault.u8string());
    CHECK(read_text(usave) == "NEWER-LOCAL" && !s.error.empty());   // the snapshot copy failed: not overwritten
    hubemu::end_session(s);
    write_text(vslot, "VAULT-X");
    set_mtime(vslot, 0);
    _putenv_s("LOCALAPPDATA", (dir / "localappdata").u8string().c_str());
    s = hubemu::begin_session(w, ui, vb.u8string(), vault.u8string());   // a snapshot is possible again: applied, with the old copy saved first
    CHECK(read_text(usave) == "VAULT-X" && s.error.empty() && snap_has("NEWER-LOCAL"));
    hubemu::end_session(s);

    /* ---- wud/wux: no readable title id; the changed folder during the session is picked up ---- */
    GameEntry wud;
    wud.system = System::WiiU;
    wud.key = "wiiu:wup-p-alze";
    fs::path vb2 = vault / "wiiu" / "wiiu-wup-p-alze" / "battery";
    set_mtime(save, 500);   // the other title (played earlier) must not look like it changed during this session
    s = hubemu::begin_session(wud, ci, vb2.u8string(), vault.u8string());
    CHECK(s.active && s.wiiu_unknown_title && s.rels.empty());
    write_text(instc / "portable" / "mlc01" / "usr" / "save" / "00050000" / "10aa0000" / "user" / "s.sav", "NEWGAME");
    hubemu::end_session(s);
    CHECK(read_text(vb2 / "usr" / "save" / "00050000" / "10aa0000" / "user" / "s.sav") == "NEWGAME");
    s = hubemu::begin_session(wud, ci, vb2.u8string(), vault.u8string());
    CHECK(s.rels.size() == 1 && s.rels[0] == "usr/save/00050000/10aa0000");   // next session knows the folder

    /* ---- no vault folder, or a relative one: nothing is mapped and nothing lands beside the current folder. Until saves-F4 the Wii U
     * remote-play host passed "" and its save went to <install>\usr\save\... and <install>\.sync\emu--.json. ---- */
    {
        std::error_code ec;
        const fs::path cwd0 = fs::current_path(ec);
        const fs::path here = dir / "cwd";
        fs::create_directories(here);
        fs::current_path(here, ec);
        for (const std::string& bad : {std::string(), std::string("relative\\battery"), std::string("\\")}) {
            hubemu::SaveSession b = hubemu::begin_session(w, ci, bad, vault.u8string());
            CHECK(!b.active && !b.error.empty() && b.rels.empty() && b.manifest_path.empty());
            hubemu::end_session(b);
            CHECK(!b.active);
        }
#if RH_WIN
        CHECK(!hubemu::begin_session(w, ci, "C:battery", vault.u8string()).active);   // drive-relative: the current folder of drive C
#endif
        CHECK(fs::is_empty(here, ec));   // no usr\save\..., no .sync\emu--.json
        fs::current_path(cwd0, ec);
        CHECK(read_text(save) == "ZELDA1");   // the emulator's own save is untouched
        /* what counts as a vault folder (pure, no disk access: a UNC path is never looked up) */
#if RH_WIN
        CHECK(hubemu::vault_battery_ok("C:\\Users\\x\\vault\\wiiu\\g\\battery") && hubemu::vault_battery_ok("C:/Users/x/vault/wiiu/g/battery/"));
        CHECK(hubemu::vault_battery_ok("\\\\nas\\share\\vault\\wiiu\\g\\battery") && hubemu::vault_battery_ok("//nas/share/vault/wiiu/g/battery"));
        CHECK(hubemu::vault_battery_ok("\\\\?\\C:\\vault\\wiiu\\g\\battery"));
        CHECK(!hubemu::vault_battery_ok("") && !hubemu::vault_battery_ok("\\") && !hubemu::vault_battery_ok("C:foo\\battery") && !hubemu::vault_battery_ok("C:"));
        CHECK(!hubemu::vault_battery_ok("vault\\wiiu\\g\\battery") && !hubemu::vault_battery_ok("\\vault\\battery") && !hubemu::vault_battery_ok("..\\battery"));
        CHECK(!hubemu::vault_battery_ok("C:\\bad\xEB\xFF"));   // not UTF-8: refused, never throws
#else
        CHECK(hubemu::vault_battery_ok("/Users/x/vault/wiiu/g/battery") && hubemu::vault_battery_ok("/Users/x/vault/wiiu/g/battery/"));
        CHECK(!hubemu::vault_battery_ok("") && !hubemu::vault_battery_ok("relative/battery"));
        CHECK(!hubemu::vault_battery_ok("vault/wiiu/g/battery") && !hubemu::vault_battery_ok("../battery") && !hubemu::vault_battery_ok("battery"));
        CHECK(!hubemu::vault_battery_ok("/bad\xEB\xFF"));   // not UTF-8: refused, never throws
#endif
        /* forward slashes are fine: a real session from "C:/.../battery" */
        std::string fwd = vb.u8string();
        for (char& c : fwd) if (c == '\\') c = '/';
        hubemu::SaveSession f = hubemu::begin_session(w, ci, fwd + "/", vault.u8string());
        CHECK(f.active && f.error.empty() && f.rels.size() == 2);
        hubemu::end_session(f);
        CHECK(f.error.empty() && read_text(vb / "usr" / "save" / "00050000" / "1019e500" / "user" / "80000001" / "slot.sav") == "ZELDA1");
    }
}

static void test_config() {
    std::string ini = hubemu::azahar_config_patch("[Renderer]\nresolution_factor = 2\n");
    CHECK(ini.find("resolution_factor = 2") != std::string::npos);   // existing content kept
    CHECK(ini.find("[Controls]") != std::string::npos);
    CHECK(ini.find("button_a\\default = false") != std::string::npos);
    CHECK(ini.find("button_a = \"engine:sdl,api:controller,button:1,maptype:all,port:0\"") != std::string::npos);
    CHECK(ini.find("circle_pad = \"engine:sdl,api:controller,axis_x:0,axis_y:1") != std::string::npos);
    CHECK(ini.find("confirmClose = false") != std::string::npos && ini.find("check_for_update_on_start = false") != std::string::npos);
    CHECK(hubemu::azahar_config_patch(ini) == ini);   // idempotent
    {   // UI language pinned to English (every launch, managed Azahar); other lines kept
        const std::string l = hubemu::azahar_pin_language("[Paths]\nlanguage\\default=true\nlanguage=de\ngamedirs=x\n[UI]\nconfirmClose=false\n");
        CHECK(hubui::ini_get(l, "Paths", "language") == "en" && hubui::ini_get(l, "Paths", "language\\default") == "false" && hubui::ini_get(l, "Paths", "gamedirs") == "x" && hubui::ini_get(l, "UI", "confirmClose") == "false" &&hubui::ini_get(l, "UI", "language").empty());
        CHECK(hubemu::azahar_pin_language(l) == l && hubui::ini_get(hubemu::azahar_pin_language(""), "Paths", "language") == "en");
    }

    std::string st = hubemu::cemu_default_settings_xml();
    CHECK(st.find("<content>") != std::string::npos && st.find("<check_update>false</check_update>") != std::string::npos);
    std::string pad = hubemu::cemu_gamepad_profile_xml();
    CHECK(pad.find("<type>Wii U GamePad</type>") != std::string::npos && pad.find("<api>XInput</api>") != std::string::npos);
    CHECK(pad.find("<uuid>0</uuid>") != std::string::npos);
    size_t entries = 0;
    for (size_t p = pad.find("<entry>"); p != std::string::npos; p = pad.find("<entry>", p + 1)) ++entries;
    CHECK(entries == 24);

#if RH_WIN
    CHECK(hubemu::azahar_args("C:\\g\\x.3ds", true) == "-f \"C:\\g\\x.3ds\"");
    CHECK(hubemu::azahar_args("C:\\g\\x.3ds", false) == "-w \"C:\\g\\x.3ds\"");
    CHECK(hubemu::cemu_args("D:\\w\\z.wua", true) == "-g \"D:\\w\\z.wua\" -f");
    CHECK(hubemu::cemu_args("D:\\w\\z.wua", false) == "-g \"D:\\w\\z.wua\"");
#else   // (macOS: winutil::quote_arg is POSIX single-quote quoting)
    CHECK(hubemu::azahar_args("/g/x 1.3ds", true) == "-f '/g/x 1.3ds'");
    CHECK(hubemu::azahar_args("/g/x.3ds", false) == "-w '/g/x.3ds'");
    CHECK(hubemu::cemu_args("/w/z.wua", true) == "-g '/w/z.wua' -f");
    CHECK(hubemu::cemu_args("/w/z.wua", false) == "-g '/w/z.wua'");
#endif

    /* Dolphin */
    CHECK(std::string(hubemu::release(hubemu::Kind::Dolphin).sha256).size() == 64 && hubemu::kind_for(hub::System::GC) == hubemu::Kind::Dolphin);
#if RH_WIN
    CHECK(hubemu::dolphin_args("D:\\g\\m.iso", true, "C:\\c\\GCI") ==
          "-b -C Dolphin.Display.Fullscreen=True -C Dolphin.Core.SlotA=8 -C \"Dolphin.Core.GCIFolderAPathOverride=C:\\c\\GCI\" -e \"D:\\g\\m.iso\"");
#else
    CHECK(hubemu::dolphin_args("/g/m.iso", true, "/c/GCI") ==
          "-b -C Dolphin.Display.Fullscreen=True -C Dolphin.Core.SlotA=8 -C 'Dolphin.Core.GCIFolderAPathOverride=/c/GCI' -e '/g/m.iso'");
#endif
    hubemu::DolphinPads none, two;
    two.xinput[1] = true;
    std::string di = hubemu::dolphin_dolphin_ini_patch("", none);
    CHECK(di.find("[Input]") != std::string::npos && di.find("BackgroundInput = False") != std::string::npos);   // Dolphin ignores the pad while the hub menu has focus
    CHECK(hubemu::dolphin_dolphin_ini_patch("[Input]\nBackgroundInput = True\n", none).find("BackgroundInput = False") != std::string::npos);   // an old True is turned off
    CHECK(di.find("ConfirmStop = False") != std::string::npos && di.find("PermissionAsked = True") != std::string::npos);
    CHECK(di.find("SIDevice0 = 6") != std::string::npos && di.find("SIDevice1 = 0") != std::string::npos);
    CHECK(hubemu::dolphin_dolphin_ini_patch("", two).find("SIDevice1 = 6") != std::string::npos);
    hubemu::DolphinPads ad;
    ad.adapter = true;
    CHECK(hubemu::dolphin_dolphin_ini_patch("", ad).find("SIDevice3 = 12") != std::string::npos);
    CHECK(di.find("CPUThread = True") != std::string::npos);   // dual core offline
    CHECK(hubemu::dolphin_dolphin_ini_patch("[Core]\nCPUThread = False\n", none).find("CPUThread = True") != std::string::npos);   // a netplay-era False is restored
    CHECK(hubemu::dolphin_dolphin_ini_patch(di, none) == di);   // idempotent
    std::string pi = hubemu::dolphin_pad_ini("", none);
    CHECK(pi.find("[GCPad1]") != std::string::npos && pi.find("[GCPad4]") != std::string::npos);
    CHECK(pi.find("Device = XInput/3/Gamepad") != std::string::npos);
    CHECK(pi.find("Buttons/Z = `Shoulder R` | `DInput/0/Keyboard Mouse:D`") != std::string::npos);   // keyboard only on port 1
    CHECK(pi.find("Buttons/Z = `Shoulder R`\n") != std::string::npos || pi.find("Buttons/Z = `Shoulder R`\r\n") != std::string::npos);
    CHECK(hubemu::dolphin_gfx_ini_patch("").find("ShaderCompilationMode = 2") != std::string::npos);
    // per-game settings
    hub::gs::Values v = hub::gs::defaults_for(hub::System::GC);
    v["gc.res"] = "4"; v["gc.widescreen"] = "true";
    std::string gx = hubemu::dolphin_gfx_apply("[Settings]\nInternalResolution = 2\n", v);
    CHECK(gx.find("InternalResolution = 4") != std::string::npos && gx.find("wideScreenHack = True") != std::string::npos);
    hub::gs::Values a3 = hub::gs::defaults_for(hub::System::N3DS);
    a3["3ds.res"] = "3"; a3["3ds.layout"] = "side";
    std::string az = hubemu::azahar_config_apply("", a3);
    CHECK(az.find("resolution_factor=3") != std::string::npos || az.find("resolution_factor = 3") != std::string::npos);
    CHECK(az.find("layout_option=3") != std::string::npos || az.find("layout_option = 3") != std::string::npos);
    hub::gs::Values w = hub::gs::defaults_for(hub::System::WiiU);
    std::string cx = "<content><GraphicPack><Entry/></GraphicPack></content>";
    w["wiiu.graphic_packs"] = "false";
    std::string off = hubemu::cemu_settings_apply(cx, w);
    CHECK(off.find("<GraphicPack>") == std::string::npos && off.find("GraphicPack_off_by_retrohub") != std::string::npos);
    w["wiiu.graphic_packs"] = "true";
    CHECK(hubemu::cemu_settings_apply(off, w) == cx);
}

static std::string U8(const wchar_t* w) { std::string o; for (; *w; ++w) o += (char)*w; return o; }   // (ASCII names)
/* The executable of a kind's real pin, relative to its install folder ("lichii.exe" on Windows, the .app bundle path on macOS). */
static fs::path pin_exe(hubemu::Kind k) { return fs::u8path(U8(hubemu::release(k).exe)); }
static void test_prepare_and_find(const fs::path& dir) {
    fs::path az = dir / "root" / "azahar";
    hubemu::prepare_azahar(az.u8string());
    CHECK(fs::is_directory(az / "user" / "config") && fs::is_directory(az / "user" / "sdmc"));
    std::string cfg = read_text(az / "user" / "config" / "qt-config.ini");
    CHECK(cfg.find("button_start = ") != std::string::npos);
    write_text(az / "user" / "config" / "qt-config.ini", "[Controls]\nbutton_a = \"user-choice\"\n");
    hubemu::prepare_azahar(az.u8string());   // marker present: the player's own mapping stays
    CHECK(read_text(az / "user" / "config" / "qt-config.ini").find("user-choice") != std::string::npos);

    fs::path ce = dir / "root" / "cemu";
    hubemu::prepare_cemu_managed(ce.u8string());
    CHECK(fs::exists(ce / "portable" / "settings.xml") && fs::exists(ce / "portable" / "controllerProfiles" / "controller0.xml"));

    /* discovery: an install above the game file wins and is flagged unmanaged; otherwise RetroHub's own */
    fs::path user_cemu = dir / "Everything" / "Cemu_2.6";
#if RH_WIN
    const fs::path cemu_rel = "Cemu.exe";
#else
    const fs::path cemu_rel = fs::path("Cemu.app") / "Contents" / "MacOS" / "Cemu";   // (macOS: the app bundle's executable)
#endif
    write_text(user_cemu / cemu_rel, "x");
    write_text(user_cemu / "game" / "TPHD.wua", "x");
    hubemu::Install i = hubemu::find(hubemu::Kind::Cemu, "", (user_cemu / "game" / "TPHD.wua").u8string(), (dir / "root").u8string());
    CHECK(i.exe == (user_cemu / cemu_rel).u8string() && !i.managed);
    write_text(ce / cemu_rel, "x");
    i = hubemu::find(hubemu::Kind::Cemu, (ce / cemu_rel).u8string(), "", (dir / "root").u8string());
    CHECK(i.exe == (ce / cemu_rel).u8string() && !i.managed);   // an explicit Settings path is honored
    i = hubemu::find(hubemu::Kind::Azahar, "", "", (dir / "root").u8string());
    CHECK(i.exe.empty());   // not downloaded yet
#if RH_WIN
    const fs::path az_rel = "azahar.exe";
#else
    const fs::path az_rel = fs::u8path(U8(hubemu::release(hubemu::Kind::Azahar).exe));   // the macOS pin's bundle path
#endif
    write_text(az / az_rel, "x");
    i = hubemu::find(hubemu::Kind::Azahar, "", "", (dir / "root").u8string());
    CHECK(i.exe.empty());   // exe without the install marker = an incomplete install
    write_text(az / "retrohub-install.txt", "Azahar test");
    i = hubemu::find(hubemu::Kind::Azahar, "", "", (dir / "root").u8string());
    CHECK(i.managed && i.exe == (az / az_rel).u8string());

    /* Dolphin: defaults once, user edits survive, per-launch ports follow the pads; old layout is tidied without touching saves */
    fs::path dd = dir / "dol";
    hubemu::DolphinPads none, two;
    two.xinput[1] = true;
    hubemu::prepare_dolphin(dd.u8string(), none);
#if RH_WIN
    CHECK(fs::exists(dd / "portable.txt") && fs::exists(dd / "User" / "Config" / "GCPadNew.ini"));
#else   // macOS: no portable.txt (it would have to sit inside the signed .app); DOLPHIN_EMU_USERPATH points Dolphin at <install>/User
    CHECK(!fs::exists(dd / "portable.txt") && fs::exists(dd / "User" / "Config" / "GCPadNew.ini"));
#endif
    write_text(dd / "User" / "Config" / "GCPadNew.ini", "[GCPad1]\nButtons/A = custom\n");
    std::string di = read_text(dd / "User" / "Config" / "Dolphin.ini");
    write_text(dd / "User" / "Config" / "Dolphin.ini", hubui::ini_set(di, "Interface", "ConfirmStop", "True"));
    hubemu::prepare_dolphin(dd.u8string(), two);
    CHECK(read_text(dd / "User" / "Config" / "GCPadNew.ini").find("custom") != std::string::npos);
    std::string di2 = read_text(dd / "User" / "Config" / "Dolphin.ini");
    CHECK(di2.find("ConfirmStop = False") != std::string::npos && di2.find("SIDevice1 = 6") != std::string::npos);   // forced every launch: a "stop?" dialog would pop up over the game on Back+Start
    /* real console startup: SkipIPL is True after every prepare (also online), real boot flips it for one launch only */
    CHECK(hubui::ini_get(di2, "Core", "SkipIPL") == "True");
    write_text(dd / "User" / "Config" / "Dolphin.ini", hub::realboot::dolphin_skip_ipl(di2, false));
    CHECK(hubui::ini_get(read_text(dd / "User" / "Config" / "Dolphin.ini"), "Core", "SkipIPL") == "False");
    hubemu::prepare_dolphin(dd.u8string(), two);
    CHECK(hubui::ini_get(read_text(dd / "User" / "Config" / "Dolphin.ini"), "Core", "SkipIPL") == "True");
    {   /* Speed row: Core EmulationSpeed back to 1.0 each launch, speed hotkeys in Hotkeys.ini, user's other hotkeys kept */
        CHECK(hubui::ini_get(read_text(dd / "User" / "Config" / "Dolphin.ini"), "Core", "EmulationSpeed") == "1.0");
        std::string hk = read_text(dd / "User" / "Config" / "Hotkeys.ini");
        CHECK(hk.find("Emulation Speed/Increase Emulation Speed = `DSUClient/0/RHSpeed:Options` | @(Ctrl+Shift+F13)") != std::string::npos);
        CHECK(hk.find("Emulation Speed/Decrease Emulation Speed = `DSUClient/0/RHSpeed:Share` | @(Ctrl+Shift+F14)") != std::string::npos);
        CHECK(hubui::ini_get(read_text(dd / "User" / "Config" / "Dolphin.ini"), "General", "HotkeysRequireFocus") == "False");
        /* Leave-game combo (Back + Start held 1 s) does NOT use a Dolphin hotkey: the hub watches the pads (pad_exit_watch, launch.cpp) and
         * posts WM_CLOSE to Dolphin, so unbinding the keyboard hotkeys cannot affect it: */
        CHECK(hubui::ini_get(hk, "Hotkeys", "General/Stop").empty());   // nothing the combo needs lives in Hotkeys.ini
        std::string dsu = read_text(dd / "User" / "Config" / "DSUClient.ini");
        CHECK(hubui::ini_get(dsu, "Server", "Enabled") == "True" && hubui::ini_get(dsu, "Server", "Entries") == "RHSpeed:127.0.0.1:26761;");
        CHECK(hubemu::dolphin_dsu_ini(dsu) == dsu);   // idempotent
        CHECK(hubui::ini_get(hubemu::dolphin_dsu_ini("[Server]\nEntries = Other:1.2.3.4:5;\n"), "Server", "Entries") == "Other:1.2.3.4:5;RHSpeed:127.0.0.1:26761;");
        CHECK(hk.find("Disable Emulation Speed Limit") == std::string::npos);   // hold-only in Dolphin: not bound
        CHECK(hubui::ini_get(hk, "Hotkeys", "Device") == "DInput/0/Keyboard Mouse");
        std::string mine = hubemu::dolphin_hotkeys_ini("[Hotkeys]\nDevice = XInput/0/Gamepad\nStop = Escape\nIncrease Emulation Speed = F5\n");
        CHECK(hubui::ini_get(mine, "Hotkeys", "Stop") == "Escape" && hubui::ini_get(mine, "Hotkeys", "Device") == "XInput/0/Gamepad");   // pad Device: bare names are pad controls, kept
        CHECK(hubui::ini_get(hubemu::dolphin_hotkeys_ini("[Hotkeys]\nGeneral/Toggle Pause = F10\n[Other]\nX = Y\n"), "Other", "X") == "Y");   // other sections untouched
        CHECK(hubui::ini_get(hubemu::dolphin_hotkeys_ini("[Hotkeys]\r\nGeneral/Toggle Pause = F10\r\n"), "Hotkeys", "General/Toggle Pause") == "@(Ctrl+Shift+F15)");   // the user's F10 goes, our chord is bound
        {   // only keyboard bindings go; pad-only bindings (the user's own pad hotkeys) stay, with any default Device
            const std::string in = "[Hotkeys]\nDevice = DInput/0/Keyboard Mouse\nGeneral/Stop = Escape\nSave State/Save State Slot 1 = `XInput/0/Gamepad:Back` & `XInput/0/Gamepad:Button A`\n"
                                   "Load State/Load State Slot 1 = `SDL/0/Pro Controller:Button S` | `DInput/0/Keyboard Mouse:F1`\nGeneral/Toggle Pause = @(Ctrl+P)\nGeneral/Screenshot = toggle(`DSUClient/1/X:Cross`)\n";
            const std::string o = hubemu::dolphin_hotkeys_ini(in);
            CHECK(hubui::ini_get(o, "Hotkeys", "General/Stop") == "");
            CHECK(hubui::ini_get(o, "Hotkeys", "Save State/Save State Slot 1") == "`XInput/0/Gamepad:Back` & `XInput/0/Gamepad:Button A` | @(Ctrl+F14+F15)");   // pad part kept, our chord added
            CHECK(hubemu::dolphin_hotkeys_ini(o) == o);   // idempotent with a user pad binding
            CHECK(hubui::ini_get(o, "Hotkeys", "Load State/Load State Slot 1") == "@(Shift+F14+F15)");   // mixed pad | keyboard: reads the keyboard -> dropped, our chord bound
            CHECK(hubui::ini_get(o, "Hotkeys", "General/Toggle Pause") == "@(Ctrl+Shift+F15)");
            CHECK(hubui::ini_get(o, "Hotkeys", "General/Screenshot") == "toggle(`DSUClient/1/X:Cross`)");
            const std::string pad_dev = hubemu::dolphin_hotkeys_ini("[Hotkeys]\nDevice = XInput/0/Gamepad\nGeneral/Stop = Back & Start\n");
            CHECK(hubui::ini_get(pad_dev, "Hotkeys", "General/Stop") == "Back & Start");   // bare names on a pad Device are pad buttons: kept
        }
        {   // DSU entries follow the server's real port and replace an old RHSpeed entry
            CHECK(hubds::merge_entries("Other:1.2.3.4:5;RHSpeed:127.0.0.1:26761;", 26763) == "Other:1.2.3.4:5;RHSpeed:127.0.0.1:26763;");
            CHECK(hubds::merge_entries("Other:1.2.3.4:5", 26761) == "Other:1.2.3.4:5;RHSpeed:127.0.0.1:26761;");
            CHECK(hubds::kPort != 26760 && hubds::kPort + hubds::kPortTries - 1 < 26800);   // never the Wii U remote-play DSU port
        }
        CHECK(hubui::ini_get(mine, "Hotkeys", "Emulation Speed/Increase Emulation Speed") == "`DSUClient/0/RHSpeed:Options` | @(Ctrl+Shift+F13)");
        CHECK(hubemu::dolphin_hotkeys_ini(mine) == mine);   // idempotent
        CHECK(hubui::ini_get(mine, "Hotkeys", "General/Toggle Pause") == "@(Ctrl+Shift+F15)" && hubui::ini_get(mine, "Hotkeys", "Save State/Save State Slot 1") == "@(Ctrl+F14+F15)" && hubui::ini_get(mine, "Hotkeys", "Load State/Load State Slot 1") == "@(Shift+F14+F15)");
        CHECK(hubui::ini_get(hubemu::dolphin_ini_ports("", hubemu::DolphinPads()), "Interface", "LanguageCode") == "en");   // UI language pinned every launch
    }
    {   /* PCSX2: fast boot on by default, off for real startup */
        std::string pi = hub::realboot::pcsx2_fast_boot("", true);
        CHECK(hubui::ini_get(pi, "EmuCore", "EnableFastBoot") == "true");
        CHECK(hubui::ini_get(hub::realboot::pcsx2_fast_boot(pi, false), "EmuCore", "EnableFastBoot") == "false");
    }
    fs::path od = dir / "olddata";
    write_text(od / "dolphin-user" / "StateSaves" / "a.sav", "s");
    write_text(od / "saves" / "gc" / "g" / "battery" / "GCI" / "x.gci", "card");
    write_text(dir / "oldexe" / "dolphin" / "Dolphin.exe", "x");
    write_text(dir / "oldexe" / "dolphin" / "portable.txt", "");
    hubemu::dolphin_migrate_old(od.u8string(), (dir / "oldexe").u8string() + std::string(1, plat::kSep), dd.u8string());
    CHECK(fs::exists(dd / "User" / "StateSaves" / "a.sav") && fs::exists(od / "dolphin-user.migrated") && !fs::exists(od / "dolphin-user"));
    CHECK(fs::exists(od / "saves" / "gc" / "g" / "battery" / "GCI" / "x.gci") && !fs::exists(dir / "oldexe" / "dolphin"));
}

static int test_download(const std::string& root) {
    int bad = 0;
    for (auto k : {hubemu::Kind::Azahar, hubemu::Kind::Cemu}) {
        std::string err;
        int last_phase = -1;
        bool ok = hubemu::install_blocking(k, root, &err, [&](int phase, uint64_t got, uint64_t total) {
            if (phase != last_phase) { std::printf("  %s: phase %d (%llu / %llu bytes)\n", hubemu::name(k), phase, (unsigned long long)got, (unsigned long long)total); last_phase = phase; }
        });
        hubemu::Install in;
        in.dir = hubemu::managed_dir(k, root);
        in.exe = in.dir + (k == hubemu::Kind::Azahar ? "\\azahar.exe" : "\\Cemu.exe");
        std::printf("%s install: %s%s%s\n  exe: %s\n", hubemu::name(k), ok ? "ok" : "FAILED ", ok ? "" : err.c_str(), "", in.exe.c_str());
        if (!ok || in.exe.empty() || !fs::exists(fs::path(in.exe))) { ++bad; continue; }
        if (k == hubemu::Kind::Azahar) hubemu::prepare_azahar(in.dir); else hubemu::prepare_cemu_managed(in.dir);
        std::printf("  sha256(retrohub-install.txt): %s", read_text(fs::path(in.dir) / "retrohub-install.txt").c_str());
        std::printf("  exe size: %llu bytes\n", (unsigned long long)fs::file_size(fs::path(in.exe)));
    }
    std::string again;
    CHECK(hubemu::install_blocking(hubemu::Kind::Cemu, root, &again, nullptr));   // second run: already installed, instant
    return bad;
}

/* ---- controller profiles: the default profiles must generate exactly what the old hardcoded tables did ---- */
namespace legacy {
static const char* kAzPad[][2] = {
    {"button_a", "engine:sdl,api:controller,button:1,maptype:all,port:0"},
    {"button_b", "engine:sdl,api:controller,button:0,maptype:all,port:0"},
    {"button_x", "engine:sdl,api:controller,button:3,maptype:all,port:0"},
    {"button_y", "engine:sdl,api:controller,button:2,maptype:all,port:0"},
    {"button_up", "engine:sdl,api:controller,button:11,maptype:all,port:0"},
    {"button_down", "engine:sdl,api:controller,button:12,maptype:all,port:0"},
    {"button_left", "engine:sdl,api:controller,button:13,maptype:all,port:0"},
    {"button_right", "engine:sdl,api:controller,button:14,maptype:all,port:0"},
    {"button_l", "engine:sdl,api:controller,button:9,maptype:all,port:0"},
    {"button_r", "engine:sdl,api:controller,button:10,maptype:all,port:0"},
    {"button_start", "engine:sdl,api:controller,button:6,maptype:all,port:0"},
    {"button_select", "engine:sdl,api:controller,button:4,maptype:all,port:0"},
    {"button_zl", "engine:sdl,api:controller,axis:4,direction:+,threshold:0.5,maptype:all,port:0"},
    {"button_zr", "engine:sdl,api:controller,axis:5,direction:+,threshold:0.5,maptype:all,port:0"},
    {"circle_pad", "engine:sdl,api:controller,axis_x:0,axis_y:1,deadzone:0.15,maptype:all,port:0"},
    {"c_stick", "engine:sdl,api:controller,axis_x:2,axis_y:3,deadzone:0.15,maptype:all,port:0"},
};
static std::string azahar(const std::string& in) {
    std::string t = in;
    auto set = [&](const char* sec, const std::string& key, const std::string& val) {
        t = hubui::ini_set(t, sec, key + "\\default", "false");
        t = hubui::ini_set(t, sec, key, val);
    };
    set("UI", "confirmClose", "false");
    set("UI", "firstStart", "false");
    set("UI", "enable_discord_presence", "false");
    set("Miscellaneous", "check_for_update_on_start", "false");
    for (auto& kv : kAzPad) set("Controls", kv[0], std::string("\"") + kv[1] + "\"");
    return t;
}
static std::string cemu() {
    static const int m[][2] = {
        {1, 13}, {2, 12}, {3, 15}, {4, 14}, {5, 8}, {6, 9}, {7, 42}, {8, 43}, {9, 4}, {10, 5}, {11, 0}, {12, 1}, {13, 2}, {14, 3},
        {15, 6}, {16, 7}, {17, 39}, {18, 45}, {19, 44}, {20, 38}, {21, 41}, {22, 47}, {23, 46}, {24, 40},
    };
    std::string x = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<emulated_controller>\n\t<type>Wii U GamePad</type>\n"
                    "\t<controller>\n\t\t<api>XInput</api>\n\t\t<uuid>0</uuid>\n\t\t<display_name>Controller 1</display_name>\n"
                    "\t\t<rumble>0</rumble>\n"
                    "\t\t<axis>\n\t\t\t<deadzone>0.25</deadzone>\n\t\t\t<range>1</range>\n\t\t</axis>\n"
                    "\t\t<rotation>\n\t\t\t<deadzone>0.25</deadzone>\n\t\t\t<range>1</range>\n\t\t</rotation>\n"
                    "\t\t<trigger>\n\t\t\t<deadzone>0.25</deadzone>\n\t\t\t<range>1</range>\n\t\t</trigger>\n"
                    "\t\t<mappings>\n";
    for (auto& e : m)
        x += "\t\t\t<entry>\n\t\t\t\t<mapping>" + std::to_string(e[0]) + "</mapping>\n\t\t\t\t<button>" + std::to_string(e[1]) +
             "</button>\n\t\t\t</entry>\n";
    x += "\t\t</mappings>\n\t</controller>\n</emulated_controller>\n";
    return x;
}
static std::string dolphin_pad(const std::string& in) {
    std::string t = in;
    const std::string kb = "DInput/0/Keyboard Mouse";
    struct M { const char* key; const char* xi; const char* key_kb; };
    static const M map[] = {
        {"Buttons/A", "`Button A`", "X"},        {"Buttons/B", "`Button X`", "Z"},      {"Buttons/X", "`Button B`", "C"},
        {"Buttons/Y", "`Button Y`", "S"},        {"Buttons/Z", "`Shoulder R`", "D"},    {"Buttons/Start", "Start", "RETURN"},
        {"Main Stick/Up", "`Left Y+`", "UP"},    {"Main Stick/Down", "`Left Y-`", "DOWN"},
        {"Main Stick/Left", "`Left X-`", "LEFT"}, {"Main Stick/Right", "`Left X+`", "RIGHT"},
        {"C-Stick/Up", "`Right Y+`", "I"},       {"C-Stick/Down", "`Right Y-`", "K"},
        {"C-Stick/Left", "`Right X-`", "J"},     {"C-Stick/Right", "`Right X+`", "L"},
        {"Triggers/L", "`Trigger L`", "Q"},      {"Triggers/R", "`Trigger R`", "W"},
        {"Triggers/L-Analog", "`Trigger L`", ""}, {"Triggers/R-Analog", "`Trigger R`", ""},
        {"D-Pad/Up", "`Pad N`", "T"},            {"D-Pad/Down", "`Pad S`", "G"},
        {"D-Pad/Left", "`Pad W`", "F"},          {"D-Pad/Right", "`Pad E`", "H"},
    };
    for (int i = 0; i < 4; ++i) {
        std::string sec = "GCPad" + std::to_string(i + 1);
        t = hubui::ini_set(t, sec, "Device", "XInput/" + std::to_string(i) + "/Gamepad");
        for (const auto& m : map) {
            std::string v = m.xi;
            if (i == 0 && m.key_kb[0]) v += " | `" + kb + ":" + m.key_kb + "`";
            t = hubui::ini_set(t, sec, m.key, v);
        }
        t = hubui::ini_set(t, sec, "Rumble/Motor", "`Motor L`|`Motor R`");
    }
    return t;
}
}  // namespace legacy

static void test_controls_emulators(const fs::path& dir) {
    hubemu::DolphinPads none;
    const char* sample = "[Renderer]\nresolution_factor = 2\n[Controls]\nbutton_a = \"x\"\n";
    CHECK(hubemu::azahar_config_patch("") == legacy::azahar(""));
    CHECK(hubemu::azahar_config_patch(sample) == legacy::azahar(sample));
    CHECK(hubemu::cemu_gamepad_profile_xml() == legacy::cemu());
    CHECK(hubemu::dolphin_pad_ini("", none) == legacy::dolphin_pad(""));
    CHECK(hubemu::dolphin_pad_ini("[GCPad1]\nButtons/A = q\n", none) == legacy::dolphin_pad("[GCPad1]\nButtons/A = q\n"));

    /* a changed profile changes the output; the marker logic rewrites only then */
    hubctl::Store st;
    CHECK(hubctl::set_mapping(st, "gc", "", "a", "b"));
    CHECK(hubctl::set_mapping(st, "wiiu", "", "zl", "leftshoulder"));
    CHECK(hubctl::set_mapping(st, "3ds", "", "a", "lefttrigger@8000"));
    CHECK(hubctl::set_analog(st, "3ds", "", "circle_pad", 0.3, 1.0));
    hubctl::Profile gc = hubctl::resolve(st, "gc"), wu = hubctl::resolve(st, "wiiu"), ds = hubctl::resolve(st, "3ds");
    CHECK(hubemu::dolphin_pad_ini("", none, gc).find("Buttons/A = `Button B` | `DInput/0/Keyboard Mouse:X`") != std::string::npos);
    CHECK(hubemu::cemu_gamepad_profile_xml(wu).find("<mapping>7</mapping>\n\t\t\t\t<button>8</button>") != std::string::npos);
    std::string az = hubemu::azahar_config_patch("", ds);
    CHECK(az.find("button_a = \"engine:sdl,api:controller,axis:4,direction:+,threshold:0.244141") != std::string::npos);
    CHECK(az.find("deadzone:0.3,") != std::string::npos);

    fs::path d = dir / "regen";
    fs::path azd = d / "az", ced = d / "ce", dod = d / "dol";
    hubemu::prepare_azahar(azd.u8string(), hubctl::default_profile("3ds"));
    write_text(azd / "user" / "config" / "qt-config.ini", "[Controls]\nbutton_a = \"user-choice\"\n");
    hubemu::prepare_azahar(azd.u8string(), hubctl::default_profile("3ds"));   // same profile: user edit stays
    CHECK(read_text(azd / "user" / "config" / "qt-config.ini").find("user-choice") != std::string::npos);
    hubemu::prepare_azahar(azd.u8string(), ds);                               // profile changed: regenerated
    CHECK(read_text(azd / "user" / "config" / "qt-config.ini").find("user-choice") == std::string::npos);
    write_text(azd / "user" / "config" / "qt-config.ini", "[Controls]\nbutton_a = \"user-choice\"\n");
    hubemu::prepare_azahar(azd.u8string(), ds);                               // same changed profile again: stays
    CHECK(read_text(azd / "user" / "config" / "qt-config.ini").find("user-choice") != std::string::npos);
    /* an install from an older RetroHub (marker without a hash) counts as the default profile */
    write_text(azd / "user" / "config" / "retrohub-pad.txt", "old marker\n");
    hubemu::prepare_azahar(azd.u8string(), hubctl::default_profile("3ds"));
    CHECK(read_text(azd / "user" / "config" / "qt-config.ini").find("user-choice") != std::string::npos);

    hubemu::prepare_cemu_managed(ced.u8string(), hubctl::default_profile("wiiu"));
    CHECK(read_text(ced / "portable" / "controllerProfiles" / "controller0.xml") == legacy::cemu());
    write_text(ced / "portable" / "controllerProfiles" / "controller0.xml", "user xml");
    hubemu::prepare_cemu_managed(ced.u8string(), hubctl::default_profile("wiiu"));
    CHECK(read_text(ced / "portable" / "controllerProfiles" / "controller0.xml") == "user xml");
    hubemu::prepare_cemu_managed(ced.u8string(), wu);
    CHECK(read_text(ced / "portable" / "controllerProfiles" / "controller0.xml") == hubemu::cemu_gamepad_profile_xml(wu));

    hubemu::prepare_dolphin(dod.u8string(), none, hubctl::default_profile("gc"));
    CHECK(read_text(dod / "User" / "Config" / "GCPadNew.ini") == legacy::dolphin_pad(""));
    write_text(dod / "User" / "Config" / "GCPadNew.ini", "[GCPad1]\nButtons/A = custom\n");
    hubemu::prepare_dolphin(dod.u8string(), none, hubctl::default_profile("gc"));
    CHECK(read_text(dod / "User" / "Config" / "GCPadNew.ini").find("custom") != std::string::npos);
    hubemu::prepare_dolphin(dod.u8string(), none, gc);
    CHECK(read_text(dod / "User" / "Config" / "GCPadNew.ini").find("custom") == std::string::npos);
}

static void test_controls2_emulators(const fs::path& dir) {
    using hubemu::PadDesc;
    PadDesc xb{"Xbox Controller", "guidX", "guidX#1", true}, ds{"DualSense Wireless Controller", "guidD", "guidD#a", false},
            ds2{"DualSense Wireless Controller", "guidD", "guidD#b", false}, bd{"8BitDo Pro 2", "guidB", "guidB", false};
    hubemu::DolphinPads base;
    /* all XInput in order, or no pads: exactly the old output */
    CHECK(hubemu::dolphin_pads_with(base, {xb}, {xb}).dev[0].empty());
    CHECK(hubemu::dolphin_pad_ini("", hubemu::dolphin_pads_with(base, {xb}, {xb})) == hubemu::dolphin_pad_ini("", base));
    /* DualSense on port 1, Xbox on port 2, a second DualSense on port 3 */
    hubemu::DolphinPads mix = hubemu::dolphin_pads_with(base, {ds, xb, ds2}, {xb, ds, ds2});
    CHECK(mix.dev[0] == "SDL/0/DualSense Wireless Controller" && mix.dev[1] == "XInput/0/Gamepad" && mix.dev[2] == "SDL/1/DualSense Wireless Controller");
    std::string pi = hubemu::dolphin_pad_ini("", mix);
    CHECK(pi.find("[GCPad1]\nDevice = SDL/0/DualSense Wireless Controller") != std::string::npos);
    CHECK(pi.find("Buttons/A = `Button S` | `DInput/0/Keyboard Mouse:X`") != std::string::npos);
    CHECK(pi.find("Buttons/B = `Button W`") != std::string::npos);   // GC B = SDL x = west
    CHECK(pi.find("Main Stick/Up = `Left Y-` | `DInput/0/Keyboard Mouse:UP`") != std::string::npos);
    CHECK(pi.find("Device = XInput/0/Gamepad") != std::string::npos);
    CHECK(hubemu::dolphin_ini_ports("", mix).find("SIDevice2 = 6") != std::string::npos);   // SDL pad on port 3 counts as present
    hubemu::DolphinPads bdp = hubemu::dolphin_pads_with(base, {bd}, {bd});
    CHECK(hubemu::dolphin_pad_ini("", bdp).find("Device = SDL/0/8BitDo Pro 2") != std::string::npos);

    /* keyboard remap reaches GCPad1 only */
    hubctl::Store st;
    CHECK(hubctl::set_key(st, "gc", "", "a", "space|n"));
    std::string kp = hubemu::dolphin_pad_ini("", base, hubctl::resolve(st, "gc"));
    CHECK(kp.find("Buttons/A = `Button A` | `DInput/0/Keyboard Mouse:SPACE` | `DInput/0/Keyboard Mouse:N`") != std::string::npos);
    CHECK(kp.find("[GCPad2]") != std::string::npos && kp.find("Keyboard Mouse:SPACE", kp.find("[GCPad2]")) == std::string::npos);
    CHECK(hubemu::dolphin_key_name("return") == "RETURN" && hubemu::dolphin_key_name("f5") == "F5" && hubemu::dolphin_key_name("kp3") == "NUMPAD3");

    /* Azahar follows the first pad of the port order */
    hubemu::AzPad az;
    CHECK(!hubemu::azahar_pad_select({}, {xb}, &az) && az.guid.empty());
    CHECK(hubemu::azahar_pad_select({ds2, ds}, {xb, ds, ds2}, &az) && az.guid == "guidD" && az.port == 1);
    hubctl::Profile p3 = hubctl::default_profile("3ds");
    std::string with = hubemu::azahar_config_patch("", p3, az);
    CHECK(with.find("button_a = \"engine:sdl,api:controller,button:1,guid:guidD,port:1\"") != std::string::npos);
    CHECK(with.find("maptype:all") == std::string::npos);
    CHECK(hubemu::azahar_config_patch("", p3, hubemu::AzPad()) == hubemu::azahar_config_patch("", p3));
    /* choosing another pad regenerates; the same choice keeps user edits */
    fs::path azd = dir / "pad_az";
    fs::path ini = azd / "user" / "config" / "qt-config.ini";
    hubemu::prepare_azahar(azd.u8string(), p3, hubemu::AzPad());
    write_text(ini, "[Controls]\nbutton_a = \"user-choice\"\n");
    hubemu::prepare_azahar(azd.u8string(), p3, hubemu::AzPad());
    CHECK(read_text(ini).find("user-choice") != std::string::npos);
    hubemu::prepare_azahar(azd.u8string(), p3, az);
    CHECK(read_text(ini).find("user-choice") == std::string::npos && read_text(ini).find("guid:guidD,port:1") != std::string::npos);

    if (const char* dump = std::getenv("RETROHUB_DUMP_DIR")) {   // QA aid: write the fake-pad configs (Xbox + DualSense + Xbox) for a readback launch
        hubemu::DolphinPads fk = hubemu::dolphin_pads_with(base, {xb, ds, bd}, {xb, ds, bd});
        hubemu::prepare_dolphin((fs::path(dump) / "dolphin").u8string(), fk, hubctl::default_profile("gc"));
        hubemu::prepare_cemu_managed((fs::path(dump) / "cemu").u8string(), hubctl::default_profile("wiiu"), hubemu::cemu_pads_with({xb, xb, xb}));
        hubemu::prepare_cemu_managed((fs::path(dump) / "cemu_dsu").u8string(), hubctl::default_profile("wiiu"), hubemu::cemu_pads_with_dsu(hubemu::CemuPads(), 3));   // remote play: P1 local, P2-4 DSU
        hubemu::prepare_azahar((fs::path(dump) / "azahar").u8string(), hubctl::default_profile("3ds"), az);
    }
    /* Cemu: players follow the port order's XInput pads; GamePad for player 1, Pro Controllers after */
    hubemu::CemuPads cp = hubemu::cemu_pads_with({ds, xb, bd});   // non-XInput skipped
    CHECK(cp.xinput.size() == 1 && cp.xinput[0] == 0);
    PadDesc xb2{"Xbox Controller", "guidX", "guidX#2", true};
    cp = hubemu::cemu_pads_with({xb, bd, xb2});
    CHECK(cp.xinput.size() == 2 && cp.xinput[1] == 1);
    hubctl::Profile wup = hubctl::default_profile("wiiu");
    CHECK(hubemu::cemu_gamepad_profile_xml(wup, 0) == hubemu::cemu_gamepad_profile_xml(wup));
    std::string pro = hubemu::cemu_pro_profile_xml(wup, 1, 1);
    {   // Pro Controller ids: d-pad up is 12 (Home is 11), right stick right is 25; the GamePad keeps 11 and 24
        std::string pc = hubemu::cemu_pro_profile_xml(hubctl::default_profile("wiiu"), 1, 1), gp = hubemu::cemu_gamepad_profile_xml();
        CHECK(pc.find("<mapping>12</mapping>\n\t\t\t\t<button>0</button>") != std::string::npos);   // Pro d-pad up = XInput dpad up (0)
        CHECK(pc.find("<mapping>25</mapping>") != std::string::npos && pc.find("<mapping>11</mapping>") == std::string::npos);
        CHECK(gp.find("<mapping>11</mapping>\n\t\t\t\t<button>0</button>") != std::string::npos && gp.find("<mapping>25</mapping>") == std::string::npos);
    }
    CHECK(pro.find("<type>Wii U Pro Controller</type>") != std::string::npos && pro.find("<uuid>1</uuid>") != std::string::npos &&
          pro.find("<display_name>Controller 2</display_name>") != std::string::npos);
    fs::path ced = dir / "pad_cemu";
    fs::path cdir = ced / "portable" / "controllerProfiles";
    hubemu::prepare_cemu_managed(ced.u8string(), wup, hubemu::CemuPads());
    CHECK(!fs::exists(cdir / "controller1.xml"));
    hubemu::prepare_cemu_managed(ced.u8string(), wup, cp);
    CHECK(read_text(cdir / "controller1.xml") == hubemu::cemu_pro_profile_xml(wup, 1, 1));
    CHECK(read_text(cdir / "controller0.xml") == hubemu::cemu_gamepad_profile_xml(wup, 0));
    hubemu::prepare_cemu_managed(ced.u8string(), wup, hubemu::CemuPads());   // fewer pads: stale Pro file goes
    CHECK(!fs::exists(cdir / "controller1.xml"));
    /* Remote play: player 1 local pad, players 2-4 = DSU slots 0-2 */
    {
        hubemu::CemuPads dp = hubemu::cemu_pads_with_dsu(hubemu::CemuPads(), 3);
        hubemu::prepare_cemu_managed(ced.u8string(), wup, dp);
        std::string c0 = read_text(cdir / "controller0.xml"), c1 = read_text(cdir / "controller1.xml"), c3 = read_text(cdir / "controller3.xml");
        CHECK(c0.find("<api>XInput</api>") != std::string::npos && c0.find("Wii U GamePad") != std::string::npos);
        CHECK(c1.find("<api>DSUController</api>") != std::string::npos && c1.find("<uuid>0</uuid>") != std::string::npos && c1.find("Wii U Pro Controller") != std::string::npos);
        CHECK(c3.find("<uuid>2</uuid>") != std::string::npos);
        CHECK(c1 == hubemu::cemu_pro_profile_xml_dsu(wup, 0, 1));
        CHECK(c1.find("<button>13</button>") != std::string::npos);   // Wii U A/B land on DSU face bits
        hubemu::prepare_cemu_managed(ced.u8string(), wup, hubemu::cemu_pads_with_dsu(hubemu::CemuPads(), 1));
        CHECK(fs::exists(cdir / "controller1.xml") && !fs::exists(cdir / "controller2.xml"));
        hubemu::prepare_cemu_managed(ced.u8string(), wup, hubemu::CemuPads());
        CHECK(!fs::exists(cdir / "controller1.xml"));
    }
    /* A user's own Cemu: backup once, write only when managing, restore, SDL pads */
    {
        fs::path ud = dir / "own_cemu_data";
        fs::create_directories(ud / "controllerProfiles");
        write_text(ud / "controllerProfiles" / "controller0.xml", "users own");
        write_text(ud / "controllerProfiles" / "mine.xml", "keep");
        hubemu::prepare_cemu_own(ud.u8string(), wup, hubemu::CemuPads(), false);   // setting OFF: nothing touched, no backup
        CHECK(read_text(ud / "controllerProfiles" / "controller0.xml") == "users own" && !fs::exists(ud / "controllerProfiles.retrohub-backup"));
        hubemu::prepare_cemu_own(ud.u8string(), wup, hubemu::CemuPads(), true);
        CHECK(read_text(ud / "controllerProfiles.retrohub-backup" / "controller0.xml") == "users own");
        CHECK(read_text(ud / "controllerProfiles.retrohub-backup" / "mine.xml") == "keep");
        CHECK(read_text(ud / "controllerProfiles" / "controller0.xml") == hubemu::cemu_gamepad_profile_xml(wup, 0));
        write_text(ud / "controllerProfiles" / "controller0.xml", "edited later");   // backup is once only; our marker keeps edits
        hubemu::prepare_cemu_own(ud.u8string(), wup, hubemu::CemuPads(), true);
        CHECK(read_text(ud / "controllerProfiles.retrohub-backup" / "controller0.xml") == "users own");
        CHECK(hubemu::cemu_restore_controls(ud.u8string()));
        CHECK(read_text(ud / "controllerProfiles" / "controller0.xml") == "users own" && read_text(ud / "controllerProfiles" / "mine.xml") == "keep" &&
              !fs::exists(ud / "controllerProfiles" / "retrohub-pad.txt"));
        CHECK(!hubemu::cemu_restore_controls((dir / "no_such_cemu").u8string()));
        /* no profiles at all: an empty backup restores to none */
        fs::path ud2 = dir / "own_cemu_data2";
        hubemu::prepare_cemu_own(ud2.u8string(), wup, hubemu::CemuPads(), true);
        CHECK(fs::is_directory(ud2 / "controllerProfiles.retrohub-backup") && fs::exists(ud2 / "controllerProfiles" / "controller0.xml"));
        hubemu::cemu_restore_controls(ud2.u8string());
        CHECK(!fs::exists(ud2 / "controllerProfiles" / "controller0.xml"));
        /* data dir: portable\ folder, else settings.xml beside the exe, else %APPDATA%\Cemu */
        fs::path ex = dir / "own_cemu_exe";
        fs::create_directories(ex);
#if RH_WIN
        CHECK(hubemu::cemu_user_data_dir(ex.u8string(), "C:\\AD") == "C:\\AD\\Cemu");
#else
        CHECK(hubemu::cemu_user_data_dir(ex.u8string(), "/AD") == "/AD/Cemu");
#endif
        write_text(ex / "settings.xml", "<content/>");
        CHECK(fs::u8path(hubemu::cemu_user_data_dir(ex.u8string(), "C:\\AD")) == ex);
        fs::create_directories(ex / "portable");
        CHECK(fs::u8path(hubemu::cemu_user_data_dir(ex.u8string(), "C:\\AD")) == ex / "portable");
        /* SDL: Cemu uuid = "<index>_<guid>", index among same-GUID pads */
        PadDesc s1{"DualSense", "guidDS", "guidDS", false}, s2{"DualSense", "guidDS", "guidDS#2", false};
        hubemu::CemuPads sp = hubemu::cemu_pads_with_sdl({xb, s2, s1}, {s1, s2, xb});
        CHECK(sp.xinput.size() == 3 && sp.xinput[0] == 0 && sp.xinput[1] == -1 && sp.sdl[1] == "1_guidDS" && sp.sdl[2] == "0_guidDS" && sp.sdl[0].empty());
        std::string sx = hubemu::cemu_pro_profile_xml_sdl(wup, "0_guidDS", 1);
        CHECK(sx.find("<api>SDLController</api>") != std::string::npos && sx.find("<uuid>0_guidDS</uuid>") != std::string::npos &&
              (hubemu::cemu_pro_profile_xml(wup, 1, 1).find("<mapping>1</mapping>\n\t\t\t\t<button>12</button>") != std::string::npos
                   ? sx.find("<mapping>1</mapping>\n\t\t\t\t<button>0</button>") : sx.find("<mapping>1</mapping>\n\t\t\t\t<button>1</button>")) != std::string::npos);
        fs::path ud3 = dir / "own_cemu_data3";
        hubemu::prepare_cemu_own(ud3.u8string(), wup, sp, true);
        CHECK(read_text(ud3 / "controllerProfiles" / "controller1.xml") == hubemu::cemu_pro_profile_xml_sdl(wup, "1_guidDS", 1));
        CHECK(read_text(ud3 / "controllerProfiles" / "controller0.xml").find("<api>XInput</api>") != std::string::npos);
    }
    /* Xbox pad is the default for every console: GC/3DS/Wii U default profiles all bind the XInput names */
    CHECK(hubemu::dolphin_pad_ini("", base).find("Device = XInput/0/Gamepad") != std::string::npos);

    /* Dolphin: the pad file is rewritten when the device assignment changes, kept otherwise */
    fs::path dod = dir / "pad_dol";
    fs::path gcp = dod / "User" / "Config" / "GCPadNew.ini";
    hubctl::Profile gcd = hubctl::default_profile("gc");
    hubemu::prepare_dolphin(dod.u8string(), base, gcd);
    write_text(gcp, "[GCPad1]\nButtons/A = user\n");
    hubemu::prepare_dolphin(dod.u8string(), base, gcd);
    CHECK(read_text(gcp).find("Buttons/A = user") != std::string::npos);
    hubemu::prepare_dolphin(dod.u8string(), bdp, gcd);
    CHECK(read_text(gcp).find("Device = SDL/0/8BitDo Pro 2") != std::string::npos);
    write_text(gcp, "[GCPad1]\nButtons/A = user\n");
    hubemu::prepare_dolphin(dod.u8string(), bdp, gcd);
    CHECK(read_text(gcp).find("Buttons/A = user") != std::string::npos);
}

/* PPSSPP (PSP): the pinned release, the portable layout and the config writer (details: test_psp.cpp). */
static void test_ppsspp_pin_and_config(const fs::path& d) {
    using namespace hubemu;
    const Release& r = release(Kind::Ppsspp);
#if RH_WIN
    CHECK(std::string(r.version) == "1.20.4" && r.size == 27658759ull && std::string(r.sha256).size() == 64);
    CHECK(std::string(r.sha256) == "a60f04ebdb0b5f1655422bd7f88349a46999b17ad5115d6ddb290c3934bd5163");
    CHECK(std::wstring(r.host) == L"www.ppsspp.org" && std::wstring(r.exe) == L"PPSSPPWindows64.exe");
#else   // macOS: the official PPSSPP 1.20.4 dmg (details: test_mac_pins_and_archives)
    CHECK(!release_is_placeholder(Kind::Ppsspp) && std::wstring(r.exe) == L"PPSSPPSDL.app/Contents/MacOS/PPSSPPSDL" && std::wstring(r.host) == L"www.ppsspp.org" && std::string(r.version) == "1.20.4");
#endif
    CHECK(kind_for(hub::System::PSP) == Kind::Ppsspp && std::string(name(Kind::Ppsspp)) == "PPSSPP");
    CHECK(fs::path(managed_dir(Kind::Ppsspp, (d / "root").u8string())).filename() == "ppsspp");
    hub::gs::Values v = hub::gs::defaults_for(hub::System::PSP);
    std::string ini = ppsspp_ini_launch(ppsspp_ini_defaults(""), v);
    CHECK(ini.find("FullScreen = True") != std::string::npos && ini.find("CheckForNewVersion = False") != std::string::npos);
    std::string ctl = ppsspp_controls_ini(hubctl::default_profile("psp"), 0);
    CHECK(ctl.find("Cross = 20-96") != std::string::npos && ctl.find("Save State") == std::string::npos);
}

/* ---- Lichii: in-place upgrade of an outdated managed install (install_core). Temp dirs only; the download is a local zip through the test hooks (no network, no process). ---- */
namespace upg {
struct Rel {
    std::string version, sha;
    fs::path zip;
    uint64_t size = 0;
    hubemu::Release r{};
};
using Files = std::map<std::string, std::string>;

static std::shared_ptr<Rel> make_rel(const fs::path& zip, const std::string& version, const Files& files) {
    auto rel = std::make_shared<Rel>();
    rel->version = version;
    rel->zip = zip;
    std::error_code ec;
    fs::create_directories(zip.parent_path(), ec);
    fs::remove(zip, ec);
    mz_zip_archive z;
    std::memset(&z, 0, sizeof z);
    bool ok = mz_zip_writer_init_file(&z, zip.u8string().c_str(), 0) != 0;
    for (const auto& f : files) ok = mz_zip_writer_add_mem(&z, f.first.c_str(), f.second.data(), f.second.size(), MZ_DEFAULT_COMPRESSION) && ok;
    ok = mz_zip_writer_finalize_archive(&z) && ok;
    mz_zip_writer_end(&z);
    CHECK(ok);
    rel->size = fs::file_size(zip, ec);
    rel->sha = hubemu::sha256_file(zip.u8string());
    rel->r = {rel->version.c_str(), L"example.invalid", L"/test/lichii-windows-x86_64.zip", rel->size, rel->sha.c_str(), L"lichii.exe", "GPL-3.0"};
    return rel;
}

/* every file under `d` -> its bytes (relative paths, forward slashes) */
static Files snapshot(const fs::path& d) {
    Files m;
    std::error_code ec;
    if (!fs::exists(d, ec)) return m;
    for (fs::recursive_directory_iterator it(d, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file(ec)) m[fs::relative(it->path(), d, ec).generic_u8string()] = read_text(it->path());
    return m;
}
}   // namespace upg

static void test_nx_upgrade(hubemu::Kind kind, const fs::path& root) {
    using namespace upg;
    std::error_code ec;
    fs::remove_all(root, ec);
    const fs::path dir = fs::u8path(hubemu::managed_dir(kind, root.u8string()));
    const fs::path user = dir / "user";

    auto v1 = make_rel(root / "zips" / "v1.zip", "build-88", {{"lichii.exe", "EXE-1"}, {"Qt6Core.dll", "qt-1"}, {"old_only.dll", "gone-soon"},
                                                                {"lichii.pdb", "pdb"}, {"vc_redist.x64.exe", "vc"}, {"platforms/qwindows.dll", "plat-1"},
                                                                {"lichii-updater.exe", "UPD-1"}});   // an older build that ships the updater: it is never kept
    auto v2 = make_rel(root / "zips" / "v2.zip", "build-94", {{"lichii.exe", "EXE-2"}, {"Qt6Core.dll", "qt-2"}, {"new.dll", "fresh"},
                                                                {"lichii.pdb", "pdb2"}, {"eden-cli.pdb", "pdb3"}, {"platforms/qwindows.dll", "plat-2"},
                                                                {"user/keys/prod.keys", "EVIL-FROM-ARCHIVE"}, {"lichii-updater.exe", "UPD-2"}, {"qt.conf", "[Paths]\nPlugins=plugins\n"}});
    auto v3 = make_rel(root / "zips" / "v3.zip", "build-96", {{"lichii.exe", "EXE-3"}, {"Qt6Core.dll", "qt-3"}});
    const fs::path corrupt = root / "zips" / "v3-corrupt.zip";   // same size as v3, one byte different: the hash check must reject it
    {
        std::string b = read_text(v3->zip);
        b[b.size() / 2] ^= 0x55;
        CHECK(write_file(corrupt, Bytes(b.begin(), b.end())));
    }
    auto v4 = make_rel(root / "zips" / "v4.zip", "build-97", {{"lichii.exe", "EXE-4"}, {"fourth.dll", "4"}});

    const hubemu::Release* cur = &v1->r;
    int fetches = 0;
    bool offline = false, is_running = false;
    fs::path corrupt_for;   // when set, a fetch of the release with this zip delivers the corrupt copy
    std::map<std::string, fs::path> zips = {{v1->sha, v1->zip}, {v2->sha, v2->zip}, {v3->sha, v3->zip}, {v4->sha, v4->zip}};
    hubemu::InstallTestHooks hk;
    hk.kind = kind;
    hk.release = cur;
    hk.fetch = [&](const hubemu::Release& r, const std::string& out, std::string* err) {
        ++fetches;
        if (offline) { *err = "could not reach example.invalid"; return false; }
        fs::path src = zips[r.sha256];
        if (!corrupt_for.empty() && src == corrupt_for) src = corrupt;
        std::error_code e2;
        fs::copy_file(src, fs::u8path(out), fs::copy_options::overwrite_existing, e2);
        if (e2) { *err = "copy failed"; return false; }
        return true;
    };
    hk.running = [&](const std::string&) { return is_running; };
    auto use = [&](const std::shared_ptr<Rel>& r) { cur = &r->r; hk.release = cur; hubemu::set_install_test_hooks(&hk); };
    auto run = [&](std::string* err) { return hubemu::install_blocking(kind, root.u8string(), err, nullptr); };
    auto marker_has = [&](const std::shared_ptr<Rel>& r) { return read_text(dir / "retrohub-install.txt").find("sha256 " + r->sha) != std::string::npos; };
    auto scratch_gone = [&]() { return !fs::exists(dir / "_old") && !fs::exists(dir / "_extract") && !fs::exists(dir / "retrohub-upgrade.txt"); };
    auto playable = [&](const char* exe_text) {
        hubemu::Install in = hubemu::find(kind, "", "", root.u8string());
        return !in.exe.empty() && in.managed && read_text(fs::u8path(in.exe)) == exe_text;
    };

    // ---- first install (build-88), then the player's data
    use(v1);
    std::string err;
    CHECK(run(&err));
    CHECK(marker_has(v1) && read_text(dir / "lichii.exe") == "EXE-1" && !fs::exists(dir / "lichii.pdb") && !fs::exists(dir / "vc_redist.x64.exe"));
    CHECK(!fs::exists(dir / "lichii-updater.exe"));   // Lichii's own updater is never installed
    CHECK(fs::is_directory(user));
    write_text(user / "keys" / "prod.keys", "MY-KEYS");
    write_text(user / "config" / "qt-config.ini", "[UI]\nfirstStart=false\n");
    write_text(user / "config" / "retrohub-defaults.txt", "x");
    write_file(user / "nand" / "user" / "save" / "0400486024DEC000" / "slot0.bin", Bytes{0, 1, 2, 3, 0xFF, 0xFE, 0, 9});
    write_text(user / "shader" / "cache.bin", std::string(5000, 'S'));
    const Files data = snapshot(user);
    CHECK(data.size() == 5);

    // ---- 1. the marker matches the pin: nothing to do (no download, nothing touched)
    fetches = 0;
    CHECK(run(&err) && fetches == 0);
    CHECK(!hubemu::find(kind, "", "", root.u8string()).outdated);

    // ---- 2. a newer pin: the install is outdated but still playable, and the next run upgrades it
    use(v2);
    {
        hubemu::Install in = hubemu::find(kind, "", "", root.u8string());
        CHECK(!in.exe.empty() && in.outdated && in.how.find("update available") != std::string::npos);
    }
    fetches = 0;
    CHECK(run(&err) && fetches == 1);
    CHECK(snapshot(user) == data);   // user\ byte-identical (the archive's own user/keys/prod.keys was ignored)
    CHECK(read_text(dir / "lichii.exe") == "EXE-2" && read_text(dir / "Qt6Core.dll") == "qt-2" && read_text(dir / "new.dll") == "fresh");
    CHECK(read_text(dir / "platforms" / "qwindows.dll") == "plat-2");
    CHECK(!fs::exists(dir / "old_only.dll"));   // stale file of the old build removed
    CHECK(!fs::exists(dir / "lichii.pdb") && !fs::exists(dir / "eden-cli.pdb") && !fs::exists(dir / "vc_redist.x64.exe"));
    CHECK(!fs::exists(dir / "lichii-updater.exe") && read_text(dir / "qt.conf") == "[Paths]\nPlugins=plugins\n");   // the updater is gone after the upgrade too; qt.conf installs like any other file
    CHECK(marker_has(v2) && !marker_has(v1) && scratch_gone());
    CHECK(!hubemu::find(kind, "", "", root.u8string()).outdated && playable("EXE-2"));
    fetches = 0;
    CHECK(run(&err) && fetches == 0);   // and now it is current

    // ---- 3. failures leave the old build installed, playable and its data untouched
    use(v3);
    offline = true;
    err.clear();
    CHECK(!run(&err) && !err.empty());   // download fails
    CHECK(playable("EXE-2") && marker_has(v2) && snapshot(user) == data && scratch_gone());
    CHECK(hubemu::find(kind, "", "", root.u8string()).outdated);   // and it will be offered again
    offline = false;
    corrupt_for = v3->zip;
    err.clear();
    CHECK(!run(&err) && err.find("checksum") != std::string::npos);   // bad hash
    CHECK(playable("EXE-2") && marker_has(v2) && snapshot(user) == data && scratch_gone());
    CHECK(!fs::exists(root / "_downloads" / "lichii-windows-x86_64.zip") && !fs::exists(root / "_downloads" / "lichii-windows-x86_64.zip.part"));
    corrupt_for.clear();
    {   // wrong size
        auto short_rel = std::make_shared<Rel>(*v3);
        short_rel->size += 1;
        short_rel->r.size = short_rel->size;
        short_rel->r.version = short_rel->version.c_str();
        short_rel->r.sha256 = short_rel->sha.c_str();
        use(short_rel);
        err.clear();
        CHECK(!run(&err) && err.find("wrong size") != std::string::npos);
        CHECK(playable("EXE-2") && marker_has(v2) && snapshot(user) == data && scratch_gone());
        use(v3);
    }
    {   // Lichii running from that folder: never replaced
        is_running = true;
        err.clear();
        CHECK(!run(&err) && err.find("running") != std::string::npos);
        CHECK(playable("EXE-2") && marker_has(v2) && snapshot(user) == data && scratch_gone());
        is_running = false;
    }
#if RH_WIN   // (file locks that block a rename are a Windows behaviour; a macOS file can always be renamed)
    {   // a swap that fails half way (a file in use): the old build is put back
        const fs::path locked = dir / "Qt6Core.dll";
        HANDLE h = CreateFileW(locked.wstring().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);   // no FILE_SHARE_DELETE: a rename fails
        CHECK(h != INVALID_HANDLE_VALUE);
        err.clear();
        const bool r = run(&err);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        CHECK(!r && !err.empty());
        CHECK(playable("EXE-2") && marker_has(v2) && read_text(dir / "Qt6Core.dll") == "qt-2" && read_text(dir / "new.dll") == "fresh" && read_text(dir / "platforms" / "qwindows.dll") == "plat-2");
        CHECK(snapshot(user) == data && scratch_gone());
    }
#endif
    CHECK(run(&err) && playable("EXE-3") && marker_has(v3) && snapshot(user) == data && scratch_gone());   // and with everything fine again it upgrades (build-96)
    CHECK(!fs::exists(dir / "new.dll") && !fs::exists(dir / "platforms"));

    // ---- 4. a crash in the middle of an upgrade (v3 -> v4): old files parked in _old, journal written, marker gone, new files half in
    {
        const Files before = snapshot(dir);
        fs::create_directories(dir / "_old", ec);
        for (auto& c : fs::directory_iterator(dir, ec)) {
            const std::string n = c.path().filename().u8string();
            if (n == "user" || n == "_old") continue;
            fs::rename(c.path(), dir / "_old" / n, ec);
        }
        write_text(dir / "retrohub-upgrade.txt", "to build-97\nsha256 " + v4->sha + "\nphase 2\n");   // every old file parked, the new ones coming in
        write_text(dir / "fourth.dll", "half-written");
        write_text(dir / "_extract" / "junk.bin", "junk");
        CHECK(hubemu::find(kind, "", "", root.u8string()).exe.empty());   // right now it does not look installed
        hubemu::recover_interrupted(kind, root.u8string());   // what the next start does
        CHECK(snapshot(dir) == before);   // exactly the v3 install again, user\ included
        CHECK(playable("EXE-3") && marker_has(v3) && scratch_gone());
        {   // a crash while still parking (phase 1): some old files moved, the rest never did, and none of them may be lost
            fs::create_directories(dir / "_old", ec);
            fs::rename(dir / "lichii.exe", dir / "_old" / "lichii.exe", ec);
            write_text(dir / "retrohub-upgrade.txt", "to build-97\nsha256 " + v4->sha + "\nphase 1\n");
            hubemu::recover_interrupted(kind, root.u8string());
            CHECK(snapshot(dir) == before && playable("EXE-3") && scratch_gone());
        }
        // the same crash, found by the next install job instead of the start-up check: it recovers, then upgrades
        fs::create_directories(dir / "_old", ec);
        for (auto& c : fs::directory_iterator(dir, ec)) {
            const std::string n = c.path().filename().u8string();
            if (n == "user" || n == "_old") continue;
            fs::rename(c.path(), dir / "_old" / n, ec);
        }
        write_text(dir / "retrohub-upgrade.txt", "to build-97\nsha256 " + v4->sha + "\nphase 2\n");
        write_text(dir / "_extract" / "junk.bin", "junk");
        use(v4);
        CHECK(run(&err) && playable("EXE-4") && marker_has(v4) && snapshot(user) == data && scratch_gone());
        CHECK(read_text(dir / "fourth.dll") == "4" && !fs::exists(dir / "Qt6Core.dll"));
    }

    // ---- 5. a crash after the swap finished (marker written) but before the scratch was removed: nothing is rolled back
    {
        write_text(dir / "_old" / "lichii.exe", "EXE-3");
        write_text(dir / "_extract" / "junk.bin", "junk");
        write_text(dir / "retrohub-upgrade.txt", "to build-97\nsha256 " + v4->sha + "\n");
        hubemu::recover_interrupted(kind, root.u8string());
        CHECK(playable("EXE-4") && marker_has(v4) && scratch_gone() && snapshot(user) == data);
    }

    // ---- 6. scratch left behind with no journal and no marker (a crash while unpacking a first install): user\ stays, the next run ends with a working install
    {
        fs::remove(dir / "retrohub-install.txt", ec);
        fs::remove(dir / "lichii.exe", ec);
        write_text(dir / "_extract" / "half" / "lichii.exe", "partial");
        write_text(dir / "stray.dll", "stray");
        offline = true;
        err.clear();
        CHECK(!run(&err));   // even a failed first install keeps the player's data
        CHECK(snapshot(user) == data && !fs::exists(dir / "stray.dll") && !fs::exists(dir / "_extract") && !fs::exists(dir / "lichii.exe"));
        CHECK(hubemu::find(kind, "", "", root.u8string()).exe.empty());
        offline = false;
        CHECK(run(&err) && playable("EXE-4") && marker_has(v4) && snapshot(user) == data && scratch_gone());
    }
    // ---- 7. a power cut while the first journal was written: it is empty and nothing has moved yet, so nothing may be removed
    {
        const Files before = snapshot(dir);
        fs::create_directories(dir / "_old", ec);
        write_text(dir / "retrohub-upgrade.txt", "");
        write_text(dir / "retrohub-upgrade.txt.tmp", "to build-98\nsha");
        hubemu::recover_interrupted(kind, root.u8string());
        CHECK(snapshot(dir) == before && playable("EXE-4") && marker_has(v4) && scratch_gone() && !fs::exists(dir / "retrohub-upgrade.txt.tmp"));
        // no phase line, and the new build's lichii.exe already clashes with the parked old one: the old one comes back over it
        fs::create_directories(dir / "_old", ec);
        fs::rename(dir / "lichii.exe", dir / "_old" / "lichii.exe", ec);
        write_text(dir / "lichii.exe", "EXE-NEW");
        write_text(dir / "retrohub-upgrade.txt", "to build-98\nsha256 0000\n");
        hubemu::recover_interrupted(kind, root.u8string());
        CHECK(snapshot(dir) == before && playable("EXE-4") && scratch_gone());
    }

#if RH_WIN   // sections 8-11 hold a file open without FILE_SHARE_DELETE so a rename fails (Windows only)
    // ---- 8. a rollback that cannot finish yet (a parked file still in use): the next install job must keep _old, not wipe it, and finish later
    {
        const Files before = snapshot(dir);
        fs::create_directories(dir / "_old", ec);
        for (auto& c : fs::directory_iterator(dir, ec)) {
            const std::string n = c.path().filename().u8string();
            if (n == "user" || n == "_old") continue;
            fs::rename(c.path(), dir / "_old" / n, ec);
        }
        write_text(dir / "retrohub-upgrade.txt", "to build-98\nsha256 0000\nphase 2\n");
        const fs::path parked = dir / "_old" / "lichii.exe";
        HANDLE h = CreateFileW(parked.wstring().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);   // no FILE_SHARE_DELETE: it cannot move back
        CHECK(h != INVALID_HANDLE_VALUE);
        fetches = 0;
        err.clear();
        const bool r = run(&err);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        CHECK(!r && err.find("could not be finished") != std::string::npos && fetches == 0);
        CHECK(fs::exists(parked) && fs::exists(dir / "retrohub-upgrade.txt") && snapshot(user) == data);   // the only copy of the old exe survived
        CHECK(read_text(dir / "retrohub-upgrade.txt").find("phase 3") != std::string::npos && fs::exists(dir / "retrohub-install.txt"));   // the rest is back, and marked as old
        fetches = 0;
        CHECK(run(&err) && fetches == 0);   // file free again: rolled back, and the install is current, so nothing is downloaded
        CHECK(snapshot(dir) == before && playable("EXE-4") && marker_has(v4) && scratch_gone());
    }

    auto park_all = [&]() {
        fs::create_directories(dir / "_old", ec);
        for (auto& c : fs::directory_iterator(dir, ec)) {
            const std::string n = c.path().filename().u8string();
            if (n == "user" || n == "_old") continue;
            fs::rename(c.path(), dir / "_old" / n, ec);
        }
    };
    auto lock = [](const fs::path& f) {   // no FILE_SHARE_DELETE: it can be read, but not renamed, replaced or deleted
        return CreateFileW(f.wstring().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    };

    // ---- 9. phase 2 with a new file to drop, and the journal cannot be rewritten to phase 3: nothing may move back yet, and nothing old may be lost
    {
        const Files before = snapshot(dir);
        park_all();
        write_text(dir / "retrohub-upgrade.txt", "to build-98\nsha256 0000\nphase 2\n");
        write_text(dir / "fresh.dll", "new-build-file");
        HANDLE h = lock(dir / "retrohub-upgrade.txt");
        CHECK(h != INVALID_HANDLE_VALUE);
        fetches = 0;
        err.clear();
        const bool r = run(&err);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        CHECK(!r && err.find("could not be finished") != std::string::npos && fetches == 0);
        CHECK(!fs::exists(dir / "fresh.dll") && fs::exists(dir / "_old" / "lichii.exe") && fs::exists(dir / "_old" / "retrohub-install.txt"));   // new file gone, old ones still parked
        CHECK(read_text(dir / "retrohub-upgrade.txt").find("phase 2") != std::string::npos && snapshot(user) == data);
        CHECK(hubemu::find(kind, "", "", root.u8string()).exe.empty());
        fetches = 0;
        CHECK(run(&err) && fetches == 0);
        CHECK(snapshot(dir) == before && playable("EXE-4") && marker_has(v4) && scratch_gone());
    }

    // ---- 10. a new file that cannot be dropped yet (in use): nothing moves back, phase 2 stays; once free, it goes and the old build returns
    {
        const Files before = snapshot(dir);
        park_all();
        write_text(dir / "retrohub-upgrade.txt", "to build-98\nsha256 0000\nphase 2\n");
        write_text(dir / "fresh.dll", "new-build-file");
        HANDLE h = lock(dir / "fresh.dll");
        CHECK(h != INVALID_HANDLE_VALUE);
        err.clear();
        const bool r = run(&err);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        CHECK(!r && fs::exists(dir / "_old" / "lichii.exe") && read_text(dir / "retrohub-upgrade.txt").find("phase 2") != std::string::npos && snapshot(user) == data);
        fetches = 0;
        CHECK(run(&err) && fetches == 0);
        CHECK(snapshot(dir) == before && playable("EXE-4") && scratch_gone());
    }

    // ---- 11. a restore stuck half way with lichii.exe and the marker already back: it must not count as installed (Play would start a half build)
    {
        const Files before = snapshot(dir);
        park_all();
        write_text(dir / "retrohub-upgrade.txt", "to build-98\nsha256 0000\nphase 2\n");
        HANDLE h = lock(dir / "_old" / "fourth.dll");
        CHECK(h != INVALID_HANDLE_VALUE);
        err.clear();
        const bool r = run(&err);
        CHECK(!r && fs::exists(dir / "lichii.exe") && fs::exists(dir / "retrohub-install.txt") && fs::exists(dir / "_old" / "fourth.dll"));
        CHECK(hubemu::find(kind, "", "", root.u8string()).exe.empty());   // not playable while the journal is there
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        hubemu::recover_interrupted(kind, root.u8string());   // the next start finishes it
        CHECK(snapshot(dir) == before && playable("EXE-4") && marker_has(v4) && scratch_gone());
    }
#endif
    hubemu::set_install_test_hooks(nullptr);
    fs::remove_all(root, ec);
}

/* Fritchii specifics on top of the shared install / upgrade test above: its own folder, the placeholder pin, and its updater's leftovers. */
static void test_fritchii_install(const fs::path& root) {
    using namespace upg;
    std::error_code ec;
    fs::remove_all(root, ec);
    const hubemu::Kind K = hubemu::Kind::Fritchii;
    CHECK(std::string(hubemu::name(K)) == "Fritchii" && hubemu::is_nx(K) && hubemu::is_nx(hubemu::Kind::Lichii) && !hubemu::is_nx(hubemu::Kind::Cemu));
    CHECK(hubemu::managed_dir(K, root.u8string()) != hubemu::managed_dir(hubemu::Kind::Lichii, root.u8string()));
    CHECK(fs::u8path(hubemu::managed_dir(K, root.u8string())).filename() == "fritchii");
#if RH_WIN
    CHECK(std::wstring(hubemu::release(K).exe) == L"lichii.exe" && std::string(hubemu::release(K).license) == "GPL-3.0" && std::string(hubemu::release(K).version) == "v5.8.4");
    // the v5.8.4 pin is real: RetroHub's own local build of Fritchii v5.8.4 (emulators.cpp, fritchii_pin)
    {
        const hubemu::Release& r = hubemu::release(K);
        CHECK(!hubemu::release_is_placeholder(K) && !hubemu::release_is_placeholder(hubemu::Kind::Lichii));
        CHECK(std::wstring(r.host) == L"github.com" && std::wstring(r.path) == L"/fatty8me2/Fritchii/releases/download/retrohub-fritchii-v5.8.4/Fritchii-v5.8.4-RetroHub-windows-x64.zip");
        CHECK(r.size == 66372119ull && std::string(r.sha256) == "3b359e27ef2eed69a1ce620e65d051f4c533613fb688ec2ea1692035108f6523");
    }
#else   // macOS: Lichii has a real pin, Fritchii (built from source) is still a placeholder: nothing is downloaded for it
    CHECK(std::string(hubemu::release(K).license) == "GPL-3.0" && hubemu::release_is_placeholder(K) && !hubemu::release_is_placeholder(hubemu::Kind::Lichii));
    {
        std::string perr;
        CHECK(!hubemu::install_blocking(K, root.u8string(), &perr, nullptr) && perr.find("not available on macOS yet") != std::string::npos);   // never a Windows zip
        CHECK(!fs::exists(root / "_downloads") && hubemu::find(K, "", "", root.u8string()).exe.empty());
    }
#endif
    // a placeholder pin (all-zero sha) still refuses with a plain message and creates nothing
    {
        const hubemu::Release ph = {"v0", L"github.com", L"/x/y.zip", 0, "0000000000000000000000000000000000000000000000000000000000000000", L"lichii.exe", "GPL-3.0"};
        hubemu::InstallTestHooks hp;
        hp.kind = K;
        hp.release = &ph;
        hubemu::set_install_test_hooks(&hp);
        CHECK(hubemu::release_is_placeholder(K));
        std::string err;
        #if RH_WIN
        CHECK(!hubemu::install_blocking(K, root.u8string(), &err, nullptr) && err.find("not published") != std::string::npos);
#else
        CHECK(!hubemu::install_blocking(K, root.u8string(), &err, nullptr) && err.find("not available on macOS yet") != std::string::npos);
#endif
        CHECK(hubemu::find(K, "", "", root.u8string()).exe.empty());
        hubemu::set_install_test_hooks(nullptr);
    }
    auto v1 = make_rel(root / "zips" / "f1.zip", "v4.1", {{"lichii.exe", "FEXE-1"}, {"eden-cli.exe", "cli"}, {"lichii.pdb", "pdb"}, {"vc_redist.x64.exe", "vc"}, {"Qt6Core.dll", "qt"}});
    hubemu::InstallTestHooks hk;
    hk.kind = K;
    hk.release = &v1->r;
    hk.fetch = [&](const hubemu::Release&, const std::string& out, std::string*) { std::error_code e2; fs::copy_file(v1->zip, fs::u8path(out), fs::copy_options::overwrite_existing, e2); return !e2; };
    hk.running = [](const std::string&) { return false; };
    hubemu::set_install_test_hooks(&hk);
    CHECK(!hubemu::release_is_placeholder(K));   // a real (test) pin
    std::string err;
    CHECK(hubemu::install_blocking(K, root.u8string(), &err, nullptr));
    const fs::path dir = fs::u8path(hubemu::managed_dir(K, root.u8string()));
    CHECK(read_text(dir / "lichii.exe") == "FEXE-1" && fs::exists(dir / "eden-cli.exe") && fs::is_directory(dir / "user"));
    CHECK(!fs::exists(dir / "lichii.pdb") && !fs::exists(dir / "vc_redist.x64.exe"));            // deleted like Lichii's
    CHECK(!fs::exists(dir / "update-staging") && hubemu::update_leftovers(K, dir.u8string()).empty());   // the installer never leaves updater files
    CHECK(!fs::exists(fs::u8path(hubemu::managed_dir(hubemu::Kind::Lichii, root.u8string()))));    // and never touches Lichii's folder
    CHECK(hubemu::find(K, "", "", root.u8string()).exe == (dir / "lichii.exe").u8string() && !hubemu::find(K, "", "", root.u8string()).outdated);
    write_text(dir / "user" / "keys" / "prod.keys", "FRITCHII-KEYS");
    // Fritchii's own updater was cut short: update-staging beside the exe. The install counts as outdated (Play offers the reinstall) and the reinstall clears it.
    fs::create_directories(dir / "update-staging" / "x", ec);
    write_text(dir / "update-staging" / "x" / "half.dll", "half");
    write_text(dir / "update-journal.json", "{}");
    CHECK(hubemu::update_leftovers(K, dir.u8string()) != "");
    CHECK(hubemu::find(K, "", "", root.u8string()).outdated);
    CHECK(hubemu::install_blocking(K, root.u8string(), &err, nullptr));   // same pin, but the leftovers force the reinstall
    CHECK(hubemu::update_leftovers(K, dir.u8string()).empty() && !hubemu::find(K, "", "", root.u8string()).outdated);
    CHECK(read_text(dir / "lichii.exe") == "FEXE-1" && read_text(dir / "user" / "keys" / "prod.keys") == "FRITCHII-KEYS");   // data kept
    // Lichii's check is unchanged: a folder named update-staging beside a Lichii install means nothing
    CHECK(hubemu::update_leftovers(hubemu::Kind::Lichii, dir.u8string()).empty());
    hubemu::set_install_test_hooks(nullptr);
    fs::remove_all(root, ec);
}

/* ---- install robustness: resume, verification, plain disk messages, rename retry, tar stderr, leftover pass. Temp dirs and local hooks only. ---- */
static std::string pseudo_random_bytes(size_t n) {
    std::string s(n, 0);
    uint32_t x = 12345;
    for (char& c : s) { x = x * 1664525u + 1013904223u; c = (char)(x >> 24); }
    return s;
}

static void test_install_robustness(const fs::path& root) {
    using namespace upg;
    using Reply = hubemu::InstallTestHooks::HttpReply;
    std::error_code ec;
    fs::remove_all(root, ec);
    const hubemu::Kind K = hubemu::Kind::Lichii;
    const fs::path dir = fs::u8path(hubemu::managed_dir(K, root.u8string()));
    const fs::path dls = root / "_downloads";
    const fs::path part = dls / "lichii-windows-x86_64.zip.part";
    auto v1 = make_rel(root / "zips" / "r1.zip", "build-r1", {{"lichii.exe", "EXE-R1"}, {"Qt6Core.dll", pseudo_random_bytes(300000)}, {"old_only.dll", "old"}});
    auto v2 = make_rel(root / "zips" / "r2.zip", "build-r2", {{"lichii.exe", "EXE-R2"}, {"Qt6Core.dll", pseudo_random_bytes(200000)}});
    std::map<std::string, std::string> blob = {{v1->sha, read_text(v1->zip)}, {v2->sha, read_text(v2->zip)}};
    const std::string& z1 = blob[v1->sha];
    const size_t half = z1.size() / 2;
    CHECK(z1.size() > 64 * 1024 * 2);   // several reads per request

    const hubemu::Release* cur = &v1->r;
    std::vector<uint64_t> offsets;
    std::function<bool(uint64_t, const std::string&, Reply*)> script;
    auto whole = [](const std::string& z, Reply* o) { o->status = 200; o->body = z; };
    auto range = [](const std::string& z, uint64_t off, Reply* o, size_t len = std::string::npos) { o->status = 206; o->range_start = off; o->range_total = z.size(); o->body = z.substr((size_t)off, len); };
    auto drop_first_half = [&](const std::string& z, Reply* o) { o->status = 200; o->body = z.substr(0, z.size() / 2); o->drop_after_body = true; };
    hubemu::InstallTestHooks hk;
    hk.kind = K;
    hk.release = cur;
    hk.running = [](const std::string&) { return false; };
    hk.serve = [&](const hubemu::Release& r, uint64_t off, Reply* o) { offsets.push_back(off); return script(off, blob[r.sha256], o); };
    hubemu::set_install_test_hooks(&hk);
    auto use = [&](const std::shared_ptr<Rel>& r) { cur = &r->r; hk.release = cur; };
    auto run = [&](std::string* e) { e->clear(); return hubemu::install_blocking(K, root.u8string(), e, nullptr); };
    auto reset = [&]() { std::error_code e2; fs::remove_all(dir, e2); fs::remove_all(dls, e2); offsets.clear(); hk.write_fault = nullptr; hk.free_space = nullptr; };
    auto installed = [&](const char* exe) { return read_text(dir / "lichii.exe") == exe && fs::exists(dir / "retrohub-install.txt"); };
    auto pin_of = [](const std::shared_ptr<Rel>& r) { return r->sha + " " + std::to_string((unsigned long long)r->size) + "\n"; };
    auto put_part = [&](const std::string& bytes, const std::string& pin = std::string()) {   // a partial file plus its pin sidecar (default: v1's pin)
        fs::create_directories(dls, ec);
        write_file(part, Bytes(bytes.begin(), bytes.end()));
        if (pin != "none") write_text(fs::u8path(part.u8string() + ".pin"),pin.empty() ? pin_of(v1) : pin);
    };
    const std::vector<uint64_t> zero = {0}, zero_half = {0, half}, half_zero = {half, 0}, only_half = {half};
    std::string err;

    // ---- a dropped connection mid-file resumes with a Range request and the download completes
    use(v1);
    reset();
    script = [&](uint64_t off, const std::string& z, Reply* o) { if (off == 0 && offsets.size() == 1) drop_first_half(z, o); else range(z, off, o); return true; };
    CHECK(run(&err) && installed("EXE-R1") && offsets == zero_half && !fs::exists(part));

    // ---- a server that ignores Range (answers 200 with the whole file): the file is rewritten cleanly
    reset();
    script = [&](uint64_t off, const std::string& z, Reply* o) { if (offsets.size() == 1) drop_first_half(z, o); else whole(z, o); (void)off; return true; };
    CHECK(run(&err) && installed("EXE-R1") && offsets == zero_half && !fs::exists(part));

    // ---- a corrupted resume: the checksum rejects it, the partial file is deleted, and the next try starts from zero (never resumed again)
    reset();
    script = [&](uint64_t off, const std::string& z, Reply* o) {
        if (offsets.size() == 1) drop_first_half(z, o);
        else { range(z, off, o); o->body[o->body.size() / 2] ^= 0x55; }
        return true;
    };
    CHECK(!run(&err) && err.find("checksum mismatch") != std::string::npos && offsets == zero_half);
    CHECK(!fs::exists(part) && !fs::exists(dir / "retrohub-install.txt") && !fs::exists(dir / "lichii.exe"));
    offsets.clear();
    script = [&](uint64_t, const std::string& z, Reply* o) { whole(z, o); return true; };
    CHECK(run(&err) && installed("EXE-R1") && offsets == zero);

    // ---- a partial file left by an earlier run (crash, cancel) is resumed at its length
    reset();
    put_part(z1.substr(0, half));
    script = [&](uint64_t off, const std::string& z, Reply* o) { range(z, off, o); return true; };
    CHECK(run(&err) && installed("EXE-R1") && offsets == only_half && !fs::exists(part));

    // ---- a 200 reply to a Range request rewrites the file (no append): the install still verifies
    reset();
    put_part(z1.substr(0, half));
    script = [&](uint64_t off, const std::string& z, Reply* o) { (void)off; whole(z, o); return true; };
    CHECK(run(&err) && installed("EXE-R1") && offsets == only_half && !fs::exists(part));

    // ---- a 206 that states another total size is rejected: start over
    reset();
    put_part(z1.substr(0, half));
    script = [&](uint64_t off, const std::string& z, Reply* o) { if (off > 0) { range(z, off, o); o->range_total = z.size() + 5; } else whole(z, o); return true; };
    CHECK(run(&err) && installed("EXE-R1") && offsets == half_zero);

    // ---- a partial file of an OLDER pin with the same name (or with no pin sidecar) is wiped up front, not resumed
    reset();
    put_part(z1.substr(0, half), "0000 123\n");
    script = [&](uint64_t off, const std::string& z, Reply* o) { if (off > 0) range(z, off, o); else whole(z, o); return true; };
    CHECK(run(&err) && installed("EXE-R1") && offsets == zero);
    reset();
    put_part(z1.substr(0, half), "none");
    CHECK(run(&err) && installed("EXE-R1") && offsets == zero && !fs::exists(part.u8string() + ".pin"));

    // ---- 416: the server refuses the range: start over
    reset();
    put_part(z1.substr(0, half));
    script = [&](uint64_t off, const std::string& z, Reply* o) { if (off > 0) o->status = 416; else whole(z, o); return true; };
    CHECK(run(&err) && installed("EXE-R1") && offsets == half_zero);

    // ---- a 206 whose Content-Range does not start where asked: start over
    reset();
    put_part(z1.substr(0, half));
    script = [&](uint64_t off, const std::string& z, Reply* o) { if (off > 0) { range(z, off, o); o->range_start = off + 1; } else whole(z, o); return true; };
    CHECK(run(&err) && installed("EXE-R1") && offsets == half_zero);

    // ---- a partial file longer than the pinned size is not a prefix of it: deleted, fresh download
    reset();
    put_part(z1 + "x");
    script = [&](uint64_t, const std::string& z, Reply* o) { whole(z, o); return true; };
    CHECK(run(&err) && installed("EXE-R1") && offsets == zero);

    // ---- the partial file of a failed verification is never reused: wrong bytes of the right length
    reset();
    {
        std::string bad = z1.substr(0, half);
        bad[10] ^= 0x7F;
        put_part(bad);
    }
    script = [&](uint64_t off, const std::string& z, Reply* o) { range(z, off, o); return true; };
    CHECK(!run(&err) && err.find("checksum mismatch") != std::string::npos && !fs::exists(part));
    offsets.clear();
    script = [&](uint64_t, const std::string& z, Reply* o) { whole(z, o); return true; };
    CHECK(run(&err) && installed("EXE-R1") && offsets == zero);

    // ---- the connection keeps dropping: three resumes, then a plain message; the partial file stays so the next try continues
    reset();
    script = [&](uint64_t off, const std::string& z, Reply* o) { if (off == 0) { whole(z, o); o->body.resize(10); } else range(z, off, o, 10); o->drop_after_body = true; return true; };
    CHECK(!run(&err) && err.find("download interrupted") != std::string::npos && err.find("continue where it stopped") != std::string::npos);
    CHECK(offsets == std::vector<uint64_t>({0, 10, 20, 30}) && fs::exists(part) && fs::file_size(part) == 40);
    CHECK(!fs::exists(dir / "retrohub-install.txt") && !fs::exists(dir / "lichii.exe"));
    offsets.clear();
    script = [&](uint64_t off, const std::string& z, Reply* o) { range(z, off, o); return true; };
    CHECK(run(&err) && installed("EXE-R1") && offsets == std::vector<uint64_t>({40}));

    // ---- the server cannot be reached
    reset();
    script = [&](uint64_t, const std::string&, Reply*) { return false; };
    CHECK(!run(&err) && err.find("could not reach") != std::string::npos && !fs::exists(dir / "lichii.exe"));

    // ---- disk full / locked / denied while writing: plain English, no Windows code in the message, nothing half installed
    struct Fault { unsigned long code; const char* words; };
    for (const Fault& f : {Fault{ERROR_DISK_FULL, "disk is full"}, Fault{ERROR_HANDLE_DISK_FULL, "disk is full"}, Fault{ERROR_SHARING_VIOLATION, "antivirus"},
                           Fault{ERROR_ACCESS_DENIED, "would not let RetroHub write"}}) {
        reset();
        script = [&](uint64_t off, const std::string& z, Reply* o) { if (off == 0) whole(z, o); else range(z, off, o); return true; };
        const unsigned long code = f.code;
        hk.write_fault = [&, code](uint64_t pos) -> unsigned long { return pos >= half ? code : 0; };
        CHECK(!run(&err));
        CHECK(err.find(f.words) != std::string::npos);
        CHECK(err.find(std::to_string(f.code)) == std::string::npos && err.find("error") == std::string::npos && err.find("0x") == std::string::npos);
        CHECK(!fs::exists(dir / "retrohub-install.txt") && !fs::exists(dir / "lichii.exe"));
        hk.write_fault = nullptr;
        offsets.clear();
        CHECK(run(&err) && installed("EXE-R1"));   // space freed / lock gone: the next try completes (resuming the partial file)
    }
    {   // the log keeps the Windows code
        const std::string lg = read_text(root / "install-log.txt");
#if RH_WIN
        CHECK(lg.find("Windows error 112") != std::string::npos && lg.find("Windows error 32") != std::string::npos && lg.find("Windows error 5") != std::string::npos);
#else
        CHECK(lg.find("system error 28") != std::string::npos && lg.find("system error 16") != std::string::npos && lg.find("system error 13") != std::string::npos);
#endif
    }

    // ---- free-space precheck: fails before downloading anything, names the space needed
    reset();
    hk.free_space = [](const std::string&, uint64_t* fr) { *fr = 1ull << 20; return true; };
    script = [&](uint64_t, const std::string& z, Reply* o) { whole(z, o); return true; };
    CHECK(!run(&err) && err.find("not enough free disk space") != std::string::npos && err.find("MB") != std::string::npos && err.find("only 1 MB is free") != std::string::npos);
    CHECK(offsets.empty() && !fs::exists(part));
    hk.free_space = [&](const std::string&, uint64_t* fr) { *fr = v1->size / 2 * 5 + (100ull << 20) + 1000; return true; };   // just enough
    CHECK(run(&err) && installed("EXE-R1") && offsets == zero);
    reset();

    // ---- rename retry: a build file held by antivirus for a moment does not fail the upgrade; one held for good fails with the OS reason, and the old build stays
    script = [&](uint64_t, const std::string& z, Reply* o) { whole(z, o); return true; };
    CHECK(run(&err) && installed("EXE-R1"));
    write_text(dir / "user" / "keys" / "prod.keys", "KEYS");
    use(v2);
#if RH_WIN   // (a held-open file blocks a rename only on Windows)
    {
        HANDLE h = CreateFileW((dir / "Qt6Core.dll").wstring().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);   // no FILE_SHARE_DELETE
        CHECK(h != INVALID_HANDLE_VALUE);
        std::thread releaser([h] { Sleep(450); CloseHandle(h); });
        const bool r = run(&err);
        releaser.join();
        CHECK(r && installed("EXE-R2") && read_text(dir / "user" / "keys" / "prod.keys") == "KEYS" && !fs::exists(dir / "old_only.dll") && !fs::exists(dir / "_old"));
    }
    use(v1);
    {
        HANDLE h = CreateFileW((dir / "Qt6Core.dll").wstring().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        CHECK(h != INVALID_HANDLE_VALUE);
        offsets.clear();
        // (v1 is "older" than the installed v2 but a different pin: the job installs it as an upgrade)
        const bool r = run(&err);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        const size_t at = err.find("(is something using it?): ");
        CHECK(!r && err.find("could not move") != std::string::npos && at != std::string::npos && err.size() > at + 26);   // the OS reason follows
        CHECK(installed("EXE-R2") && read_text(dir / "user" / "keys" / "prod.keys") == "KEYS" && !fs::exists(dir / "_old") && !fs::exists(dir / "retrohub-upgrade.txt"));   // rolled back as before
    }
#else
    CHECK(run(&err) && installed("EXE-R2"));   // macOS: no held-open lock; the plain upgrade to v2 must work
    use(v1);
#endif

    // ---- a failed 7z unpack says what tar said (Dolphin ships as .7z)
    {
        const std::string junk = pseudo_random_bytes(5000);
        const std::string jpath = (root / "zips" / "junk.7z").u8string();
        write_file(fs::u8path(jpath), Bytes(junk.begin(), junk.end()));
        const std::string jsha = hubemu::sha256_file(jpath);
        const hubemu::Release r7 = {"2509", L"example.invalid", L"/test/dolphin.7z", (uint64_t)junk.size(), jsha.c_str(), L"Dolphin.exe", "GPL-2.0+"};
        hubemu::InstallTestHooks h7;
        h7.kind = hubemu::Kind::Dolphin;
        h7.release = &r7;
        h7.serve = [&](const hubemu::Release&, uint64_t, Reply* o) { o->status = 200; o->body = junk; return true; };
        hubemu::set_install_test_hooks(&h7);
        std::string e7;
        const bool r = hubemu::install_blocking(hubemu::Kind::Dolphin, root.u8string(), &e7, nullptr);
        const size_t at = e7.find("tar exit");
        if (r || at == std::string::npos || e7.find(": ", at) == std::string::npos) std::printf("tar error text was: %s\n", e7.c_str());
        CHECK(!r && at != std::string::npos && e7.find(": ", at) != std::string::npos && e7.find("tar exit 1)") == std::string::npos);
        CHECK(!fs::exists(fs::u8path(hubemu::managed_dir(hubemu::Kind::Dolphin, root.u8string())) / "Dolphin.exe") && !fs::exists(dls / "list.txt") && !fs::exists(dls / "list.txt.err"));
        hubemu::set_install_test_hooks(&hk);
    }
    hubemu::set_install_test_hooks(nullptr);
    fs::remove_all(root, ec);
}

static void test_cleanup_leftovers(const fs::path& root) {
    using namespace upg;
    std::error_code ec;
    fs::remove_all(root, ec);
    hubemu::set_cleanup_test_root(root.u8string());
    auto age = [](const fs::path& p, int hours) { std::error_code e; fs::last_write_time(p, fs::file_time_type::clock::now() - std::chrono::hours(hours), e); };
    auto D = [&](hubemu::Kind k) { return fs::u8path(hubemu::managed_dir(k, root.u8string())); };
    const fs::path dl = root / "_downloads";
    write_text(dl / "a.zip.part", "x");
    write_text(dl / "list.txt", "z");
    write_text(dl / "fresh.zip", "y");
    age(dl / "a.zip.part", 48);
    age(dl / "list.txt", 30);
    // Lichii: abandoned scratch (no journal) goes; the player's data stays
    write_text(D(hubemu::Kind::Lichii) / "_old" / "x.dll", "x");
    write_text(D(hubemu::Kind::Lichii) / "_extract" / "sub" / "y.dll", "y");
    write_text(D(hubemu::Kind::Lichii) / pin_exe(hubemu::Kind::Lichii), "EXE");
    write_text(D(hubemu::Kind::Lichii) / "retrohub-install.txt", "Lichii x\nsha256 0\n");
    write_text(D(hubemu::Kind::Lichii) / "user" / "keys" / "prod.keys", "KEYS");
    age(D(hubemu::Kind::Lichii) / "_old", 2);
    age(D(hubemu::Kind::Lichii) / "_extract" / "sub", 2);
    age(D(hubemu::Kind::Lichii) / "_extract", 2);
    // Fritchii: a journal beside _old means recover_interrupted owns it
    write_text(D(hubemu::Kind::Fritchii) / "_old" / "keep.dll", "k");
    write_text(D(hubemu::Kind::Fritchii) / "retrohub-upgrade.txt", "to x\nsha256 0\nphase 2\n");
    age(D(hubemu::Kind::Fritchii) / "_old", 5);
    // Cemu: fresh scratch (maybe another RetroHub is working on it) stays
    write_text(D(hubemu::Kind::Cemu) / "_extract" / "z.dll", "z");
    // Azahar: a user folder inside the scratch: left alone
    write_text(D(hubemu::Kind::Azahar) / "_extract" / "user" / "x.bin", "u");
    age(D(hubemu::Kind::Azahar) / "_extract", 5);
    // PCSX2: other names are never touched, whatever their age
    write_text(D(hubemu::Kind::Pcsx2) / "other" / "keep.txt", "keep");
    age(D(hubemu::Kind::Pcsx2) / "other", 50);
    // Dolphin: a link inside the scratch: left alone, and what it points at is untouched
    const fs::path outside = root / "outside";
    write_text(outside / "precious.txt", "precious");
    write_text(D(hubemu::Kind::Dolphin) / "_old" / "a.dll", "a");
    write_text(D(hubemu::Kind::Dolphin) / pin_exe(hubemu::Kind::Dolphin), "D");
    write_text(D(hubemu::Kind::Dolphin) / "retrohub-install.txt", "Dolphin x\nsha256 0\n");
    // PCSX2: an old _old but the live install has no exe / marker: it may be the only working copy, so it stays
    write_text(D(hubemu::Kind::Pcsx2) / "_old" / "pcsx2-qt.exe", "P");
    age(D(hubemu::Kind::Pcsx2) / "_old", 5);
    const bool linked = [&] {
        const fs::path lnk = D(hubemu::Kind::Dolphin) / "_old" / "lnk";
        std::error_code e;
        fs::create_directory_symlink(outside, lnk, e);
        if (!e) return true;
        const std::string cmd = "cmd /c mklink /J \"" + lnk.u8string() + "\" \"" + outside.u8string() + "\" >nul 2>&1";   // a junction needs no privilege
        std::system(cmd.c_str());
        return fs::exists(lnk / "precious.txt", e);
    }();
    age(D(hubemu::Kind::Dolphin) / "_old", 5);
    // a folder that is not in the managed list is never looked at
    write_text(root / "stranger" / "_old" / "mine.txt", "mine");
    age(root / "stranger" / "_old", 99);

    CHECK(hubemu::cleanup_leftovers((root / "no_such_root").u8string()) == 0);
    {   // wrong roots are refused outright: nothing is deleted
        write_text(root / "emulators" / "lichii" / "_old" / "q.dll", "q");
        age(root / "emulators" / "lichii" / "_old", 5);
        CHECK(hubemu::cleanup_leftovers("") == 0 && hubemu::cleanup_leftovers("emulators") == 0 && hubemu::cleanup_leftovers("C:\\") == 0 && hubemu::cleanup_leftovers("C:") == 0);
        CHECK(hubemu::cleanup_leftovers((root / "emulators").u8string()) == 0);   // right leaf, wrong parent (not the hub data dir)
        CHECK(hubemu::cleanup_leftovers((fs::path("relative") / "emulators").u8string()) == 0);
        CHECK(fs::exists(root / "emulators" / "lichii" / "_old" / "q.dll") && fs::exists(dl / "a.zip.part"));
        fs::remove_all(root / "emulators", ec);
    }
    const int n = hubemu::cleanup_leftovers(root.u8string());
    CHECK(n == (linked ? 4 : 5));   // two old downloads + Lichii's _old and _extract (+ Dolphin's _old when no link could be made)
    CHECK(!fs::exists(dl / "a.zip.part") && !fs::exists(dl / "list.txt") && fs::exists(dl / "fresh.zip"));
    CHECK(!fs::exists(D(hubemu::Kind::Lichii) / "_old") && !fs::exists(D(hubemu::Kind::Lichii) / "_extract"));
    CHECK(read_text(D(hubemu::Kind::Lichii) / "user" / "keys" / "prod.keys") == "KEYS" && read_text(D(hubemu::Kind::Lichii) / pin_exe(hubemu::Kind::Lichii)) == "EXE");
    CHECK(fs::exists(D(hubemu::Kind::Fritchii) / "_old" / "keep.dll") && fs::exists(D(hubemu::Kind::Fritchii) / "retrohub-upgrade.txt"));
    CHECK(fs::exists(D(hubemu::Kind::Cemu) / "_extract" / "z.dll"));
    CHECK(fs::exists(D(hubemu::Kind::Azahar) / "_extract" / "user" / "x.bin"));
    CHECK(fs::exists(D(hubemu::Kind::Pcsx2) / "_old" / "pcsx2-qt.exe"));
    CHECK(fs::exists(D(hubemu::Kind::Pcsx2) / "other" / "keep.txt") && fs::exists(root / "stranger" / "_old" / "mine.txt"));
    if (linked) CHECK(fs::exists(D(hubemu::Kind::Dolphin) / "_old" / "a.dll") && fs::exists(outside / "precious.txt"));
    else std::printf("(symlink check skipped: no privilege to create one)\n");
    CHECK(hubemu::cleanup_leftovers(root.u8string()) == 0);   // nothing more to do

    // while an install job runs the pass does nothing at all; afterwards it cleans up
    write_text(dl / "old2.part", "x");
    age(dl / "old2.part", 48);
    auto v1 = make_rel(root / "zips" / "c1.zip", "build-c1", {{"lichii.exe", "EXE-C"}});
    hubemu::InstallTestHooks hk;
    hk.kind = hubemu::Kind::Lichii;
    hk.release = &v1->r;
    hk.running = [](const std::string&) { return false; };
    hk.fetch = [&](const hubemu::Release&, const std::string& out, std::string*) { Sleep(900); std::error_code e; fs::copy_file(v1->zip, fs::u8path(out), fs::copy_options::overwrite_existing, e); return !e; };
    hubemu::set_install_test_hooks(&hk);
    int during = -1, calls = 0;
    std::string err;
    const bool ok = hubemu::install_blocking(hubemu::Kind::Lichii, root.u8string(), &err, [&](int, uint64_t, uint64_t) {
        if (++calls == 3) during = hubemu::cleanup_leftovers(root.u8string());   // (this thread, about half a second in: the job thread holds the lock and sits in the slow fetch)
    });
    hubemu::set_install_test_hooks(nullptr);
    CHECK(ok);
    CHECK(during == 0);
    CHECK(fs::exists(dl / "old2.part"));
    CHECK(hubemu::cleanup_leftovers(root.u8string()) >= 1 && !fs::exists(dl / "old2.part"));
    hubemu::cleanup_leftovers_async("relative");   // the background pass joins cleanly (here it refuses the root at once)
    hubemu::cleanup_leftovers_stop();
    hubemu::cleanup_leftovers_stop();
    hubemu::set_cleanup_test_root("");
    fs::remove_all(root, ec);
}

/* A repair install (exe or marker missing: antivirus quarantine, deleted marker) into an existing managed folder must never delete the emulator's own user data. */
static void test_repair_keeps_userdata(const fs::path& root) {
    using namespace upg;
    std::error_code ec;
    fs::remove_all(root, ec);
    struct Case { hubemu::Kind k; std::vector<std::string> data; };
    const std::vector<Case> cases = {
        {hubemu::Kind::Dolphin, {"User/GC/USA/Card A/mc.raw", "User/Config/Dolphin.ini"}},
        {hubemu::Kind::Cemu, {"portable/mlc01/usr/save/00050000/1019e500/user/80000001/save.dat", "portable/settings.xml"}},
        {hubemu::Kind::Azahar, {"user/sdmc/Nintendo 3DS/a/b/title/00040000/00055d00/data/00000001.sav", "user/nand/data/x"}},
        {hubemu::Kind::Pcsx2, {"inis/PCSX2.ini", "memcards/Mcd001.ps2", "sstates/slot1.p2s", "snaps/a.png"}},
        {hubemu::Kind::Ppsspp, {"memstick/PSP/SAVEDATA/GAME/DATA.BIN", "memstick/PSP/SYSTEM/ppsspp.ini"}},
        {hubemu::Kind::Lrps2, {"user/memcards/Mcd001.ps2"}},
    };
    for (const Case& c : cases) {
        const hubemu::Kind K = c.k;
        const std::wstring wexe = hubemu::release(K).exe;
        const std::string exe_name(wexe.begin(), wexe.end());
        for (int fail = 0; fail < 2; ++fail) {
            const fs::path r = root / (std::string(hubemu::name(K)) + (fail ? "_fail" : "_ok"));
            const fs::path dir = fs::u8path(hubemu::managed_dir(K, r.string()));
            Files before;
            for (const std::string& f : c.data) { before[f] = "DATA:" + f; write_text(dir / fs::u8path(f), before[f]); }
            write_text(dir / "stale.dll", "old");   // program leftover (exe and marker are missing)
            auto rel = make_rel(r / "zips" / "z.zip", "t1", {{exe_name, "EXE"}, {"lib.dll", "lib"}});
            rel->r.exe = wexe.c_str();
            hubemu::InstallTestHooks hk;
            hk.kind = K;
            hk.release = &rel->r;
            hk.fetch = [&](const hubemu::Release&, const std::string& out, std::string* e) {
                if (fail) { *e = "injected failure"; return false; }
                std::error_code e2; fs::copy_file(rel->zip, fs::u8path(out), fs::copy_options::overwrite_existing, e2); return !e2;
            };
            hk.running = [](const std::string&) { return false; };
            hubemu::set_install_test_hooks(&hk);
            std::string err;
            const bool ok = hubemu::install_blocking(K, r.string(), &err, nullptr);
            CHECK(ok == !fail);
            if (!fail) CHECK(fs::exists(dir / fs::u8path(exe_name)) && fs::exists(dir / "retrohub-install.txt"));
            for (const std::string& f : c.data) CHECK(fs::exists(dir / fs::u8path(f)) && read_text(dir / fs::u8path(f)) == before[f]);
            hubemu::set_install_test_hooks(nullptr);
        }
    }
    fs::remove_all(root, ec);
}

#if !RH_WIN
/* ---- macOS: the pin table, .dmg / .tar.xz installs (a synthetic image built here with hdiutil / tar: nothing from the network, nothing run), Rosetta for Cemu ---- */
static int sh(const std::string& cmd) { return std::system((cmd + " >/dev/null 2>&1").c_str()); }
static std::string shq(const fs::path& p) { return "'" + p.string() + "'"; }

static void test_mac_pins_and_archives(const fs::path& root) {
    using hubemu::Kind;
    struct Pin { Kind k; const char* ver; const wchar_t* host; const wchar_t* path; uint64_t size; const char* sha; const wchar_t* exe; };
    const Pin pins[] = {
        {Kind::Dolphin, "2509", L"dl.dolphin-emu.org", L"/releases/2509/dolphin-2509-universal.dmg", 43276379ull, "14b7bd96ead242db4020acd991aae84ee83c3df65de9b09f2e79c8d531bf9780", L"Dolphin.app/Contents/MacOS/Dolphin"},
        {Kind::Ppsspp, "1.20.4", L"www.ppsspp.org", L"/files/1_20_4/PPSSPP_macOS.dmg", 37090805ull, "bad86fc544a2c2fc5795d6a5832a8925d6db43e5789fe507f742305aaa357e17", L"PPSSPPSDL.app/Contents/MacOS/PPSSPPSDL"},
        {Kind::Cemu, "2.6", L"github.com", L"/cemu-project/Cemu/releases/download/v2.6/cemu-2.6-macos-12-x64.dmg", 36588188ull, "698c4b298f94983e4d6c30e9687ba8ff05094dd3930837c5104cddc0b0a49e4e", L"Cemu.app/Contents/MacOS/Cemu"},
        {Kind::Azahar, "2126.2", L"github.com", L"/azahar-emu/azahar/releases/download/2126.2/azahar-macos-arm64-2126.2.zip", 99740365ull, "c24dec2bd5111b7d79513d686c5aece6612cdbf9737b2e6ea99cfc426f1d4aef", L"azahar-macos-arm64-2126.2/Azahar.app/Contents/MacOS/azahar"},
        {Kind::Pcsx2, "2.8.2", L"github.com", L"/PCSX2/pcsx2/releases/download/v2.8.2/pcsx2-v2.8.2-macos-Qt.tar.xz", 24377200ull, "3ed9eb40a33eae67134142c24255a079be444f0616ca29575a04a37981f7d426", L"PCSX2-v2.8.2.app/Contents/MacOS/PCSX2"},
        {Kind::Lichii, "build 177", L"github.com", L"/zortos293/Lichii/releases/download/build-177/lichii-macos-arm64.zip", 80007273ull, "6504170d1530ebe42fe150724f44af20579f24f8336b87379155e1b7c19b775b", L"lichii.app/Contents/MacOS/lichii"},
    };
    for (const Pin& p : pins) {
        const hubemu::Release& r = hubemu::release(p.k);
        CHECK(!hubemu::release_is_placeholder(p.k) && std::string(r.version) == p.ver && std::wstring(r.host) == p.host && std::wstring(r.path) == p.path);
        CHECK(r.size == p.size && std::string(r.sha256) == p.sha && std::wstring(r.exe) == p.exe);
    }
    CHECK(hubemu::release_is_placeholder(Kind::Lrps2) && hubemu::release_is_placeholder(Kind::Fritchii));   // still need a mirrored / self-built asset

    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    // a synthetic app bundle: an executable, a relative symbolic link, a data file
    const fs::path src = root / "src";
    write_text(src / "Fake.app" / "Contents" / "MacOS" / "fake", "#!/bin/sh\nexit 0\n");
    fs::permissions(src / "Fake.app" / "Contents" / "MacOS" / "fake", fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::add, ec);
    write_text(src / "Fake.app" / "Contents" / "Resources" / "data.txt", "DATA");
    fs::create_symlink("../Resources/data.txt", src / "Fake.app" / "Contents" / "MacOS" / "link.txt", ec);
    write_text(src / "readme.txt", "not an app: never copied");

    auto run_install = [&](Kind k, const fs::path& archive, const wchar_t* path, const wchar_t* exe, const fs::path& inst_root, std::string* err) {
        const std::string sha = hubemu::sha256_file(archive.u8string());
        const std::string ver = "t1";
        hubemu::Release rel = {ver.c_str(), L"example.invalid", path, fs::file_size(archive, ec), sha.c_str(), exe, "GPL-3.0"};
        hubemu::InstallTestHooks hk;
        hk.kind = k;
        hk.release = &rel;
        hk.fetch = [&](const hubemu::Release&, const std::string& out, std::string*) { std::error_code e2; fs::copy_file(archive, fs::u8path(out), fs::copy_options::overwrite_existing, e2); return !e2; };
        hk.running = [](const std::string&) { return false; };
        hubemu::set_install_test_hooks(&hk);
        const bool ok = hubemu::install_blocking(k, inst_root.u8string(), err, nullptr);
        hubemu::set_install_test_hooks(nullptr);
        return ok;
    };
    auto check_installed = [&](Kind k, const fs::path& inst_root) {
        const fs::path dir = fs::u8path(hubemu::managed_dir(k, inst_root.u8string()));
        const fs::path app = dir / "Fake.app" / "Contents";
        CHECK(fs::exists(app / "MacOS" / "fake") && (fs::status(app / "MacOS" / "fake").permissions() & fs::perms::owner_exec) != fs::perms::none);
        CHECK(fs::is_symlink(app / "MacOS" / "link.txt") && read_text(app / "MacOS" / "link.txt") == "DATA");   // links survive as links
        CHECK(fs::exists(dir / "retrohub-install.txt") && !fs::exists(dir / "_extract") && !fs::exists(dir / "readme.txt"));
    };

    // .tar.xz (PCSX2's kind of archive): /usr/bin/tar
    {
        const fs::path txz = root / "Fake.tar.xz";
        if (sh("/usr/bin/tar -cJf " + shq(txz) + " -C " + shq(src) + " Fake.app") != 0) { std::printf("SKIP tar.xz install test: tar -cJ failed\n"); }
        else {
            std::string err;
            CHECK(run_install(Kind::Pcsx2, txz, L"/test/Fake.tar.xz", L"Fake.app/Contents/MacOS/fake", root / "r_txz", &err));
            if (!err.empty()) std::printf("tar.xz install: %s\n", err.c_str());
            check_installed(Kind::Pcsx2, root / "r_txz");
        }
    }
    // a tar.xz whose link climbs out of the archive is refused before anything is unpacked
    {
        const fs::path evil = root / "evil";
        write_text(evil / "Evil.app" / "Contents" / "MacOS" / "evil", "x");
        std::error_code e4;
        fs::create_symlink("../../../../escape", evil / "Evil.app" / "Contents" / "MacOS" / "out", e4);
        const fs::path etxz = root / "Evil.tar.xz";
        if (!e4 && sh("/usr/bin/tar -cJf " + shq(etxz) + " -C " + shq(evil) + " Evil.app") == 0) {
            std::string err;
            CHECK(!run_install(Kind::Pcsx2, etxz, L"/test/Evil.tar.xz", L"Evil.app/Contents/MacOS/evil", root / "r_evil", &err) && err.find("link") != std::string::npos);
            CHECK(!fs::exists(root / "r_evil" / "pcsx2" / "retrohub-install.txt"));
        }
    }
    // .dmg (Dolphin / PPSSPP / Cemu): hdiutil attach + ditto of the top-level .app, volume detached again
    {
        const fs::path dmg = root / "Fake.dmg";
        if (sh("/usr/bin/hdiutil create -quiet -volname RHTest -srcfolder " + shq(src) + " -format UDZO -ov " + shq(dmg)) != 0 || !fs::exists(dmg)) {
            std::printf("SKIP dmg install test: hdiutil create failed here\n");
        } else {
            std::string err;
            CHECK(run_install(Kind::Dolphin, dmg, L"/test/Fake.dmg", L"Fake.app/Contents/MacOS/fake", root / "r_dmg", &err));
            if (!err.empty()) std::printf("dmg install: %s\n", err.c_str());
            check_installed(Kind::Dolphin, root / "r_dmg");
            CHECK(!fs::exists(fs::u8path(hubemu::managed_dir(Kind::Dolphin, (root / "r_dmg").u8string())) / "portable.txt"));   // never beside / inside the bundle on macOS
            // no volume is left mounted and no mount folder is left behind
            std::error_code e3;
            bool leftover = false;
            for (fs::directory_iterator it(root / "r_dmg" / "_downloads", e3), end; !e3 && it != end; it.increment(e3))
                if (it->path().filename().string().rfind("mnt-", 0) == 0) leftover = true;
            CHECK(!leftover);
            CHECK(sh("/sbin/mount | /usr/bin/grep -q " + shq(root / "r_dmg")) != 0);
            // a corrupt image fails cleanly: nothing installed, nothing mounted
            const fs::path bad = root / "Bad.dmg";
            write_text(bad, std::string(4096, 'x'));
            err.clear();
            CHECK(!run_install(Kind::Ppsspp, bad, L"/test/Bad.dmg", L"Fake.app/Contents/MacOS/fake", root / "r_bad", &err) && !err.empty());
            CHECK(!fs::exists(fs::u8path(hubemu::managed_dir(Kind::Ppsspp, (root / "r_bad").u8string())) / "retrohub-install.txt"));
        }
    }
    // Cemu needs Rosetta 2 on Apple Silicon: refused with the install command, nothing downloaded
    {
        hubemu::InstallTestHooks hk;
        hk.kind = Kind::Cemu;
        hk.rosetta = 0;
        hubemu::set_install_test_hooks(&hk);
        std::string msg, err;
        CHECK(!hubemu::rosetta_present() && !hubemu::cemu_rosetta_ok(&msg) && msg.find("softwareupdate --install-rosetta") != std::string::npos);
        CHECK(!hubemu::install_blocking(Kind::Cemu, (root / "r_cemu").u8string(), &err, nullptr) && err.find("Rosetta") != std::string::npos);
        CHECK(!fs::exists(root / "r_cemu" / "_downloads") && hubemu::find(Kind::Cemu, "", "", (root / "r_cemu").u8string()).exe.empty());
        hk.rosetta = 1;
        CHECK(hubemu::rosetta_present() && hubemu::cemu_rosetta_ok(nullptr));
        hubemu::set_install_test_hooks(nullptr);
    }
    // the launch helper: RetroHub's own folders, never the player's
    {
        const std::string inst = "/data/emulators/x";
        auto d = hubemu::mac_launch_extra(Kind::Dolphin, inst);
        CHECK(d.env.size() == 1 && d.env[0].first == "DOLPHIN_EMU_USERPATH" && d.env[0].second == inst + "/User");
        auto p2 = hubemu::mac_launch_extra(Kind::Pcsx2, inst);
        CHECK(p2.args == std::vector<std::string>({"-datapath", inst}));
        CHECK(hubemu::mac_launch_extra(Kind::Lichii, inst).cwd == inst && hubemu::mac_launch_extra(Kind::Azahar, inst).cwd == inst);
        CHECK(hubemu::lichii_user_dir(inst + "/lichii.app/Contents/MacOS") == inst + "/user" && hubemu::lichii_user_dir(inst) == inst + "/user");   // beside the .app, never inside it
    }
    fs::remove_all(root, ec);
}
#endif

int main(int argc, char** argv) {
    test_3ds_header();
    test_wiiu_formats();
    test_catalog();
    test_save_paths();
    test_config();

    std::error_code ec;
    fs::path dir = fs::temp_directory_path(ec) / ("hub_emu_test_dir_" + std::to_string(_getpid()));   // per-process: concurrent runs (agents, parallel ctest) must not share/wipe one dir
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    test_library_ids(dir / "lib");
    test_tree_sync(dir / "tree");
    test_sessions(dir / "sess");
    test_prepare_and_find(dir / "prep");
    test_controls_emulators(dir / "ctl");
    test_controls2_emulators(dir / "ctl2");
    test_ppsspp_pin_and_config(dir / "psp");
    test_nx_upgrade(hubemu::Kind::Lichii, dir / "upg");
    test_nx_upgrade(hubemu::Kind::Fritchii, dir / "upg_fritchii");   // the same install / upgrade / recovery scenarios on the Fritchii folder
    test_fritchii_install(dir / "fritchii");
    test_install_robustness(dir / "robust");
    test_cleanup_leftovers(dir / "cleanup");
    test_repair_keeps_userdata(dir / "repair");
#if !RH_WIN
    test_mac_pins_and_archives(dir / "macpins");
#endif
    fs::remove_all(dir, ec);

    int dl_bad = 0;
    if (argc >= 3 && std::string(argv[1]) == "--download") dl_bad = test_download(argv[2]);

    if (g_fail == 0 && dl_bad == 0) {
        std::printf("hub_emu_test: all checks passed\n");
        return 0;
    }
    std::printf("hub_emu_test: %d check(s) failed, %d download(s) failed\n", g_fail, dl_bad);
    return 1;
}
