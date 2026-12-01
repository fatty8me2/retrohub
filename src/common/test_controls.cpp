/* Controller profile tests (no SDL, no windows): the built-in defaults must behave bit-for-bit like the old hardcoded
 * mappings (n64run local_input, retrorun pad_mask), plus storage, ordering and expression parsing. The emulator-config
 * equivalence (Dolphin/Azahar/Cemu) lives in hub_emu_test next to the generators. */
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <sstream>

#include "controls.h"
#include "exit_combo.h"
#include "dsview.h"
#include "pad_map.h"
#include "retro_pad.h"
#include "live_profile.h"

static int g_fail = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

using hubctl::PadState;

/* ---- the old code, copied verbatim (SDL calls replaced by PadState reads) ---- */
namespace legacy {
using namespace n64run;
enum { A_, B_, X_, Y_, BACK_, GUIDE_, START_, LS_, RS_, LSH_, RSH_, DU_, DD_, DL_, DR_ };
static void analog(int rx, int ry, int* ox, int* oy) {
    const float kDead = 0.08f;
    float x = std::max(-1.0f, std::min(1.0f, rx / 32767.0f));
    float y = std::max(-1.0f, std::min(1.0f, ry / 32767.0f));
    float mag = std::sqrt(x * x + y * y);
    if (mag <= kDead) { *ox = *oy = 0; return; }
    float scaled = std::min(1.0f, (mag - kDead) / (1.0f - kDead));
    float k = scaled / mag;
    *ox = (int)std::lround(x * k * 80.0f);
    *oy = (int)std::lround(-y * k * 80.0f);
    *ox = std::max(-80, std::min(80, *ox));
    *oy = std::max(-80, std::min(80, *oy));
}
static uint32_t n64(const PadState& s) {
    uint32_t v = 0;
    auto B = [&](int b) { return s.b[b]; };
    auto A = [&](int a) { return s.a[a]; };
    if (B(A_)) v |= BTN_A;
    if (B(X_) || B(B_) || B(Y_)) v |= BTN_B;
    if (B(START_)) v |= BTN_START;
    if (A(4) > 16000) v |= BTN_Z;
    if (B(LSH_)) v |= BTN_L;
    if (B(RSH_) || A(5) > 16000) v |= BTN_R;
    if (B(DU_)) v |= BTN_U_DPAD;
    if (B(DD_)) v |= BTN_D_DPAD;
    if (B(DL_)) v |= BTN_L_DPAD;
    if (B(DR_)) v |= BTN_R_DPAD;
    int rx = A(2), ry = A(3);
    if (rx > 16384) v |= BTN_C_RIGHT;
    if (rx < -16384) v |= BTN_C_LEFT;
    if (ry > 16384) v |= BTN_C_DOWN;
    if (ry < -16384) v |= BTN_C_UP;
    int ox, oy;
    analog(A(0), A(1), &ox, &oy);
    return v | pack_stick(ox, oy);
}
static uint32_t retro(const PadState& s) {
    uint32_t m = 0;
    auto b = [&](int sb, int id) { if (s.b[sb]) m |= 1u << id; };
    b(A_, RETRO_DEVICE_ID_JOYPAD_B);
    b(B_, RETRO_DEVICE_ID_JOYPAD_A);
    b(X_, RETRO_DEVICE_ID_JOYPAD_Y);
    b(Y_, RETRO_DEVICE_ID_JOYPAD_X);
    b(LSH_, RETRO_DEVICE_ID_JOYPAD_L);
    b(RSH_, RETRO_DEVICE_ID_JOYPAD_R);
    b(START_, RETRO_DEVICE_ID_JOYPAD_START);
    b(BACK_, RETRO_DEVICE_ID_JOYPAD_SELECT);
    b(LS_, RETRO_DEVICE_ID_JOYPAD_L3);
    b(RS_, RETRO_DEVICE_ID_JOYPAD_R3);
    b(DU_, RETRO_DEVICE_ID_JOYPAD_UP);
    b(DD_, RETRO_DEVICE_ID_JOYPAD_DOWN);
    b(DL_, RETRO_DEVICE_ID_JOYPAD_LEFT);
    b(DR_, RETRO_DEVICE_ID_JOYPAD_RIGHT);
    int lx = s.a[0], ly = s.a[1];
    const int dz = 16000;
    if (lx < -dz) m |= 1u << RETRO_DEVICE_ID_JOYPAD_LEFT;
    if (lx > dz) m |= 1u << RETRO_DEVICE_ID_JOYPAD_RIGHT;
    if (ly < -dz) m |= 1u << RETRO_DEVICE_ID_JOYPAD_UP;
    if (ly > dz) m |= 1u << RETRO_DEVICE_ID_JOYPAD_DOWN;
    if (s.a[4] > 16000) m |= 1u << RETRO_DEVICE_ID_JOYPAD_L2;
    if (s.a[5] > 16000) m |= 1u << RETRO_DEVICE_ID_JOYPAD_R2;
    return m;
}
}  // namespace legacy

static PadState random_state(std::mt19937& rng) {
    static const int edge[] = {0, 1, -1, 2000, 2621, 2622, 15999, 16000, 16001, 16383, 16384, 16385, -15999, -16000, -16001,
                               -16384, -16385, 32767, -32768, 8000, -8000, 30000, -30000};
    PadState s;
    for (int i = 0; i < hubctl::kNumButtons; i++) s.b[i] = (rng() % 4) == 0;
    for (int i = 0; i < hubctl::kNumAxes; i++) {
        unsigned r = rng() % 3;
        int v = r == 0 ? edge[rng() % (sizeof edge / sizeof *edge)] : (int)(rng() % 65536) - 32768;
        if (i >= 4 && v < 0 && r != 0) v = -v / 2;   // triggers are 0..32767 on real pads
        s.a[i] = v;
    }
    return s;
}

