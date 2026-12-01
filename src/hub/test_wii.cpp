/* Offline unit tests for Nintendo Wii support (Dolphin):
 *   - System::Wii identity, names, launch year, shelf media, boot media
 *   - Disc identification: .iso, .rvz, .wia, .wbfs, .ciso, .gcz (including fallback), .wad skip reason
 *   - Wii NAND save paths (wii_title_id_lo / wii_save_rel) and GameTDB GC-vs-Wii filtering
 *   - Dolphin Wii controller auto-selection, WiimoteNew.ini generation (all 4 modes + SDL pads),
 *     launch args (SYSCONF.IPL.AR), GFX settings (wii.res / no wideScreenHack), prepare_dolphin_wii,
 *     and vault <-> Dolphin NAND save session round-trip. */

#include "boot_logic.h"
#include "console_names.h"
#include "console_years.h"
#include "controls.h"
#include "emu_saves.h"
#include "emulators.h"
#include "game_settings.h"
#include "gametdb.h"
#include "library.h"
#include "logic.h"
#include "plat/plat.h"
#include "shelf_logic.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

static void write_bytes(const fs::path& p, const std::vector<uint8_t>& data) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write((const char*)data.data(), (std::streamsize)data.size());
}

static void write_text(const fs::path& p, const std::string& s) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(s.data(), (std::streamsize)s.size());
}