static void test_defaults_equal_legacy() {
    n64run::PadMap n(hubctl::default_profile("n64"));
    retrorun::RetroPad r(hubctl::default_profile("retro"));
    std::mt19937 rng(64);
    long checked = 0;
    for (int i = 0; i < 300000; i++) {
        PadState s = random_state(rng);
        if (n.word(s) != legacy::n64(s)) { CHECK(false && "n64 default != legacy"); std::printf("  state %d\n", i); break; }
        if (r.mask(s) != legacy::retro(s)) { CHECK(false && "retro default != legacy"); std::printf("  state %d\n", i); break; }
        checked++;
    }
    /* exhaustive sweep of one axis pair across the whole range (the stick maths) */
    for (int x = -32768; x <= 32767; x += 97)
        for (int y = -32768; y <= 32767; y += 389) {
            PadState s;
            s.a[0] = x; s.a[1] = y; s.a[2] = y; s.a[3] = x;
            CHECK(n.word(s) == legacy::n64(s));
            CHECK(r.mask(s) == legacy::retro(s));
        }
    std::printf("defaults vs legacy: %ld random states + sweep\n", checked);
}

static void test_custom_profile() {
    hubctl::Store st;
    std::string err;
    CHECK(hubctl::set_mapping(st, "n64", "", "z", "rightshoulder", &err));
    CHECK(!hubctl::set_mapping(st, "n64", "", "z", "nosuchbutton", &err) && !err.empty());
    CHECK(!hubctl::set_mapping(st, "n64", "", "nosuch", "a"));
    CHECK(hubctl::set_analog(st, "n64", "", "stick", 0.2, 0.5));
    hubctl::Profile p = hubctl::resolve(st, "n64");
    CHECK(p.name == "n64-custom");
    n64run::PadMap m(p);
    PadState s;
    s.b[10] = true;   // right shoulder
    CHECK((m.word(s) & n64run::BTN_Z) && (m.word(s) & n64run::BTN_R));
    s = PadState();
    s.a[0] = 32767;   // full right, sensitivity 0.5 => 40
    CHECK(((m.word(s) >> 16) & 0xFF) == 40);
    s.a[0] = 3000;    // inside the 0.2 deadzone
    CHECK((m.word(s) >> 16) == 0);
    /* other systems and the built-in default are untouched */
    CHECK(hubctl::resolve(st, "retro").name == "default-retro");
    CHECK(hubctl::default_profile("n64").buttons["z"] == "lefttrigger@16000");
    /* per-game override beats the system default; reset goes back */
    CHECK(hubctl::set_mapping(st, "n64", "smash64", "a", "b"));
    CHECK(hubctl::resolve(st, "n64", "smash64").buttons["a"] == "b");
    CHECK(hubctl::resolve(st, "n64", "other").buttons["a"] == "a");
    CHECK(hubctl::resolve(st, "n64", "smash64").buttons["z"] == "rightshoulder");   // override started from the system profile
    hubctl::reset(st, "n64", "smash64");
    CHECK(hubctl::resolve(st, "n64", "smash64").buttons["a"] == "a");
    hubctl::reset(st, "n64");
    CHECK(hubctl::resolve(st, "n64").same_mapping(hubctl::default_profile("n64")));
}

static void test_expr() {
    std::vector<hubctl::Term> t;
    CHECK(hubctl::parse_expr("a", 16384, &t) && t.size() == 1 && !t[0].axis && t[0].idx == 0);
    CHECK(hubctl::parse_expr("x | leftx-@9000 |righttrigger", 16384, &t) && t.size() == 3);
    CHECK(t[1].axis && t[1].sign == -1 && t[1].threshold == 9000 && t[2].threshold == 16384 && t[2].sign == 0);
    CHECK(!hubctl::valid_expr("") && !hubctl::valid_expr("a|") && !hubctl::valid_expr("zz") && !hubctl::valid_expr("a@5")
          && !hubctl::valid_expr("leftx-@0") && !hubctl::valid_expr("start+"));
    CHECK(hubctl::term_name(t[1]) == "leftx-");
    /* every default expression is valid and every control of every system has one */
    for (auto& sys : hubctl::systems()) {
        hubctl::Profile p = hubctl::default_profile(sys);
        for (auto& c : hubctl::controls_for(sys)) {
            if (c.analog) CHECK(p.analogs.count(c.name));
            else { CHECK(p.buttons.count(c.name)); CHECK(hubctl::valid_expr(p.buttons[c.name])); }
        }
    }
}

static void test_ports() {
    std::vector<std::string> pads = {"guidA#1", "guidB#7", "guidA#2", "guidC"};
    CHECK((hubctl::order_pads({}, pads) == std::vector<int>{0, 1, 2, 3}));
    CHECK((hubctl::order_pads({"guidC"}, pads) == std::vector<int>{3, 0, 1, 2}));
    CHECK((hubctl::order_pads({"guidA#2", "guidB#7"}, pads) == std::vector<int>{2, 1, 0, 3}));
    CHECK((hubctl::order_pads({"guidB"}, pads) == std::vector<int>{1, 0, 2, 3}));            // guid only
    CHECK((hubctl::order_pads({"guidA", "guidA"}, pads) == std::vector<int>{0, 2, 1, 3}));   // two identical pads, listed twice
    CHECK((hubctl::order_pads({"gone", "guidC"}, pads) == std::vector<int>{3, 0, 1, 2}));    // unplugged pad ignored
}

static void test_storage() {
    namespace fs = std::filesystem;
    fs::path d = fs::temp_directory_path() / "hubcontrols_test";
    fs::remove_all(d);
    std::string ud = (d / "userdata").string(), vault = (d / "vault").string() + "/";
    hubctl::Store st;
    hubctl::set_mapping(st, "gc", "", "z", "leftshoulder");
    hubctl::set_mapping(st, "retro", "gba1", "a", "x|y");
    hubctl::set_analog(st, "3ds", "", "circle_pad", 0.25, 1.5);
    hubctl::set_port_order(st, {"030000005e040000", "guid#9"});
    st.stamp = 100;
    CHECK(hubctl::save_store(st, ud, vault));
    CHECK(fs::exists(d / "userdata" / "controls.json") && fs::exists(d / "vault" / "controls.json"));
    hubctl::Store b;
    CHECK(hubctl::load_store(ud, vault, &b));
    CHECK(b.stamp == 100 && b.port_order == st.port_order && b.system_default == st.system_default && b.game_override == st.game_override);
    CHECK(hubctl::resolve(b, "gc").buttons["z"] == "leftshoulder");
    CHECK(hubctl::resolve(b, "retro", "gba1").buttons["a"] == "x|y");
    CHECK(hubctl::resolve(b, "3ds").analogs["circle_pad"].deadzone == 0.25 && hubctl::resolve(b, "3ds").analogs["circle_pad"].sensitivity == 1.5);
    CHECK(hubctl::mapping_hash(hubctl::resolve(b, "gc")) == hubctl::mapping_hash(hubctl::resolve(st, "gc")));
    CHECK(hubctl::resolve(b, "gc").port_order == st.port_order);
    /* the newer copy wins (a second PC edited the vault copy) */
    hubctl::Store newer = b;
    hubctl::set_mapping(newer, "gc", "", "z", "rightshoulder");
    newer.stamp = 200;
    hubctl::save_store(newer, "", vault);
    hubctl::Store c;
    CHECK(hubctl::load_store(ud, vault, &c) && c.stamp == 200 && hubctl::resolve(c, "gc").buttons["z"] == "rightshoulder");
    /* nothing stored / garbage -> defaults, no crash */
    hubctl::Store e;
    CHECK(!hubctl::load_store((d / "nothing").string(), "", &e) && e.profiles.empty());
    { std::ofstream f(d / "userdata" / "controls.json", std::ios::trunc); f << "{not json"; }
    CHECK(!hubctl::load_store(ud, "", &e));
    CHECK(!hubctl::from_json("{\"profiles\":{\"x\":{\"system\":\"nope\"}}}", &e) || e.profiles.empty());
    /* resolved profile file for the runners */
    hubctl::Profile p = hubctl::resolve(c, "n64");
    p.port_order = {"g1"};
    std::string pf = (d / "n64.json").string();
    CHECK(hubctl::write_profile_file(pf, p));
    hubctl::Profile q;
    CHECK(hubctl::read_profile_file(pf, &q) && q.same_mapping(p) && q.port_order == p.port_order && q.system == "n64");
    /* a profile file with a bad expression keeps the default for that control */
    CHECK(hubctl::profile_from_json("{\"profile\":{\"system\":\"n64\",\"buttons\":{\"a\":\"bogus\",\"b\":\"y\"}}}", &q));
    CHECK(q.buttons["a"] == "a" && q.buttons["b"] == "y");
    fs::remove_all(d);
}

static void test_describe() {
    CHECK(hubctl::describe_expr("a") == "A");
    CHECK(hubctl::describe_expr("x|b|y") == "X / B / Y");
    CHECK(hubctl::describe_expr("leftx-@9000") == "Left stick left");
    CHECK(hubctl::describe_expr("righty-") == "Right stick up");
    CHECK(hubctl::describe_expr("lefty+") == "Left stick down");
    CHECK(hubctl::describe_expr("lefttrigger@16000") == "LT");
    CHECK(hubctl::describe_expr("rightshoulder|righttrigger") == "RB / RT");
    CHECK(hubctl::describe_expr("dpup") == "D-pad up");
    CHECK(hubctl::describe_expr("bogus") == "Unbound");
    CHECK(hubctl::describe_expr("") == "Unbound");
    /* every default binding of every system has a readable name */
    for (auto& sys : hubctl::systems())
        for (auto& kv : hubctl::default_profile(sys).buttons) CHECK(hubctl::describe_expr(kv.second) != "Unbound" && hubctl::describe_expr(kv.second) != "?");
}

/* Controls page flows: per-game override, reset, port order survive a store round trip. */
static void test_page_flows() {
    hubctl::Store s;
    CHECK(hubctl::set_mapping(s, "n64", "", "a", "b"));
    CHECK(hubctl::resolve(s, "n64").buttons["a"] == "b");
    CHECK(hubctl::set_mapping(s, "n64", "gameX", "a", "y"));      // per-game copy starts from the system profile
    CHECK(hubctl::resolve(s, "n64", "gameX").buttons["a"] == "y");
    CHECK(hubctl::resolve(s, "n64", "gameX").buttons["start"] == "start");
    CHECK(hubctl::resolve(s, "n64", "other").buttons["a"] == "b");  // others keep the system profile
    hubctl::reset(s, "n64", "gameX");
    CHECK(hubctl::resolve(s, "n64", "gameX").buttons["a"] == "b");
    hubctl::reset(s, "n64");
    CHECK(hubctl::resolve(s, "n64").buttons["a"] == "a");
    hubctl::set_port_order(s, {"guidB", "guidA"});
    hubctl::Store t;
    CHECK(hubctl::from_json(hubctl::to_json(s), &t));
    CHECK(t.port_order.size() == 2 && t.port_order[0] == "guidB");
    /* profile file handed to a runner carries the mapping but the synced input format is unchanged: only the stick/buttons
     * that feed the same PadState -> button bits; the mapping hash differs only when a binding changed */
    hubctl::Store u;
    CHECK(hubctl::mapping_hash(hubctl::resolve(u, "n64")) == hubctl::mapping_hash(hubctl::default_profile("n64")));
    hubctl::set_analog(u, "n64", "", "stick", 0.2, 1.5);
    CHECK(hubctl::mapping_hash(hubctl::resolve(u, "n64")) != hubctl::mapping_hash(hubctl::default_profile("n64")));
}