static std::string read_text(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

static void put_be32(std::vector<uint8_t>& v, size_t off, uint32_t x) {
    v[off] = uint8_t(x >> 24); v[off + 1] = uint8_t(x >> 16);
    v[off + 2] = uint8_t(x >> 8); v[off + 3] = uint8_t(x);
}

static void put_le32(std::vector<uint8_t>& v, size_t off, uint32_t x) {
    v[off] = uint8_t(x); v[off + 1] = uint8_t(x >> 8);
    v[off + 2] = uint8_t(x >> 16); v[off + 3] = uint8_t(x >> 24);
}

static std::vector<uint8_t> make_wii_hdr(const char* id6, uint8_t disc, const char* title) {
    std::vector<uint8_t> h(0x100, 0);
    std::memcpy(h.data(), id6, 6);
    h[6] = disc;
    put_be32(h, 0x18, 0x5D1C9EA3u);   // Wii disc magic
    size_t tl = std::strlen(title);
    if (tl > 0x60) tl = 0x60;
    std::memcpy(h.data() + 0x20, title, tl);
    return h;
}

static void test_identity_and_ui() {
    CHECK(std::string(hub::system_name(hub::System::Wii)) == "Wii");
    CHECK(std::string(hub::system_short(hub::System::Wii)) == "wii");
    CHECK(hub::system_from_short("wii") == hub::System::Wii);
    CHECK(hub::system_from_short("WII") == hub::System::Wii);
    CHECK(std::string(hub::short_name(hub::System::Wii)) == "Wii");
    CHECK(hub::launch_year("wii") == 2006);
    CHECK(hubui::shelf::media_for("wii") == hubui::shelf::Media::WiiCase);
    CHECK(std::string(hubui::shelf::media_key(hubui::shelf::Media::WiiCase)) == "wii-case");
    CHECK(bootanim::media_for(hub::System::Wii) == bootanim::Media::Disc);
    CHECK(bootanim::geo_for(hub::System::Wii).kind == bootanim::Insert::Front);
}

static void test_disc_formats(const fs::path& dir) {
    const fs::path roms = dir / "roms";
    const fs::path data = dir / "data";
    fs::create_directories(roms);
    fs::create_directories(data);
    hub::library_set_data_dir(data.u8string());

    // .iso
    {
        std::vector<uint8_t> iso(0x1000, 0);
        auto hdr = make_wii_hdr("RMGE01", 0, "Super Mario Galaxy");
        std::memcpy(iso.data(), hdr.data(), hdr.size());
        fs::path p = roms / "Super Mario Galaxy.iso";
        write_bytes(p, iso);
        hub::GameEntry e;
        CHECK(hub::identify_game(p.u8string(), &e));
        CHECK(e.system == hub::System::Wii && e.serial == "RMGE01" && e.key == "wii:rmge01-0" && e.title == "Super Mario Galaxy");
    }
    // .rvz (valid Wii + mismatched container/header)
    {
        std::vector<uint8_t> rvz(0x200, 0);
        std::memcpy(rvz.data(), "RVZ\x01", 4);
        put_be32(rvz, 0x48, 2);   // disc_type = Wii
        auto hdr = make_wii_hdr("RSBE01", 0, "Super Smash Bros. Brawl");
        std::memcpy(rvz.data() + 0x58, hdr.data(), 0x80);
        fs::path p = roms / "Brawl.rvz";
        write_bytes(p, rvz);
        hub::GameEntry e;
        CHECK(hub::identify_game(p.u8string(), &e));
        CHECK(e.system == hub::System::Wii && e.serial == "RSBE01" && e.key == "wii:rsbe01-0");

        // mismatch: disc_type=2 (Wii) but GC magic at 0x58+0x1C
        std::vector<uint8_t> bad = rvz;
        put_be32(bad, 0x58 + 0x18, 0);
        put_be32(bad, 0x58 + 0x1C, 0xC2339F3Du);
        fs::path pb = dir / "bad_mismatch.rvz";
        write_bytes(pb, bad);
        hub::GameEntry eb;
        CHECK(!hub::identify_game(pb.u8string(), &eb));
    }
    // .wia
    {
        std::vector<uint8_t> wia(0x200, 0);
        std::memcpy(wia.data(), "WIA\x01", 4);
        put_be32(wia, 0x48, 2);
        auto hdr = make_wii_hdr("RZDE01", 0, "Twilight Princess");
        std::memcpy(wia.data() + 0x58, hdr.data(), 0x80);
        fs::path p = roms / "Twilight.wia";
        write_bytes(p, wia);
        hub::GameEntry e;
        CHECK(hub::identify_game(p.u8string(), &e));
        CHECK(e.system == hub::System::Wii && e.serial == "RZDE01" && e.key == "wii:rzde01-0");
    }
    // .wbfs (valid Wii + invalid GC-inside-WBFS)
    {
        std::vector<uint8_t> wbfs(0x400, 0);
        std::memcpy(wbfs.data(), "WBFS", 4);
        wbfs[8] = 9;   // 1 << 9 = 0x200
        auto hdr = make_wii_hdr("RMCE01", 0, "Mario Kart Wii");
        std::memcpy(wbfs.data() + 0x200, hdr.data(), hdr.size());
        fs::path p = roms / "Mario Kart Wii.wbfs";
        write_bytes(p, wbfs);
        hub::GameEntry e;
        CHECK(hub::identify_game(p.u8string(), &e));
        CHECK(e.system == hub::System::Wii && e.serial == "RMCE01" && e.key == "wii:rmce01-0");

        std::vector<uint8_t> bad = wbfs;
        put_be32(bad, 0x200 + 0x18, 0);
        put_be32(bad, 0x200 + 0x1C, 0xC2339F3Du);
        fs::path pb = dir / "bad_gc.wbfs";
        write_bytes(pb, bad);
        hub::GameEntry eb;
        CHECK(!hub::identify_game(pb.u8string(), &eb));
    }
    // .ciso
    {
        std::vector<uint8_t> ciso(0x8440, 0);
        std::memcpy(ciso.data(), "CISO", 4);
        put_le32(ciso, 4, 0x8000u);
        ciso[8] = 1;
        auto hdr = make_wii_hdr("SMNE01", 0, "New Super Mario Bros. Wii");
        std::memcpy(ciso.data() + 0x8000, hdr.data(), hdr.size());
        fs::path p = roms / "NSMBW.ciso";
        write_bytes(p, ciso);
        hub::GameEntry e;
        CHECK(hub::identify_game(p.u8string(), &e));
        CHECK(e.system == hub::System::Wii && e.serial == "SMNE01" && e.key == "wii:smne01-0");
    }
    // .gcz (Wii sub_type=1 truncated fallback must stay System::Wii, not GC)
    {
        std::vector<uint8_t> gcz(32, 0);
        put_le32(gcz, 0, 0xB10BC001u);
        put_le32(gcz, 4, 1u);   // sub_type = 1 (Wii)
        fs::path p = roms / "Wii Truncated.gcz";
        write_bytes(p, gcz);
        hub::GameEntry e;
        CHECK(hub::identify_game(p.u8string(), &e));
        CHECK(e.system == hub::System::Wii && e.key.rfind("wii:file-", 0) == 0);
    }
    // .wad rejected by scan with .wad reason
    {
        fs::path p = roms / "Channel.wad";
        write_bytes(p, std::vector<uint8_t>(0x200, 0));
        hub::GameEntry e;
        CHECK(!hub::identify_game(p.u8string(), &e));
        auto scanned = hub::scan_library({roms.u8string()}, nullptr);
        CHECK(scanned.size() == 6);
        bool saw_wad = false;
        for (const auto& sk : hub::scan_skipped_archives()) {
            if (sk.path.find("Channel.wad") != std::string::npos && sk.reason.find(".wad") != std::string::npos) saw_wad = true;
        }
        CHECK(saw_wad);
    }

    hub::library_set_data_dir("");
}

static void test_saves_and_gametdb() {
    CHECK(hub::wii_title_id_lo("RMGE01") == "524d4745");
    CHECK(hub::wii_title_id_lo("rsbe01") == "52534245");
    CHECK(hub::wii_title_id_lo("AB").empty());
    CHECK(hub::wii_title_id_lo("R!GE01").empty());
    CHECK(hub::wii_save_rel("RMGE01") == "title/00010000/524d4745/data");
    CHECK(hub::wii_save_rel("").empty());

    CHECK(gametdb::db_name("wii") == "wii");
    CHECK(gametdb::has_fullcover("wii"));
    CHECK(gametdb::id_from_serial("wii", "rmge01") == "RMGE01");
    CHECK(gametdb::db_url("wii") == "https://www.gametdb.com/wiitdb.zip");
    auto urls = gametdb::image_urls("wii", "RMGE01", gametdb::Img::CoverFull, "US");
    CHECK(!urls.empty() && urls[0].find("art.gametdb.com/wii/coverfullHQ/US/RMGE01.png") != std::string::npos);

    const std::string xml =
        "<datafile>"
        "<game name=\"Super Smash Bros. Melee\"><id>GALE01</id><type>GameCube</type><region>NTSC-U</region><locale lang=\"EN\"><title>Super Smash Bros. Melee</title></locale></game>"
        "<game name=\"Super Mario Galaxy\"><id>RMGE01</id><type></type><region>NTSC-U</region><locale lang=\"EN\"><title>Super Mario Galaxy</title></locale></game>"
        "</datafile>";
    auto gc_only = gametdb::parse_xml(xml, "GameCube");
    auto wii_only = gametdb::parse_xml(xml, "!GameCube");
    CHECK(gc_only.size() == 1 && gc_only[0].id == "GALE01");
    CHECK(wii_only.size() == 1 && wii_only[0].id == "RMGE01");
}

static void test_dolphin_wii(const fs::path& dir) {
    CHECK(hubemu::kind_for(hub::System::Wii) == hubemu::Kind::Dolphin);

    auto mk = [](const char* serial) { hub::GameEntry e; e.system = hub::System::Wii; e.serial = serial; return e; };
    CHECK(hubemu::wii_prefers_controller(mk("RMCE01")) == hubemu::WiiCtrl::Classic);
    CHECK(hubemu::wii_prefers_controller(mk("RSBE01")) == hubemu::WiiCtrl::Classic);
    CHECK(hubemu::wii_prefers_controller(mk("SX4E01")) == hubemu::WiiCtrl::Classic);
    CHECK(hubemu::wii_prefers_controller(mk("SMNE01")) == hubemu::WiiCtrl::Sideways);
    CHECK(hubemu::wii_prefers_controller(mk("SF8E01")) == hubemu::WiiCtrl::Sideways);
    CHECK(hubemu::wii_prefers_controller(mk("RMGE01")) == hubemu::WiiCtrl::Nunchuk);
    CHECK(hubemu::wii_prefers_controller(mk("RZDE01")) == hubemu::WiiCtrl::Nunchuk);
    CHECK(hubemu::wii_prefers_controller(mk("")) == hubemu::WiiCtrl::Nunchuk);

    CHECK(hubemu::wii_controller_for(mk("RMCE01"), {{"wii.controller", "auto"}}) == hubemu::WiiCtrl::Classic);
    CHECK(hubemu::wii_controller_for(mk("RMCE01"), {{"wii.controller", "nunchuk"}}) == hubemu::WiiCtrl::Nunchuk);
    CHECK(hubemu::wii_controller_for(mk("RMGE01"), {{"wii.controller", "sideways"}}) == hubemu::WiiCtrl::Sideways);
    CHECK(hubemu::wii_controller_for(mk("RMGE01"), {{"wii.controller", "classic"}}) == hubemu::WiiCtrl::Classic);
    CHECK(hubemu::wii_controller_for(mk("RMGE01"), {{"wii.controller", "gc"}}) == hubemu::WiiCtrl::GameCube);
    for (hubemu::WiiCtrl m : {hubemu::WiiCtrl::Nunchuk, hubemu::WiiCtrl::Sideways, hubemu::WiiCtrl::Classic, hubemu::WiiCtrl::GameCube})
        CHECK(!hubemu::wii_controller_hint(m, mk("RMGE01")).empty());

    // WiimoteNew.ini generation across all 4 modes + SDL device
    hubemu::DolphinPads pads;
    pads.xinput[0] = true;
    const hubctl::Profile wprof = hubctl::default_profile("wii");
    {
        std::string ini = hubemu::dolphin_wiimote_ini("", pads, wprof, hubemu::WiiCtrl::GameCube);
        CHECK(hubui::ini_get(ini, "Wiimote1", "Source") == "0");
        CHECK(hubui::ini_get(ini, "Wiimote2", "Source") == "0");
    }
    {
        std::string ini = hubemu::dolphin_wiimote_ini("", pads, wprof, hubemu::WiiCtrl::Nunchuk);
        CHECK(hubui::ini_get(ini, "Wiimote1", "Source") == "1");
        CHECK(hubui::ini_get(ini, "Wiimote2", "Source") == "0");
        CHECK(hubui::ini_get(ini, "Wiimote1", "Extension") == "Nunchuk");
        CHECK(hubui::ini_get(ini, "Wiimote1", "Options/Sideways Wiimote") == "False");
        CHECK(hubui::ini_get(ini, "Wiimote1", "IR/Auto Hide") == "True");
        CHECK(!hubui::ini_get(ini, "Wiimote1", "Nunchuk/Buttons/Z").empty());
        CHECK(!hubui::ini_get(ini, "Wiimote1", "Shake/X").empty());
    }
    {
        std::string ini = hubemu::dolphin_wiimote_ini("", pads, wprof, hubemu::WiiCtrl::Sideways);
        CHECK(hubui::ini_get(ini, "Wiimote1", "Options/Sideways Wiimote") == "True");
        CHECK(hubui::ini_get(ini, "Wiimote1", "Extension") == "None");
        CHECK(!hubui::ini_get(ini, "Wiimote1", "Buttons/2").empty());
    }
    {
        std::string ini = hubemu::dolphin_wiimote_ini("", pads, wprof, hubemu::WiiCtrl::Classic);
        CHECK(hubui::ini_get(ini, "Wiimote1", "Extension") == "Classic");
        CHECK(!hubui::ini_get(ini, "Wiimote1", "Classic/Buttons/A").empty());
        CHECK(!hubui::ini_get(ini, "Wiimote1", "Classic/Left Stick/Up").empty());
    }
    {
        hubemu::DolphinPads sp;
        sp.dev[0] = "SDL/0/DualSense";
        std::string ini = hubemu::dolphin_wiimote_ini("", sp, wprof, hubemu::WiiCtrl::Nunchuk);
        CHECK(hubui::ini_get(ini, "Wiimote1", "Device") == "SDL/0/DualSense");
        CHECK(hubui::ini_get(ini, "Wiimote1", "Buttons/A").find("Button S") != std::string::npos);
    }

    // Launch args & GFX settings
    {
        std::string a16 = hubemu::dolphin_wii_args("/games/Galaxy.rvz", true, true, 80);
        CHECK(a16.find("Dolphin.Display.Fullscreen=True") != std::string::npos);
        CHECK(a16.find("SYSCONF.IPL.AR=1") != std::string::npos);
        CHECK(a16.find("Dolphin.DSP.Volume=80") != std::string::npos);
        std::string a4 = hubemu::dolphin_wii_args("/games/Galaxy.rvz", false, false, -1);
        CHECK(a4.find("Dolphin.Display.Fullscreen=False") != std::string::npos);
        CHECK(a4.find("SYSCONF.IPL.AR=0") != std::string::npos);
        CHECK(a4.find("DSP.Volume") == std::string::npos);

        std::string gw = hubemu::dolphin_gfx_apply("", {{"wii.res", "3"}, {"gc.widescreen", "true"}}, true);
        CHECK(hubui::ini_get(gw, "Settings", "InternalResolution") == "3");
        CHECK(hubui::ini_get(gw, "Settings", "wideScreenHack") == "False");
        std::string gg = hubemu::dolphin_gfx_apply("", {{"gc.res", "4"}, {"gc.widescreen", "true"}}, false);
        CHECK(hubui::ini_get(gg, "Settings", "InternalResolution") == "4");
        CHECK(hubui::ini_get(gg, "Settings", "wideScreenHack") == "True");
    }

    // prepare_dolphin_wii: Classic disables SIDevice0, GameCube enables it
    {
        fs::path inst = dir / "dolphin_inst";
        fs::create_directories(inst);
        const hubctl::Profile gprof = hubctl::default_profile("gc");
        hubemu::prepare_dolphin_wii(inst.u8string(), pads, wprof, gprof, hubemu::WiiCtrl::Classic);
        std::string wm = read_text(inst / "User" / "Config" / "WiimoteNew.ini");
        std::string di = read_text(inst / "User" / "Config" / "Dolphin.ini");
        CHECK(hubui::ini_get(wm, "Wiimote1", "Extension") == "Classic");
        CHECK(hubui::ini_get(di, "Core", "WiiSDCard") == "True");
        CHECK(hubui::ini_get(di, "Core", "SIDevice0") == "0");

        hubemu::prepare_dolphin_wii(inst.u8string(), pads, wprof, gprof, hubemu::WiiCtrl::GameCube);
        wm = read_text(inst / "User" / "Config" / "WiimoteNew.ini");
        di = read_text(inst / "User" / "Config" / "Dolphin.ini");
        CHECK(hubui::ini_get(wm, "Wiimote1", "Source") == "0");
        CHECK(hubui::ini_get(di, "Core", "SIDevice0") == "6");
    }

    // Wii NAND save session round-trip
    {
        fs::path inst = dir / "dolphin_saves";
        fs::path vault = dir / "vault";
        fs::path battery = vault / "wii" / "wii-rmge01-0" / "battery";
        fs::create_directories(inst);
        fs::create_directories(battery);
        hubemu::Install ins;
        ins.dir = inst.u8string();
        ins.exe = (inst / "Dolphin").u8string();
        ins.managed = true;

        hub::GameEntry g;
        g.system = hub::System::Wii;
        g.serial = "RMGE01";
        g.key = "wii:rmge01-0";

        fs::path nand_file = inst / "User" / "Wii" / "title" / "00010000" / "524d4745" / "data" / "GameData.bin";
        write_text(nand_file, "GALAXY-SAVE-1");
        hubemu::SaveSession s = hubemu::begin_session(g, ins, battery.u8string(), vault.u8string());
        CHECK(s.active && s.rels.size() == 1 && s.rels[0] == "title/00010000/524d4745/data" && s.vault_rels.size() == 1 && s.vault_rels[0] == "data");
        hubemu::end_session(s);
        CHECK(read_text(battery / "data" / "GameData.bin") == "GALAXY-SAVE-1");

        // Fresh PC: wipe User/Wii and verify begin_session restores from vault
        fs::remove_all(inst / "User" / "Wii");
        s = hubemu::begin_session(g, ins, battery.u8string(), vault.u8string());
        CHECK(s.active && read_text(nand_file) == "GALAXY-SAVE-1");
        hubemu::end_session(s);
    }
}

int main() {
    std::error_code ec;
    fs::path dir = fs::temp_directory_path(ec) / ("hub_wii_test_" + std::to_string(plat::current_pid()));
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);

    test_identity_and_ui();
    test_disc_formats(dir / "disc");
    test_saves_and_gametdb();
    test_dolphin_wii(dir / "emu");

    fs::remove_all(dir, ec);
    if (g_fail == 0) {
        std::printf("hub_wii_test: all checks passed\n");
        return 0;
    }
    std::printf("hub_wii_test: %d check(s) failed\n", g_fail);
    return 1;
}