/* ---- keyboard pad, rumble, sensitivity: defaults reproduce the old fixed keyboard maps ---- */
static void test_keyboard() {
    using namespace n64run;
    uint8_t k[hubctl::kKeyStateSize];
    auto press = [&](const char* name) { std::memset(k, 0, sizeof k); k[hubctl::key_code(name)] = 1; };
    hubctl::Profile n = hubctl::default_profile("n64");
    hubctl::KeyMapper km(n);
    auto dn = [&](const char* c) { return km.down(km.id(c), k); };
    /* the old local_input.cpp table (SDL scancodes: X=27 C=6 Z=29 RETURN=40 A=4 S=22 I=12 J=13 K=14 L=15 T=23 F=9 G=10 H=11) */
    struct { const char* key; int sc; const char* ctl; } old[] = {
        {"x", 27, "a"}, {"c", 6, "b"}, {"z", 29, "z"}, {"return", 40, "start"}, {"a", 4, "l"}, {"s", 22, "r"}, {"i", 12, "c_up"},
        {"j", 13, "c_left"}, {"k", 14, "c_down"}, {"l", 15, "c_right"}, {"t", 23, "dpad_up"}, {"f", 9, "dpad_left"}, {"g", 10, "dpad_down"},
        {"h", 11, "dpad_right"}, {"up", 82, "stick_up"}, {"down", 81, "stick_down"}, {"left", 80, "stick_left"}, {"right", 79, "stick_right"}};
    for (auto& o : old) { CHECK(hubctl::key_code(o.key) == o.sc); press(o.key); CHECK(dn(o.ctl)); CHECK(!dn(o.ctl[0] == 'a' ? "b" : "a")); }
    /* retro: old kbd_mask (arrows, Z=B X=A A=Y S=X Q=L W=R Enter/KP_Enter=Start RShift=Select) */
    hubctl::Profile r = hubctl::default_profile("retro");
    retrorun::RetroPad rp(r);
    auto m = [&](const char* name) { press(name); return rp.key_mask(k); };
    CHECK(m("z") == 1u << RETRO_DEVICE_ID_JOYPAD_B && m("x") == 1u << RETRO_DEVICE_ID_JOYPAD_A && m("a") == 1u << RETRO_DEVICE_ID_JOYPAD_Y);
    CHECK(m("s") == 1u << RETRO_DEVICE_ID_JOYPAD_X && m("q") == 1u << RETRO_DEVICE_ID_JOYPAD_L && m("w") == 1u << RETRO_DEVICE_ID_JOYPAD_R);
    CHECK(m("return") == 1u << RETRO_DEVICE_ID_JOYPAD_START && m("kp_enter") == 1u << RETRO_DEVICE_ID_JOYPAD_START);
    CHECK(m("rshift") == 1u << RETRO_DEVICE_ID_JOYPAD_SELECT && m("up") == 1u << RETRO_DEVICE_ID_JOYPAD_UP);
    /* Defaults: hash unchanged by the new fields; remaps and rumble change it and survive JSON */
    hubctl::Store s;
    CHECK(hubctl::mapping_hash(hubctl::resolve(s, "n64")) == hubctl::mapping_hash(n));
    CHECK(hubctl::set_key(s, "n64", "", "a", "space|x"));
    CHECK(!hubctl::set_key(s, "n64", "", "a", "nokey") && !hubctl::set_key(s, "n64", "", "bogus", "x") && !hubctl::set_key(s, "3ds", "", "a", "x"));
    CHECK(hubctl::mapping_hash(hubctl::resolve(s, "n64")) != hubctl::mapping_hash(n));
    hubctl::Store t;
    CHECK(hubctl::from_json(hubctl::to_json(s), &t));
    CHECK(hubctl::resolve(t, "n64").keys["a"] == "space|x");
    hubctl::KeyMapper k2(hubctl::resolve(t, "n64"));
    press("space");
    CHECK(k2.down(k2.id("a"), k) && !km.down(km.id("a"), k));
    CHECK(hubctl::describe_keys("space|return") == "Space / Enter" && hubctl::describe_keys("zz") == "Unbound");
    CHECK(hubctl::has_keyboard("n64") && hubctl::has_keyboard("gc") && hubctl::has_keyboard("retro") && !hubctl::has_keyboard("3ds") && !hubctl::has_keyboard("wiiu"));
    for (auto& kv : hubctl::default_profile("retro").keys) { bool f = false; for (auto& c : hubctl::key_controls_for("retro")) f |= c.name == kv.first; CHECK(f); }
    CHECK(hubctl::set_key(s, "retro", "", "l2", "e"));   // controls without a default key can be bound too, and survive JSON
    hubctl::Store s2;
    CHECK(hubctl::from_json(hubctl::to_json(s), &s2) && hubctl::resolve(s2, "retro").keys["l2"] == "e");
    /* rumble: n64 only, per game, default off, hash-neutral until on */
    hubctl::Store u;
    CHECK(!hubctl::resolve(u, "n64", "g1").rumble);
    CHECK(hubctl::set_rumble(u, "n64", "g1", true) && hubctl::resolve(u, "n64", "g1").rumble && !hubctl::resolve(u, "n64").rumble);
    CHECK(!hubctl::set_rumble(u, "gc", "", true));
    CHECK(hubctl::mapping_hash(hubctl::resolve(u, "n64", "g1")) != hubctl::mapping_hash(n));
    hubctl::Store v;
    CHECK(hubctl::from_json(hubctl::to_json(u), &v) && hubctl::resolve(v, "n64", "g1").rumble);
    hubctl::Profile pf;
    CHECK(hubctl::profile_from_json(hubctl::profile_to_json(hubctl::resolve(u, "n64", "g1")), &pf) && pf.rumble);
    /* sensitivity scales the n64 stick (the only analog consumer inside RetroHub's runners) */
    hubctl::Profile hot = n;
    hot.analogs["stick"].sensitivity = 0.5;
    hubctl::PadState ps;
    ps.a[0] = 32767;
    CHECK(((PadMap(n).word(ps) >> 16) & 0xFF) != 0 || (PadMap(n).word(ps) & 0xFF) != 0);
    CHECK(PadMap(hot).word(ps) != PadMap(n).word(ps));
}

/* "Assign players" state machine, fed with fake pad presses (no SDL). */
static void test_port_assign() {
    hubctl::PortAssign pa;
    CHECK(!pa.active() && pa.finished());
    pa.start(0.0);
    CHECK(pa.active() && pa.next_port() == 1);
    CHECK(!pa.press("", 1.0));                       // empty key ignored
    CHECK(pa.press("padB", 1.0) && pa.next_port() == 2);
    CHECK(!pa.press("padB", 2.0));                   // same pad again: no second port
    CHECK(pa.press("padA", 3.0) && pa.next_port() == 3);
    CHECK(pa.assigned().size() == 2 && pa.assigned()[0] == "padB" && pa.assigned()[1] == "padA");
    /* order: assigned first, the rest in their original order */
    std::vector<std::string> all = {"padA", "padC", "padB", "padD"};
    std::vector<std::string> o = pa.order(all);
    CHECK(o.size() == 4 && o[0] == "padB" && o[1] == "padA" && o[2] == "padC" && o[3] == "padD");
    /* timeout: 30 s without a press */
    CHECK(!pa.timed_out(10.0, 30.0));
    CHECK(pa.timed_out(33.0, 30.0));                 // last press at t=3
    CHECK(pa.press("padC", 33.0) && !pa.timed_out(40.0, 30.0));
    CHECK(pa.press("padD", 34.0) && pa.finished() && !pa.active());   // 4 ports: ends by itself
    CHECK(!pa.press("padE", 35.0) && pa.assigned().size() == 4);
    /* Esc / Done keeps what was assigned */
    pa.start(50.0);
    CHECK(pa.press("padD", 51.0) && pa.assigned().size() == 1);
    pa.end();
    CHECK(!pa.active() && pa.finished() && pa.assigned().size() == 1 && pa.assigned()[0] == "padD");
    CHECK(!pa.press("padA", 52.0));                  // not accepting presses after end
    /* restart clears the previous assignment */
    pa.start(60.0);
    CHECK(pa.assigned().empty() && pa.next_port() == 1);
    /* the stored order is applied by order_pads as before */
    CHECK(hubctl::order_pads({"padB"}, {"padA", "padB"})[0] == 1);
}

static void test_pad_sync_and_unique() {
    hubctl::PortAssign pa;
    pa.start(0);
    pa.press("A", 1); pa.press("B", 2); pa.press("C", 3);
    pa.sync({"A", "C", "D"});                         // B was unplugged
    CHECK(pa.assigned().size() == 2 && pa.assigned()[0] == "A" && pa.assigned()[1] == "C" && pa.next_port() == 3);
    CHECK(pa.press("D", 4) && pa.assigned().size() == 3);
    std::vector<std::string> u = hubctl::uniquify_keys({"g1", "g2", "g1", "g1#7", "g1"});
    CHECK(u[0] == "g1" && u[1] == "g2" && u[2] == "g1#dup2" && u[3] == "g1#7" && u[4] == "g1#dup3");
    std::set<std::string> s(u.begin(), u.end());
    CHECK(s.size() == u.size());
    CHECK(hubctl::uniquify_keys({"x"})[0] == "x");    // single pad keeps its stored key
    CHECK(hubctl::order_pads({"g1#dup2"}, {"g1", "g1#dup2"})[0] == 1);
}

static void test_exit_combo_and_cursor() {
    hubctl::ExitCombo c;
    CHECK(!c.update(true, 0));
    CHECK(!c.update(true, 999));
    CHECK(c.update(true, 1000));
    CHECK(!c.update(true, 5000));          // fires once per hold
    CHECK(!c.update(false, 5100));
    CHECK(!c.update(true, 6000));          // released: restarts
    CHECK(!c.update(false, 6500));         // released early: no fire
    CHECK(!c.update(true, 7000));
    CHECK(c.update(true, 8000));
    CHECK(c.progress(8000) == 1.f && c.progress(7500) == 0.5f);
    PadState s;
    CHECK(!hubctl::exit_combo_down(s));
    s.b[hubctl::kBtnBack] = true;
    CHECK(!hubctl::exit_combo_down(s));
    s.b[hubctl::kBtnStart] = true;
    CHECK(hubctl::exit_combo_down(s));
    { hubctl::PadState b; b.b[hubctl::kBtnBack] = true; b.a[hubctl::kAxisRT] = 30000;
      CHECK(hubctl::boost_combo_down(b) && !hubctl::exit_combo_down(b));
      b.b[hubctl::kBtnStart] = true; CHECK(!hubctl::boost_combo_down(b) && hubctl::exit_combo_down(b));
      b.b[hubctl::kBtnStart] = false; b.b[hubctl::kBtnYButton] = true; CHECK(!hubctl::boost_combo_down(b));
      b.b[hubctl::kBtnYButton] = false; b.a[hubctl::kAxisRT] = 100; CHECK(!hubctl::boost_combo_down(b)); }
    { hubctl::PadState p;   // Wii U pad-screen combo: View + RB only, held 250 ms
      CHECK(!hubctl::pad_screen_combo_down(p));
      p.b[hubctl::kBtnBack] = true; CHECK(!hubctl::pad_screen_combo_down(p));            // View alone
      p.b[hubctl::kBtnRB] = true; CHECK(hubctl::pad_screen_combo_down(p));
      hubctl::PadState q = p; q.b[hubctl::kBtnStart] = true; CHECK(!hubctl::pad_screen_combo_down(q));   // View+Start+RB = exit route
      q = p; q.b[hubctl::kBtnYButton] = true; CHECK(!hubctl::pad_screen_combo_down(q));
      q = p; q.a[hubctl::kAxisLT] = 20000; CHECK(!hubctl::pad_screen_combo_down(q));
      q = p; q.a[hubctl::kAxisRT] = 20000; CHECK(!hubctl::pad_screen_combo_down(q));
      q = p; q.a[hubctl::kAxisRT] = 100; q.a[hubctl::kAxisLT] = 100; CHECK(hubctl::pad_screen_combo_down(q));   // light trigger rest noise is fine
      q = p; q.b[hubctl::kBtnRB] = false; CHECK(!hubctl::pad_screen_combo_down(q));
      q = p; q.b[hubctl::kBtnLB] = true; CHECK(hubctl::pad_screen_combo_down(q) && hubctl::clip_combo_down(q));
      { // XInput mapping: BACK 0x20 + RB 0x200 is the combo; Start 0x10, Y 0x8000, a pressed trigger (>= 125/255) cancel it
        CHECK(hubctl::pad_screen_combo_down(hubctl::pad_from_xinput(0x20 | 0x200, 0, 0)));
        CHECK(!hubctl::pad_screen_combo_down(hubctl::pad_from_xinput(0x20, 0, 0)) && !hubctl::pad_screen_combo_down(hubctl::pad_from_xinput(0x200, 0, 0)));
        CHECK(!hubctl::pad_screen_combo_down(hubctl::pad_from_xinput(0x20 | 0x200 | 0x10, 0, 0)));
        CHECK(!hubctl::pad_screen_combo_down(hubctl::pad_from_xinput(0x20 | 0x200 | 0x8000, 0, 0)));
        CHECK(!hubctl::pad_screen_combo_down(hubctl::pad_from_xinput(0x20 | 0x200, 200, 0)) && !hubctl::pad_screen_combo_down(hubctl::pad_from_xinput(0x20 | 0x200, 0, 200)));
        CHECK(hubctl::pad_screen_combo_down(hubctl::pad_from_xinput(0x20 | 0x200, 30, 30)));   // trigger rest noise
        CHECK(hubctl::exit_combo_down(hubctl::pad_from_xinput(0x30, 0, 0)) && hubctl::xinput_combo_down(0x30));
        CHECK(hubctl::clip_combo_down(hubctl::pad_from_xinput(0x20 | 0x100, 0, 0)) && hubctl::boost_combo_down(hubctl::pad_from_xinput(0x20, 0, 255)));
      }
      hubctl::PadScreenCombo c;
      CHECK(!c.update(true, 1000));             // press edge: not yet
      CHECK(!c.update(true, 1249));
      CHECK(c.update(true, 1250));              // fires once at 250 ms
      CHECK(!c.update(true, 1500) && !c.update(true, 5000));   // no repeat while held
      CHECK(!c.update(false, 5100));
      CHECK(!c.update(true, 6000) && c.update(true, 6260));    // a new hold fires again
      CHECK(!c.update(false, 6300) && !c.update(true, 6400) && !c.update(false, 6600) && !c.update(true, 6700));   // taps shorter than 250 ms never fire
      CHECK(!c.update(true, 6800) && !c.update(true, 6900) && c.update(true, 6950)); }
    CHECK(hubctl::button_index("back") == hubctl::kBtnBack && hubctl::button_index("start") == hubctl::kBtnStart);
    CHECK(hubctl::xinput_combo_down(0x30) && !hubctl::xinput_combo_down(0x10) && !hubctl::xinput_combo_down(0x20));
    dsview::PadCursor pc;
    pc.step(0.1, 0.1, 1.0);
    CHECK(!pc.active && pc.x == 0);                 // inside the deadzone
    pc.step(1.0, 0.0, 0.25);
    CHECK(pc.active && pc.x > 0.3 && pc.x < 0.5 && pc.y == 0);
    pc.step(1.0, 1.0, 10.0);
    CHECK(pc.px() == 32767 && pc.py() == 32767);    // clamped
}

static void test_canonical_name() {
    hubctl::Store st;
    CHECK(hubctl::resolve(st, "n64", "smash64").name == "default-n64");
    hubctl::edit_profile(st, "n64", "");   // opening the page creates "n64-custom" as a copy of the default
    hubctl::Profile p = hubctl::resolve(st, "n64", "smash64");
    CHECK(p.name == "n64-custom");
    CHECK(hubctl::canonical_name(p).name == "default-n64");
    std::string err;
    CHECK(hubctl::set_mapping(st, "n64", "", "z", "rightshoulder", &err));
    CHECK(hubctl::canonical_name(hubctl::resolve(st, "n64", "smash64")).name == "n64-custom");
}

/* PS2 online: DualShock 2 L2/R2 pressure comes from the analog trigger (0..255), a digital press is 255, nothing is 0. */
static void test_ps2_pressure() {
    retrorun::RetroPad rp(hubctl::default_profile("ps1"));
    int16_t p[2];
    PadState s;
    rp.pressure(s, p);
    CHECK(p[0] == 0 && p[1] == 0);
    s.a[4] = 32000; s.a[5] = 20000;
    rp.pressure(s, p);
    CHECK(p[0] >= 240 && p[0] <= 255 && p[1] >= 150 && p[1] <= 160);
}

/* Turbo (auto-fire): timing, profile model, JSON round trip, hash neutrality, and both runner input paths. */
static void test_turbo() {
    using namespace hubctl;
    CHECK(kTurboPeriod == 4);
    int on = 0;
    for (uint64_t f = 0; f < 60; ++f) on += turbo_phase_on(f);
    CHECK(on == 30);                                                  // half the frames: 15 presses a second at 60 fps
    CHECK(turbo_phase_on(0) && turbo_phase_on(1) && !turbo_phase_on(2) && !turbo_phase_on(3) && turbo_phase_on(4));
    CHECK(turbo_allowed(false, false) && turbo_allowed(false, true) && !turbo_allowed(true, false) && turbo_allowed(true, true));
    CHECK(turbo_supported("n64") && turbo_supported("retro") && turbo_supported("ps1") && turbo_supported("nes") && turbo_supported("snes"));
    CHECK(!turbo_supported("gc") && !turbo_supported("wiiu") && !turbo_supported("3ds"));

    Store s;
    uint64_t h0 = mapping_hash(resolve(s, "n64"));
    CHECK(set_turbo(s, "n64", "", "a", true) && is_turbo(resolve(s, "n64"), "a") && !is_turbo(resolve(s, "n64"), "b"));
    CHECK(mapping_hash(resolve(s, "n64")) == h0);                     // generated emulator configs are not rewritten
    CHECK(!set_turbo(s, "n64", "", "stick", true));                   // analog: no
    CHECK(!set_turbo(s, "n64", "", "bogus", true));
    CHECK(!set_turbo(s, "gc", "", "a", true));
    CHECK(set_turbo(s, "retro", "gx", "b", true) && is_turbo(resolve(s, "retro", "gx"), "b") && !is_turbo(resolve(s, "retro"), "b"));
    Store r;
    CHECK(from_json(to_json(s), &r) && is_turbo(resolve(r, "n64"), "a") && is_turbo(resolve(r, "retro", "gx"), "b"));
    Profile pr;
    CHECK(profile_from_json(profile_to_json(resolve(s, "n64")), &pr) && pr.turbo.count("a") == 1 && !pr.same_mapping(default_profile("n64")));
    CHECK(set_turbo(s, "n64", "", "a", false) && resolve(s, "n64").turbo.empty());
    reset(s, "retro", "gx");
    CHECK(resolve(s, "retro", "gx").turbo.empty());

    /* n64run path: A is turbo, B is not; both held. */
    Profile p = default_profile("n64");
    p.turbo.insert("a");
    n64run::PadMap pm(p);
    PadState st;
    st.b[button_index("a")] = true; st.b[button_index("b")] = true;
    uint32_t on_w = pm.word(st, 0, true), off_w = pm.word(st, 2, true);
    CHECK((on_w & n64run::BTN_A) && (on_w & n64run::BTN_B));
    CHECK(!(off_w & n64run::BTN_A) && (off_w & n64run::BTN_B));
    CHECK(pm.word(st, 2, false) == pm.word(st, 0, false));          // turbo off (online, not allowed): untouched
    PadState idle;
    CHECK((pm.word(idle, 2, true) & 0xFFFFu) == 0);                 // never presses by itself
    /* retrorun path */
    Profile rp = default_profile("retro");
    rp.turbo.insert("a");
    retrorun::RetroPad pad(rp);
    PadState rs;
    rs.b[button_index(rp.buttons["a"])] = true;   // whichever pad button drives the console's "a"
    uint32_t base = pad.mask(rs);
    CHECK(base != 0 && pad.has_turbo());
    CHECK(pad.mask(rs, 1, true) == base && pad.mask(rs, 2, true) != base && (pad.mask(rs, 2, true) & ~base) == 0 && pad.mask(rs, 2, false) == base);
    retrorun::RetroPad plain(default_profile("retro"));
    CHECK(!plain.has_turbo() && plain.mask(rs, 2, true) == plain.mask(rs));
}

/* Live controls: a profile file rewritten while a runner plays is picked up through the mailbox, and the new binding changes the mask. */
static void test_live_reload() {
    using namespace hubctl;
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "rh_live_ctl_test";
    fs::create_directories(dir);
    const std::string file = (dir / "controls.json").string();
    Store st;
    Profile before = resolve(st, "retro");
    CHECK(set_mapping(st, "retro", "", "b", "x"));                 // A pressed on the pad ("x" source) = RetroPad B
    before = resolve(st, "retro");
    CHECK(write_profile_file(file, before));
    Profile p0;
    std::string err;
    CHECK(load_for_reload(file, "retro", &p0, &err));
    retrorun::RetroPad pad(p0);
    PadState held;
    held.b[button_index("x")] = true;
    const uint32_t m0 = pad.mask(held);
    CHECK(m0 != 0);
    // the user rebinds on the Controllers page: the hub rewrites the file and queues the reload
    CHECK(set_mapping(st, "retro", "", "b", "y"));
    CHECK(set_mapping(st, "retro", "", "a", "x"));
    set_port_order(st, {"padB", "padA"});
    const Profile after = resolve(st, "retro");
    CHECK(write_profile_file(file, after));
    LiveProfile box;
    CHECK(!box.pending());
    Profile got;
    CHECK(load_for_reload(file, "retro", &got, &err));
    box.post(got);
    box.post(got);   // a second save before the runner looked replaces the first
    Profile taken;
    CHECK(box.pending() && box.take(&taken) && !box.pending() && !box.take(&taken));
    CHECK(ports_changed(p0, taken) && !ports_changed(taken, taken));
    retrorun::RetroPad pad2(taken);
    const uint32_t m1 = pad2.mask(held);
    CHECK(m1 != m0 && m1 != 0);                                     // same physical button, new RetroPad bit
    PadState y; y.b[button_index("y")] = true;
    const uint32_t kB = 0x1;                                        // RetroPad B; other default bindings of "x" / "y" stay in the masks
    CHECK((m0 & kB) && !(m1 & kB) && (pad2.mask(y) & kB));          // B moved from "x" to "y"
    // refusals
    CHECK(!load_for_reload(file, "n64", &got, &err) && !err.empty());
    CHECK(!load_for_reload("", "retro", &got, &err) && !load_for_reload((dir / "missing.json").string(), "retro", &got, &err));
    std::error_code ec;
    fs::remove_all(dir, ec);
}

/* Nintendo Switch 2 is its own controller tab; it falls back to the Switch profile, then to a built-in default that maps like Switch. */
static void test_switch2() {
    namespace fs = std::filesystem;
    const std::vector<std::string>& sy = hubctl::systems();
    size_t a = sy.size(), b = sy.size();
    for (size_t i = 0; i < sy.size(); ++i) { if (sy[i] == "switch") a = i; if (sy[i] == "switch2") b = i; }
    CHECK(a < sy.size() && b == a + 1 && hubctl::is_system("switch2"));
    hub::GameEntry sw, sw2, gb;
    sw.system = hub::System::Switch; sw2.system = hub::System::Switch; sw2.nx2 = true; gb.system = hub::System::GB;
    CHECK(hubctl::console_key(sw) == "switch" && hubctl::console_key(sw2) == "switch2" && hubctl::console_key(gb) == "retro");
    CHECK(hubctl::system_key(hub::System::Switch) == "switch");
    // built-in default maps exactly like Switch
    hubctl::Profile d1 = hubctl::default_profile("switch"), d2 = hubctl::default_profile("switch2");
    CHECK(d2.system == "switch2" && d2.name == "default-switch2" && d1.buttons == d2.buttons && d1.analogs == d2.analogs && d1.axis_threshold == d2.axis_threshold);
    CHECK(hubctl::controls_for("switch2").size() == hubctl::controls_for("switch").size() && !hubctl::controls_for("switch2").empty());
    CHECK(hubctl::resolve(hubctl::Store(), "switch2").same_mapping(d2) && hubctl::resolve(hubctl::Store(), "switch2").system == "switch2");
    // no Switch 2 profile of its own: the Switch default applies, then its own once set
    hubctl::Store s;
    CHECK(hubctl::set_mapping(s, "switch", "", "a", "x"));
    CHECK(hubctl::resolve(s, "switch").buttons["a"] == "x");
    CHECK(hubctl::resolve(s, "switch2").buttons["a"] == "x" && hubctl::resolve(s, "switch2").system == "switch2");
    CHECK(hubctl::set_mapping(s, "switch2", "", "a", "y"));
    CHECK(hubctl::resolve(s, "switch2").buttons["a"] == "y" && hubctl::resolve(s, "switch").buttons["a"] == "x");
    // per-game overrides still win first; a Switch game's older override (system "switch") still applies to a Switch 2 game
    CHECK(hubctl::set_mapping(s, "switch", "switch:game1", "b", "start"));
    CHECK(hubctl::resolve(s, "switch2", "switch:game1").buttons["b"] == "start" && hubctl::resolve(s, "switch2", "switch:game1").system == "switch2");
    CHECK(hubctl::set_mapping(s, "switch2", "switch:game2", "b", "back"));
    CHECK(hubctl::resolve(s, "switch2", "switch:game2").buttons["b"] == "back" && hubctl::resolve(s, "switch", "switch:game2").buttons["b"] != "back");
    CHECK(hubctl::resolve(s, "switch2", "switch:other").buttons["a"] == "y");
    // reset of Switch 2 goes back to the Switch profile, not the built-in one
    hubctl::Store s2 = s;
    hubctl::reset(s2, "switch2", "");
    CHECK(hubctl::resolve(s2, "switch2").buttons["a"] == "x");
    // storage round trip keeps the switch2 profiles
    std::error_code ec;
    fs::path dir = fs::temp_directory_path(ec) / "hubctl_switch2_test";
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    CHECK(hubctl::save_store(s, dir.string(), ""));
    hubctl::Store back;
    CHECK(hubctl::load_store(dir.string(), "", &back));
    CHECK(hubctl::resolve(back, "switch2").buttons["a"] == "y" && hubctl::resolve(back, "switch2", "switch:game2").buttons["b"] == "back" && hubctl::resolve(back, "switch").buttons["a"] == "x");
    fs::remove_all(dir, ec);
}

int main() {
    test_switch2();
    test_live_reload();
    test_turbo();
    test_ps2_pressure();
    test_canonical_name();
    test_exit_combo_and_cursor();
    test_pad_sync_and_unique();
    test_port_assign();
    test_keyboard();
    test_describe();
    test_page_flows();
    test_defaults_equal_legacy();
    test_custom_profile();
    test_expr();
    test_ports();
    test_storage();
    /* Wii: its own profile key, control list and keyboard pad (the Wii Remote map: a, b, 1/2, +/-, nunchuk C/Z, shake). */
    CHECK(hubctl::system_key(hub::System::Wii) == "wii");
    CHECK(hubctl::is_system("wii"));
    CHECK(hubctl::has_keyboard("wii"));
    CHECK(!hubctl::controls_for("wii").empty());
    hubctl::Profile wp = hubctl::default_profile("wii");
    for (const char* b : {"a", "b", "shake", "c", "z"}) CHECK(wp.buttons.count(b) == 1 && !wp.buttons.at(b).empty());
    for (const char* k : {"a", "shake"}) CHECK(wp.keys.count(k) == 1 && !wp.keys.at(k).empty());
    std::printf(g_fail ? "FAILED (%d)\n" : "controls tests passed\n", g_fail);
    return g_fail ? 1 : 0;
}
