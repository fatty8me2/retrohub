#include "json.h"
#include "controls.h"
#include "cfg_write.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace hubctl {

namespace fs = std::filesystem;

static const char* const kButtons[kNumButtons] = {"a", "b", "x", "y", "back", "guide", "start", "leftstick", "rightstick",
    "leftshoulder", "rightshoulder", "dpup", "dpdown", "dpleft", "dpright", "misc1", "paddle1", "paddle2", "paddle3", "paddle4", "touchpad"};
static const char* const kAxes[kNumAxes] = {"leftx", "lefty", "rightx", "righty", "lefttrigger", "righttrigger"};

int button_index(const std::string& n) { for (int i = 0; i < kNumButtons; i++) if (n == kButtons[i]) return i; return -1; }
int axis_index(const std::string& n) { for (int i = 0; i < kNumAxes; i++) if (n == kAxes[i]) return i; return -1; }
const char* button_name(int i) { return i >= 0 && i < kNumButtons ? kButtons[i] : ""; }
const char* axis_name(int i) { return i >= 0 && i < kNumAxes ? kAxes[i] : ""; }

const std::vector<std::string>& systems() {
    static const std::vector<std::string> v = {"n64", "retro", "ps1", "gc", "wii", "wiiu", "3ds", "ps2", "nes", "snes", "psp", "switch", "switch2"};
    return v;
}
bool is_system(const std::string& s) { return std::find(systems().begin(), systems().end(), s) != systems().end(); }

std::string system_key(hub::System s) {
    switch (s) {
        case hub::System::N64: return "n64";
        case hub::System::GBA: case hub::System::GB: case hub::System::GBC: case hub::System::NDS: return "retro";
        case hub::System::PS1: return "ps1";
        case hub::System::GC: return "gc";
        case hub::System::Wii: return "wii";
        case hub::System::WiiU: return "wiiu";
        case hub::System::N3DS: return "3ds";
        case hub::System::PS2: return "ps2";
        case hub::System::NES: return "nes";
        case hub::System::SNES: return "snes";
        case hub::System::PSP: return "psp";
        case hub::System::Switch: return "switch";
        default: return "";
    }
}

std::string console_key(const hub::GameEntry& e) {
    if (e.system == hub::System::Switch && e.nx2) return "switch2";
    return system_key(e.system);
}

/* ------------------------------------------------------------------ control lists + defaults */

const std::vector<ControlInfo>& controls_for(const std::string& sys_in) {
    const std::string sys = sys_in == "switch2" ? std::string("switch") : sys_in;   // Switch 2 has the same buttons as Switch
    static const std::map<std::string, std::vector<ControlInfo>> m = {
        {"n64", {{"a", "A", false}, {"b", "B", false}, {"z", "Z trigger", false}, {"start", "Start", false}, {"l", "L", false},
                 {"r", "R", false}, {"c_up", "C up", false}, {"c_down", "C down", false}, {"c_left", "C left", false},
                 {"c_right", "C right", false}, {"dpad_up", "D-pad up", false}, {"dpad_down", "D-pad down", false},
                 {"dpad_left", "D-pad left", false}, {"dpad_right", "D-pad right", false}, {"stick", "Analog stick", true}}},
        {"retro", {{"a", "A", false}, {"b", "B", false}, {"x", "X", false}, {"y", "Y", false}, {"l", "L", false}, {"r", "R", false},
                   {"l2", "L2", false}, {"r2", "R2", false}, {"l3", "L3", false}, {"r3", "R3", false}, {"start", "Start", false},
                   {"select", "Select", false}, {"up", "Up", false}, {"down", "Down", false}, {"left", "Left", false},
                   {"right", "Right", false}}},
        /* PlayStation: the same libretro pad ids as "retro" (b = south = Cross ...), PlayStation names, plus DualShock analog sticks. */
        {"ps1", {{"b", "Cross", false}, {"a", "Circle", false}, {"y", "Square", false}, {"x", "Triangle", false}, {"l", "L1", false},
                 {"r", "R1", false}, {"l2", "L2", false}, {"r2", "R2", false}, {"l3", "L3 (stick click)", false},
                 {"r3", "R3 (stick click)", false}, {"start", "Start", false}, {"select", "Select", false}, {"up", "D-pad up", false},
                 {"down", "D-pad down", false}, {"left", "D-pad left", false}, {"right", "D-pad right", false},
                 {"left_stick", "Left analog stick", true}, {"right_stick", "Right analog stick", true}}},
        /* NES / SNES: libretro pad ids (b = south ... as "retro"), console button names. Xbox A -> B, B -> A (positional). */
        {"nes", {{"a", "A", false}, {"b", "B", false}, {"start", "Start", false}, {"select", "Select", false}, {"up", "D-pad up", false},
                 {"down", "D-pad down", false}, {"left", "D-pad left", false}, {"right", "D-pad right", false}}},
        {"snes", {{"a", "A", false}, {"b", "B", false}, {"x", "X", false}, {"y", "Y", false}, {"l", "L", false}, {"r", "R", false},
                  {"start", "Start", false}, {"select", "Select", false}, {"up", "D-pad up", false}, {"down", "D-pad down", false},
                  {"left", "D-pad left", false}, {"right", "D-pad right", false}}},
        {"gc", {{"a", "A", false}, {"b", "B", false}, {"x", "X", false}, {"y", "Y", false}, {"z", "Z", false}, {"start", "Start", false},
                {"l", "L", false}, {"r", "R", false}, {"l_analog", "L analog", false}, {"r_analog", "R analog", false},
                {"dpad_up", "D-pad up", false}, {"dpad_down", "D-pad down", false}, {"dpad_left", "D-pad left", false},
                {"dpad_right", "D-pad right", false}, {"main_up", "Stick up", false}, {"main_down", "Stick down", false},
                {"main_left", "Stick left", false}, {"main_right", "Stick right", false}, {"c_up", "C-stick up", false},
                {"c_down", "C-stick down", false}, {"c_left", "C-stick left", false}, {"c_right", "C-stick right", false},
                {"main_stick", "Main stick (deadzone)", true}, {"c_stick", "C-stick (deadzone)", true}}},
        {"wii", {{"a", "A", false}, {"b", "B", false}, {"one", "1", false}, {"two", "2", false},
                 {"plus", "+", false}, {"minus", "-", false}, {"home", "HOME", false},
                 {"c", "Nunchuk C", false}, {"z", "Nunchuk Z", false}, {"shake", "Shake", false},
                 {"dpad_up", "D-pad up", false}, {"dpad_down", "D-pad down", false},
                 {"dpad_left", "D-pad left", false}, {"dpad_right", "D-pad right", false},
                 {"stick_up", "Stick up", false}, {"stick_down", "Stick down", false},
                 {"stick_left", "Stick left", false}, {"stick_right", "Stick right", false},
                 {"ir_up", "Pointer up", false}, {"ir_down", "Pointer down", false},
                 {"ir_left", "Pointer left", false}, {"ir_right", "Pointer right", false},
                 {"main_stick", "Stick (deadzone)", true}, {"ir_stick", "Pointer (deadzone)", true}}},
        {"wiiu", {{"a", "A", false}, {"b", "B", false}, {"x", "X", false}, {"y", "Y", false}, {"l", "L", false}, {"r", "R", false},
                  {"zl", "ZL", false}, {"zr", "ZR", false}, {"plus", "+", false}, {"minus", "-", false}, {"dpup", "D-pad up", false},
                  {"dpdown", "D-pad down", false}, {"dpleft", "D-pad left", false}, {"dpright", "D-pad right", false},
                  {"l3", "Left stick click", false}, {"r3", "Right stick click", false}, {"ls_up", "Left stick up", false},
                  {"ls_down", "Left stick down", false}, {"ls_left", "Left stick left", false}, {"ls_right", "Left stick right", false},
                  {"rs_up", "Right stick up", false}, {"rs_down", "Right stick down", false}, {"rs_left", "Right stick left", false},
                  {"rs_right", "Right stick right", false}, {"left_stick", "Left stick (deadzone)", true},
                  {"right_stick", "Right stick (deadzone)", true}}},
        {"3ds", {{"a", "A", false}, {"b", "B", false}, {"x", "X", false}, {"y", "Y", false}, {"l", "L", false}, {"r", "R", false},
                 {"zl", "ZL", false}, {"zr", "ZR", false}, {"start", "Start", false}, {"select", "Select", false},
                 {"up", "D-pad up", false}, {"down", "D-pad down", false}, {"left", "D-pad left", false},
                 {"right", "D-pad right", false}, {"circle_pad", "Circle Pad", true}, {"c_stick", "C-Stick", true}}},
        {"switch", {{"a", "A", false}, {"b", "B", false}, {"x", "X", false}, {"y", "Y", false}, {"l", "L", false}, {"r", "R", false},
                    {"zl", "ZL", false}, {"zr", "ZR", false}, {"plus", "+", false}, {"minus", "-", false}, {"home", "HOME", false},
                    {"dpup", "D-pad up", false}, {"dpdown", "D-pad down", false}, {"dpleft", "D-pad left", false}, {"dpright", "D-pad right", false},
                    {"l3", "Left stick click", false}, {"r3", "Right stick click", false},
                    {"left_stick", "Left stick", true}, {"right_stick", "Right stick", true}}},
        {"psp", {{"cross", "Cross", false}, {"circle", "Circle", false}, {"square", "Square", false}, {"triangle", "Triangle", false},
                 {"l", "L", false}, {"r", "R", false}, {"start", "Start", false}, {"select", "Select", false},
                 {"up", "D-pad up", false}, {"down", "D-pad down", false}, {"left", "D-pad left", false}, {"right", "D-pad right", false},
                 {"stick", "Analog stick (deadzone)", true}}},
        {"ps2", {{"cross", "Cross", false}, {"circle", "Circle", false}, {"square", "Square", false}, {"triangle", "Triangle", false},
                 {"l1", "L1", false}, {"r1", "R1", false}, {"l2", "L2", false}, {"r2", "R2", false}, {"l3", "L3 (stick click)", false},
                 {"r3", "R3 (stick click)", false}, {"start", "Start", false}, {"select", "Select", false},
                 {"up", "D-pad up", false}, {"down", "D-pad down", false}, {"left", "D-pad left", false}, {"right", "D-pad right", false},
                 {"left_stick", "Left stick (deadzone)", true}, {"right_stick", "Right stick (deadzone)", true}}},
    };
    static const std::vector<ControlInfo> none;
    auto it = m.find(sys);
    return it == m.end() ? none : it->second;
}

Profile canonical_name(Profile p) {
    Profile d = default_profile(p.system);
    if (p.same_mapping(d)) p.name = d.name;
    return p;
}

Profile default_profile(const std::string& sys) {
    if (sys == "switch2") {   // maps exactly like Switch; its own profile name / system so it is a separate tab and separate overrides
        Profile p = default_profile("switch");
        p.name = "default-switch2";
        p.system = "switch2";
        return p;
    }
    Profile p;
    p.name = "default-" + sys;
    p.system = sys;
    auto B = [&](std::initializer_list<std::pair<const char*, const char*>> l) { for (auto& kv : l) p.buttons[kv.first] = kv.second; };
    if (sys == "n64") {
        B({{"a", "a"}, {"b", "x|b|y"}, {"start", "start"}, {"z", "lefttrigger@16000"}, {"l", "leftshoulder"},
           {"r", "rightshoulder|righttrigger@16000"}, {"dpad_up", "dpup"}, {"dpad_down", "dpdown"}, {"dpad_left", "dpleft"},
           {"dpad_right", "dpright"}, {"c_right", "rightx+"}, {"c_left", "rightx-"}, {"c_down", "righty+"}, {"c_up", "righty-"}});
        p.analogs["stick"] = {"leftx", "lefty", 0.08, 1.0};
    } else if (sys == "retro") {
        B({{"b", "a"}, {"a", "b"}, {"y", "x"}, {"x", "y"}, {"l", "leftshoulder"}, {"r", "rightshoulder"}, {"start", "start"},
           {"select", "back"}, {"l3", "leftstick"}, {"r3", "rightstick"}, {"up", "dpup|lefty-@16000"}, {"down", "dpdown|lefty+@16000"},
           {"left", "dpleft|leftx-@16000"}, {"right", "dpright|leftx+@16000"}, {"l2", "lefttrigger@16000"}, {"r2", "righttrigger@16000"}});
    } else if (sys == "ps1") {   // Xbox A = Cross, B = Circle, X = Square, Y = Triangle; sticks are analog (DualShock), not the D-pad
        B({{"b", "a"}, {"a", "b"}, {"y", "x"}, {"x", "y"}, {"l", "leftshoulder"}, {"r", "rightshoulder"}, {"start", "start"},
           {"select", "back"}, {"l3", "leftstick"}, {"r3", "rightstick"}, {"up", "dpup"}, {"down", "dpdown"},
           {"left", "dpleft"}, {"right", "dpright"}, {"l2", "lefttrigger@16000"}, {"r2", "righttrigger@16000"}});
        p.analogs["left_stick"] = {"leftx", "lefty", 0.08, 1.0};
        p.analogs["right_stick"] = {"rightx", "righty", 0.08, 1.0};
    } else if (sys == "nes") {   // positional (Nintendo layout): Xbox A (south) = NES B, Xbox B (east) = NES A; X also = B so run+jump is natural
        B({{"b", "a|x"}, {"a", "b|y"}, {"start", "start"}, {"select", "back"}, {"up", "dpup|lefty-@16000"}, {"down", "dpdown|lefty+@16000"},
           {"left", "dpleft|leftx-@16000"}, {"right", "dpright|leftx+@16000"}});
    } else if (sys == "snes") {   // positional: Xbox A->B, B->A, X->Y, Y->X (same as the Super Famicom pad); View = Select, Menu = Start
        B({{"b", "a"}, {"a", "b"}, {"y", "x"}, {"x", "y"}, {"l", "leftshoulder"}, {"r", "rightshoulder"}, {"start", "start"},
           {"select", "back"}, {"up", "dpup|lefty-@16000"}, {"down", "dpdown|lefty+@16000"},
           {"left", "dpleft|leftx-@16000"}, {"right", "dpright|leftx+@16000"}});
    } else if (sys == "gc") {
        B({{"a", "a"}, {"b", "x"}, {"x", "b"}, {"y", "y"}, {"z", "rightshoulder"}, {"start", "start"}, {"main_up", "lefty-"},
           {"main_down", "lefty+"}, {"main_left", "leftx-"}, {"main_right", "leftx+"}, {"c_up", "righty-"}, {"c_down", "righty+"},
           {"c_left", "rightx-"}, {"c_right", "rightx+"}, {"l", "lefttrigger"}, {"r", "righttrigger"}, {"l_analog", "lefttrigger"},
           {"r_analog", "righttrigger"}, {"dpad_up", "dpup"}, {"dpad_down", "dpdown"}, {"dpad_left", "dpleft"}, {"dpad_right", "dpright"}});
        p.analogs["main_stick"] = {"", "", 0.0, 1.0};   // 0 = leave Dolphin's own default (nothing is written)
        p.analogs["c_stick"] = {"", "", 0.0, 1.0};
    } else if (sys == "wii") {
        B({{"a", "a"}, {"b", "righttrigger"}, {"one", "x"}, {"two", "b"}, {"plus", "start"}, {"minus", "back"},
           {"home", "guide"}, {"c", "leftshoulder"}, {"z", "lefttrigger"}, {"shake", "y"},
           {"dpad_up", "dpup"}, {"dpad_down", "dpdown"}, {"dpad_left", "dpleft"}, {"dpad_right", "dpright"},
           {"stick_up", "lefty-"}, {"stick_down", "lefty+"}, {"stick_left", "leftx-"}, {"stick_right", "leftx+"},
           {"ir_up", "righty-"}, {"ir_down", "righty+"}, {"ir_left", "rightx-"}, {"ir_right", "rightx+"}});
        p.analogs["main_stick"] = {"", "", 0.0, 1.0};   // 0 = leave Dolphin's own default
        p.analogs["ir_stick"] = {"", "", 0.0, 1.0};
    } else if (sys == "wiiu") {
        B({{"a", "b"}, {"b", "a"}, {"x", "y"}, {"y", "x"}, {"l", "leftshoulder"}, {"r", "rightshoulder"}, {"zl", "lefttrigger"},
           {"zr", "righttrigger"}, {"plus", "start"}, {"minus", "back"}, {"dpup", "dpup"}, {"dpdown", "dpdown"}, {"dpleft", "dpleft"},
           {"dpright", "dpright"}, {"l3", "leftstick"}, {"r3", "rightstick"}, {"ls_up", "lefty-"}, {"ls_down", "lefty+"},
           {"ls_left", "leftx-"}, {"ls_right", "leftx+"}, {"rs_up", "righty-"}, {"rs_down", "righty+"}, {"rs_left", "rightx-"},
           {"rs_right", "rightx+"}});
        p.analogs["left_stick"] = {"", "", 0.25, 1.0};
        p.analogs["right_stick"] = {"", "", 0.25, 1.0};
    } else if (sys == "3ds") {
        B({{"a", "b"}, {"b", "a"}, {"x", "y"}, {"y", "x"}, {"up", "dpup"}, {"down", "dpdown"}, {"left", "dpleft"}, {"right", "dpright"},
           {"l", "leftshoulder"}, {"r", "rightshoulder"}, {"start", "start"}, {"select", "back"}, {"zl", "lefttrigger"},
           {"zr", "righttrigger"}});
        p.analogs["circle_pad"] = {"leftx", "lefty", 0.15, 1.0};
        p.analogs["c_stick"] = {"rightx", "righty", 0.15, 1.0};
    } else if (sys == "switch") {   // Xbox layout -> Switch by position: Xbox A (bottom) = Switch B, Xbox B (right) = Switch A, X = Y, Y = X
        B({{"a", "b"}, {"b", "a"}, {"x", "y"}, {"y", "x"}, {"l", "leftshoulder"}, {"r", "rightshoulder"}, {"zl", "lefttrigger"},
           {"zr", "righttrigger"}, {"plus", "start"}, {"minus", "back"}, {"home", "guide"}, {"dpup", "dpup"}, {"dpdown", "dpdown"},
           {"dpleft", "dpleft"}, {"dpright", "dpright"}, {"l3", "leftstick"}, {"r3", "rightstick"}});
        p.analogs["left_stick"] = {"leftx", "lefty", 0.15, 1.0};
        p.analogs["right_stick"] = {"rightx", "righty", 0.15, 1.0};
    } else if (sys == "psp") {   // Xbox layout -> PSP by position: A=Cross, B=Circle, X=Square, Y=Triangle, bumpers = L / R
        B({{"cross", "a"}, {"circle", "b"}, {"square", "x"}, {"triangle", "y"}, {"l", "leftshoulder"}, {"r", "rightshoulder"},
           {"start", "start"}, {"select", "back"}, {"up", "dpup"}, {"down", "dpdown"}, {"left", "dpleft"}, {"right", "dpright"}});
        p.analogs["stick"] = {"leftx", "lefty", 0.1, 1.0};
    } else if (sys == "ps2") {   // Xbox layout -> DualShock 2 by position: A=Cross, B=Circle, X=Square, Y=Triangle
        B({{"cross", "a"}, {"circle", "b"}, {"square", "x"}, {"triangle", "y"}, {"l1", "leftshoulder"}, {"r1", "rightshoulder"},
           {"l2", "lefttrigger"}, {"r2", "righttrigger"}, {"l3", "leftstick"}, {"r3", "rightstick"}, {"start", "start"}, {"select", "back"},
           {"up", "dpup"}, {"down", "dpdown"}, {"left", "dpleft"}, {"right", "dpright"}});
        p.analogs["left_stick"] = {"leftx", "lefty", 0.0, 1.0};   // 0 = PCSX2's own default dead zone
        p.analogs["right_stick"] = {"rightx", "righty", 0.0, 1.0};
    }
    auto K = [&](std::initializer_list<std::pair<const char*, const char*>> l) { for (auto& kv : l) p.keys[kv.first] = kv.second; };
    if (sys == "n64") {   // the old fixed keyboard map of n64run
        K({{"a", "x"}, {"b", "c"}, {"z", "z"}, {"start", "return"}, {"l", "a"}, {"r", "s"}, {"c_up", "i"}, {"c_left", "j"}, {"c_down", "k"},
           {"c_right", "l"}, {"dpad_up", "t"}, {"dpad_left", "f"}, {"dpad_down", "g"}, {"dpad_right", "h"},
           {"stick_up", "up"}, {"stick_down", "down"}, {"stick_left", "left"}, {"stick_right", "right"}});
    } else if (sys == "retro" || sys == "ps1" || sys == "nes" || sys == "snes") {   // the old fixed keyboard map of retrorun (ps1: Z = Cross, X = Circle, A = Square, S = Triangle)
        K({{"up", "up"}, {"down", "down"}, {"left", "left"}, {"right", "right"}, {"b", "z"}, {"a", "x"}, {"y", "a"}, {"x", "s"},
           {"l", "q"}, {"r", "w"}, {"start", "return|kp_enter"}, {"select", "rshift"}});
    } else if (sys == "gc") {   // Dolphin's own default keyboard keys for GCPad1
        K({{"a", "x"}, {"b", "z"}, {"x", "c"}, {"y", "s"}, {"z", "d"}, {"start", "return"}, {"main_up", "up"}, {"main_down", "down"},
           {"main_left", "left"}, {"main_right", "right"}, {"c_up", "i"}, {"c_down", "k"}, {"c_left", "j"}, {"c_right", "l"},
           {"l", "q"}, {"r", "w"}, {"dpad_up", "t"}, {"dpad_down", "g"}, {"dpad_left", "f"}, {"dpad_right", "h"}});
    } else if (sys == "wii") {
        K({{"a", "x"}, {"b", "z"}, {"one", "1"}, {"two", "2"}, {"plus", "return"}, {"minus", "backspace"},
           {"home", "h"}, {"c", "c"}, {"z", "lshift"}, {"shake", "space"},
           {"stick_up", "w"}, {"stick_down", "s"}, {"stick_left", "a"}, {"stick_right", "d"},
           {"dpad_up", "up"}, {"dpad_down", "down"}, {"dpad_left", "left"}, {"dpad_right", "right"},
           {"ir_up", "i"}, {"ir_down", "k"}, {"ir_left", "j"}, {"ir_right", "l"}});
    }
    return p;
}

bool Profile::same_mapping(const Profile& o) const {
    return system == o.system && buttons == o.buttons && analogs == o.analogs && axis_threshold == o.axis_threshold &&
           keys == o.keys && rumble == o.rumble && turbo == o.turbo;
}

static std::string fmt_num(double v) {
    char b[40];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}

uint64_t mapping_hash(const Profile& p) {
    uint64_t h = 0xCBF29CE484222325ull;
    auto mix = [&](const std::string& s) { for (unsigned char c : s) h = (h ^ c) * 0x100000001B3ull; h = (h ^ 0xFF) * 0x100000001B3ull; };
    mix(p.system);
    mix(std::to_string(p.axis_threshold));
    for (auto& kv : p.buttons) { mix(kv.first); mix(kv.second); }
    for (auto& kv : p.analogs) { mix(kv.first); mix(kv.second.x); mix(kv.second.y); mix(fmt_num(kv.second.deadzone)); mix(fmt_num(kv.second.sensitivity)); }
    /* Keyboard and rumble only count once they differ from the defaults, so the hash of an untouched profile is the same as
     * before they existed (generated emulator configs are not rewritten by an upgrade). */
    if (p.keys != default_profile(p.system).keys) for (auto& kv : p.keys) { mix("key:" + kv.first); mix(kv.second); }
    if (p.rumble) mix("rumble");
    return h;
}
std::string hash_hex(uint64_t h) { char b[20]; std::snprintf(b, sizeof b, "%016llx", (unsigned long long)h); return b; }

/* ------------------------------------------------------------------ keyboard */

namespace {
struct KeyDef { std::string name; int code; std::string label; };
const std::vector<KeyDef>& key_defs() {
    static const std::vector<KeyDef> v = [] {
        std::vector<KeyDef> k;
        for (int i = 0; i < 26; i++) k.push_back({std::string(1, (char)('a' + i)), 4 + i, std::string(1, (char)('A' + i))});
        for (int i = 1; i <= 9; i++) k.push_back({std::to_string(i), 29 + i, std::to_string(i)});
        k.push_back({"0", 39, "0"});
        k.push_back({"return", 40, "Enter"}); k.push_back({"backspace", 42, "Backspace"}); k.push_back({"tab", 43, "Tab"});
        k.push_back({"space", 44, "Space"}); k.push_back({"minus", 45, "-"}); k.push_back({"equals", 46, "="});
        k.push_back({"lbracket", 47, "["}); k.push_back({"rbracket", 48, "]"}); k.push_back({"backslash", 49, "\\"});
        k.push_back({"semicolon", 51, ";"}); k.push_back({"quote", 52, "'"}); k.push_back({"grave", 53, "`"});
        k.push_back({"comma", 54, ","}); k.push_back({"period", 55, "."}); k.push_back({"slash", 56, "/"});
        for (int i = 1; i <= 12; i++) k.push_back({"f" + std::to_string(i), 57 + i, "F" + std::to_string(i)});
        k.push_back({"insert", 73, "Insert"}); k.push_back({"home", 74, "Home"}); k.push_back({"pageup", 75, "Page up"});
        k.push_back({"delete", 76, "Delete"}); k.push_back({"end", 77, "End"}); k.push_back({"pagedown", 78, "Page down"});
        k.push_back({"right", 79, "Right arrow"}); k.push_back({"left", 80, "Left arrow"}); k.push_back({"down", 81, "Down arrow"});
        k.push_back({"up", 82, "Up arrow"});
        k.push_back({"kp_enter", 88, "Numpad Enter"});
        for (int i = 1; i <= 9; i++) k.push_back({"kp" + std::to_string(i), 88 + i, "Numpad " + std::to_string(i)});
        k.push_back({"kp0", 98, "Numpad 0"});
        k.push_back({"lctrl", 224, "Left Ctrl"}); k.push_back({"lshift", 225, "Left Shift"}); k.push_back({"lalt", 226, "Left Alt"});
        k.push_back({"rctrl", 228, "Right Ctrl"}); k.push_back({"rshift", 229, "Right Shift"}); k.push_back({"ralt", 230, "Right Alt"});
        return k;
    }();
    return v;
}
}  // namespace

const std::vector<ControlInfo>& key_controls_for(const std::string& sys) {
    static std::map<std::string, std::vector<ControlInfo>> m;
    static const std::vector<ControlInfo> none;
    if (sys != "n64" && sys != "retro" && sys != "ps1" && sys != "gc" && sys != "wii" && sys != "nes" && sys != "snes") return none;
    auto it = m.find(sys);
    if (it != m.end()) return it->second;
    std::vector<ControlInfo> v;
    for (auto& c : controls_for(sys)) if (!c.analog && !(sys == "gc" && (c.name == "l_analog" || c.name == "r_analog"))) v.push_back(c);
    if (sys == "n64") for (const char* d : {"up", "down", "left", "right"}) v.push_back({std::string("stick_") + d, std::string("Stick ") + d, false});
    return m.emplace(sys, std::move(v)).first->second;
}
bool has_keyboard(const std::string& sys) { return !key_controls_for(sys).empty(); }

int key_code(const std::string& n) { for (auto& k : key_defs()) if (n == k.name) return k.code; return -1; }
const char* key_name(int code) { for (auto& k : key_defs()) if (k.code == code) return k.name.c_str(); return ""; }
std::string key_label(int code) { for (auto& k : key_defs()) if (k.code == code) return k.label; return "?"; }

bool parse_keys(const std::string& expr, std::vector<int>* out) {
    out->clear();
    size_t p = 0;
    while (p <= expr.size()) {
        size_t q = expr.find('|', p);
        if (q == std::string::npos) q = expr.size();
        std::string t = expr.substr(p, q - p);
        size_t tb = t.find_first_not_of(" \t"), te = t.find_last_not_of(" \t");
        t = tb == std::string::npos ? std::string() : t.substr(tb, te - tb + 1);
        int c = key_code(t);
        if (c < 0) { out->clear(); return false; }
        out->push_back(c);
        if (q >= expr.size()) break;
        p = q + 1;
    }
    return !out->empty();
}
bool valid_keys(const std::string& e) { std::vector<int> v; return parse_keys(e, &v); }
std::string describe_keys(const std::string& e) {
    std::vector<int> v;
    if (!parse_keys(e, &v)) return "Unbound";
    std::string r;
    for (size_t i = 0; i < v.size(); i++) r += (i ? " / " : "") + key_label(v[i]);
    return r;
}

KeyMapper::KeyMapper(const Profile& p) {
    for (auto& kv : p.keys) {
        std::vector<int> c;
        if (!parse_keys(kv.second, &c)) continue;
        ids_[kv.first] = (int)codes_.size();
        codes_.push_back(std::move(c));
    }
}
int KeyMapper::id(const std::string& c) const { auto it = ids_.find(c); return it == ids_.end() ? -1 : it->second; }
bool KeyMapper::down(int id, const uint8_t* st) const {
    if (id < 0 || id >= (int)codes_.size() || !st) return false;
    for (int c : codes_[id]) if (c >= 0 && c < kKeyStateSize && st[c]) return true;
    return false;
}

/* ------------------------------------------------------------------ expressions */

bool parse_expr(const std::string& expr, int def_thr, std::vector<Term>* out, std::string* err) {
    out->clear();
    size_t p = 0;
    auto fail = [&](const std::string& m) { if (err) *err = m; out->clear(); return false; };
    while (p <= expr.size()) {
        size_t q = expr.find('|', p);
        if (q == std::string::npos) q = expr.size();
        std::string t = expr.substr(p, q - p);
        p = q + 1;
        size_t tb = t.find_first_not_of(" 	"), te = t.find_last_not_of(" 	");
        t = tb == std::string::npos ? std::string() : t.substr(tb, te - tb + 1);
        if (t.empty()) return fail("empty term");
        Term m;
        int thr = def_thr;
        size_t at = t.find('@');
        if (at != std::string::npos) {
            char* e = nullptr;
            long v = std::strtol(t.c_str() + at + 1, &e, 10);
            if (e == t.c_str() + at + 1 || *e || v < 1 || v > 32766) return fail("bad threshold in '" + t + "'");
            thr = (int)v;
            t.resize(at);
        }
        int sign = 0;
        if (!t.empty() && (t.back() == '+' || t.back() == '-')) { sign = t.back() == '+' ? 1 : -1; t.pop_back(); }
        int bi = button_index(t), ai = axis_index(t);
        if (bi >= 0 && !sign && at == std::string::npos) { m.axis = false; m.idx = bi; }
        else if (ai >= 0) { m.axis = true; m.idx = ai; m.sign = sign; m.threshold = thr; }
        else return fail("unknown source '" + t + "'");
        out->push_back(m);
        if (q >= expr.size()) break;
    }
    if (out->empty()) return fail("empty expression");
    return true;
}
bool valid_expr(const std::string& e) { std::vector<Term> t; return parse_expr(e, kDefaultAxisThreshold, &t); }
std::string term_name(const Term& t) {
    if (!t.axis) return kButtons[t.idx];
    return std::string(kAxes[t.idx]) + (t.sign > 0 ? "+" : t.sign < 0 ? "-" : "");
}

std::string describe_term(const Term& t) {
    static const char* bn[kNumButtons] = {"A", "B", "X", "Y", "Back", "Guide", "Start", "L3 (stick click)", "R3 (stick click)", "LB", "RB",
                                          "D-pad up", "D-pad down", "D-pad left", "D-pad right", "Share", "Paddle 1", "Paddle 2",
                                          "Paddle 3", "Paddle 4", "Touchpad"};
    if (!t.axis) return t.idx >= 0 && t.idx < kNumButtons ? bn[t.idx] : "?";
    static const char* axn[4] = {"Left stick", "Left stick", "Right stick", "Right stick"};
    if (t.idx == 4) return "LT";
    if (t.idx == 5) return "RT";
    if (t.idx < 0 || t.idx > 3) return "?";
    bool horiz = (t.idx % 2) == 0;
    const char* dir = horiz ? (t.sign < 0 ? "left" : "right") : (t.sign < 0 ? "up" : "down");
    return std::string(axn[t.idx]) + " " + dir;
}
std::string describe_expr(const std::string& expr) {
    std::vector<Term> terms;
    if (!parse_expr(expr, kDefaultAxisThreshold, &terms) || terms.empty()) return "Unbound";
    std::string out;
    for (size_t i = 0; i < terms.size(); ++i) out += (i ? " / " : "") + describe_term(terms[i]);
    return out;
}

/* ------------------------------------------------------------------ Mapper */

Mapper::Mapper(const Profile& p) {
    auto add = [&](const std::string& name, Ctl c) { ids_[name] = (int)ctl_.size(); ctl_.push_back(std::move(c)); };
    for (auto& kv : p.buttons) {
        Ctl c;
        if (!parse_expr(kv.second, p.axis_threshold, &c.terms)) continue;   // an invalid expression = unbound
        add(kv.first, std::move(c));
    }
    for (auto& kv : p.analogs) {
        Ctl c;
        c.ax = axis_index(kv.second.x);
        c.ay = axis_index(kv.second.y);
        c.dead = (float)std::max(0.0, std::min(0.95, kv.second.deadzone));
        c.sens = (float)kv.second.sensitivity;
        add(kv.first, std::move(c));
    }
}
int Mapper::id(const std::string& c) const { auto it = ids_.find(c); return it == ids_.end() ? -1 : it->second; }

bool Mapper::down(int id, const PadState& s) const {
    if (id < 0 || id >= (int)ctl_.size()) return false;
    for (const Term& t : ctl_[id].terms) {
        if (!t.axis) { if (s.b[t.idx]) return true; continue; }
        int v = s.a[t.idx];
        if (t.sign < 0 ? v < -t.threshold : v > t.threshold) return true;
    }
    return false;
}

void Mapper::stick(int id, const PadState& s, float* ox, float* oy) const {
    *ox = *oy = 0;
    if (id < 0 || id >= (int)ctl_.size()) return;
    const Ctl& c = ctl_[id];
    if (c.ax < 0 || c.ay < 0) return;
    float x = std::max(-1.0f, std::min(1.0f, s.a[c.ax] / 32767.0f));
    float y = std::max(-1.0f, std::min(1.0f, s.a[c.ay] / 32767.0f));
    float mag = std::sqrt(x * x + y * y);
    if (mag <= c.dead) return;
    float scaled = std::min(1.0f, (mag - c.dead) / (1.0f - c.dead));
    float k = scaled / mag;
    *ox = x * k * c.sens;
    *oy = y * k * c.sens;
}

/* ------------------------------------------------------------------ Store operations */

Profile resolve(const Store& s, const std::string& sys, const std::string& game) {
    const bool sw2 = sys == "switch2";   // a Switch 2 game also accepts a Switch profile (the player's older per-game / default one) until it has its own
    const std::string* name = nullptr;
    auto g = s.game_override.find(game);
    bool from_game = false;
    if (!game.empty() && g != s.game_override.end()) { name = &g->second; from_game = true; }
    else { auto d = s.system_default.find(sys); if (d != s.system_default.end()) name = &d->second; }
    auto usable = [&](const std::string* nm, const Profile** out) {
        if (!nm) return false;
        auto it = s.profiles.find(*nm);
        if (it == s.profiles.end()) return false;
        if (it->second.system != sys && !(sw2 && it->second.system == "switch")) return false;
        *out = &it->second;
        return true;
    };
    Profile p;
    const Profile* found = nullptr;
    bool ok = usable(name, &found);
    if (!ok && sw2 && !from_game) {   // no Switch 2 default of its own: the Switch default
        auto d = s.system_default.find("switch");
        if (d != s.system_default.end()) ok = usable(&d->second, &found);
    }
    if (ok) { p = *found; if (sw2) p.system = sys; } else p = default_profile(sys);
    p.port_order = s.port_order;
    return p;
}

Profile& edit_profile(Store& s, const std::string& sys, const std::string& game) {
    std::string name = game.empty() ? sys + "-custom" : "game:" + game;
    auto it = s.profiles.find(name);
    if (it == s.profiles.end()) {
        Profile base = resolve(s, sys, game.empty() ? "" : game);
        base.name = name;
        base.system = sys;
        base.port_order.clear();
        it = s.profiles.emplace(name, base).first;
    }
    if (game.empty()) s.system_default[sys] = name; else s.game_override[game] = name;
    s.stamp = (int64_t)std::time(nullptr);
    return it->second;
}

bool label_layout_active(const Store& s, const std::string& sys, const std::string& game) {
    if (sys != "nes" && sys != "snes") return false;
    Profile p = resolve(s, sys, game);
    Profile d = default_profile(sys);
    return p.buttons["a"] == d.buttons["b"] && p.buttons["b"] == d.buttons["a"] && p.buttons["a"] != p.buttons["b"];
}

bool set_label_layout(Store& s, const std::string& sys, const std::string& game, bool on) {
    if (sys != "nes" && sys != "snes") return false;
    Profile d = default_profile(sys);
    Profile& p = edit_profile(s, sys, game);
    p.buttons["a"] = on ? d.buttons["b"] : d.buttons["a"];   // label layout: Xbox A -> console A, B -> B (X/Y likewise on SNES)
    p.buttons["b"] = on ? d.buttons["a"] : d.buttons["b"];
    if (sys == "snes") { p.buttons["x"] = on ? d.buttons["y"] : d.buttons["x"]; p.buttons["y"] = on ? d.buttons["x"] : d.buttons["y"]; }
    return true;
}

bool set_mapping(Store& s, const std::string& sys, const std::string& game, const std::string& control, const std::string& expr, std::string* err) {
    if (!is_system(sys)) { if (err) *err = "unknown system"; return false; }
    bool known = false;
    for (auto& c : controls_for(sys)) if (c.name == control && !c.analog) known = true;
    if (!known) { if (err) *err = "unknown control"; return false; }
    if (!valid_expr(expr)) { if (err) *err = "invalid source expression"; return false; }
    edit_profile(s, sys, game).buttons[control] = expr;
    return true;
}

bool set_analog(Store& s, const std::string& sys, const std::string& game, const std::string& control, double dz, double sens, std::string* err) {
    if (!is_system(sys)) { if (err) *err = "unknown system"; return false; }
    bool known = false;
    for (auto& c : controls_for(sys)) if (c.name == control && c.analog) known = true;
    if (!known) { if (err) *err = "unknown analog control"; return false; }
    if (dz < 0 || dz > 0.95 || sens < 0.1 || sens > 4) { if (err) *err = "deadzone 0..0.95, sensitivity 0.1..4"; return false; }
    Profile& p = edit_profile(s, sys, game);
    auto& a = p.analogs[control];
    a.deadzone = dz;
    a.sensitivity = sens;
    return true;
}

bool set_key(Store& s, const std::string& sys, const std::string& game, const std::string& control, const std::string& keys, std::string* err) {
    bool known = false;
    for (auto& c : key_controls_for(sys)) if (c.name == control) known = true;
    if (!known) { if (err) *err = "unknown key control"; return false; }
    if (!valid_keys(keys)) { if (err) *err = "invalid key expression"; return false; }
    edit_profile(s, sys, game).keys[control] = keys;
    return true;
}

bool set_rumble(Store& s, const std::string& sys, const std::string& game, bool on, std::string* err) {
    if (sys != "n64") { if (err) *err = "rumble is only available for N64"; return false; }
    edit_profile(s, sys, game).rumble = on;
    return true;
}

bool turbo_supported(const std::string& sys) {
    return sys == "n64" || sys == "retro" || sys == "ps1" || sys == "nes" || sys == "snes";
}
bool is_turbo(const Profile& p, const std::string& control) { return p.turbo.count(control) != 0; }
bool set_turbo(Store& s, const std::string& sys, const std::string& game, const std::string& control, bool on, std::string* err) {
    if (!turbo_supported(sys)) { if (err) *err = "turbo is not supported for this system"; return false; }
    bool known = false;
    for (auto& c : controls_for(sys)) if (c.name == control && !c.analog) known = true;
    if (!known) { if (err) *err = "unknown button"; return false; }
    Profile& p = edit_profile(s, sys, game);
    if (on) p.turbo.insert(control); else p.turbo.erase(control);
    return true;
}

void reset(Store& s, const std::string& sys, const std::string& game) {
    if (game.empty()) {
        auto d = s.system_default.find(sys);
        if (d != s.system_default.end()) { s.profiles.erase(d->second); s.system_default.erase(d); }
    } else {
        auto g = s.game_override.find(game);
        if (g != s.game_override.end()) { s.profiles.erase(g->second); s.game_override.erase(g); }
    }
    s.stamp = (int64_t)std::time(nullptr);
}

void set_port_order(Store& s, const std::vector<std::string>& keys) { s.port_order = keys; s.stamp = (int64_t)std::time(nullptr); }

void PortAssign::start(double now) {
    active_ = true;
    last_ = now;
    keys_.clear();
}

bool PortAssign::press(const std::string& pad_key, double now) {
    if (finished() || pad_key.empty()) return false;
    for (const std::string& k : keys_) if (k == pad_key) return false;   // one port per pad
    keys_.push_back(pad_key);
    last_ = now;
    if ((int)keys_.size() >= kPorts) active_ = false;
    return true;
}

void PortAssign::end() { active_ = false; }

void PortAssign::sync(const std::vector<std::string>& present) {
    std::vector<std::string> kept;
    for (const std::string& k : keys_) if (std::find(present.begin(), present.end(), k) != present.end()) kept.push_back(k);
    keys_.swap(kept);
}

std::vector<std::string> uniquify_keys(std::vector<std::string> keys) {
    for (size_t i = 0; i < keys.size(); ++i) {
        int n = 1;
        std::string base = keys[i];
        for (size_t j = 0; j < i; ++j) if (keys[j] == base || keys[j].rfind(base + "#dup", 0) == 0) ++n;
        if (n > 1) keys[i] = base + "#dup" + std::to_string(n);
    }
    return keys;
}

std::vector<std::string> PortAssign::order(const std::vector<std::string>& all_keys) const {
    std::vector<std::string> out = keys_;
    for (const std::string& k : all_keys)
        if (std::find(keys_.begin(), keys_.end(), k) == keys_.end()) out.push_back(k);
    return out;
}

std::vector<int> order_pads(const std::vector<std::string>& order, const std::vector<std::string>& keys) {
    std::vector<int> out;
    std::vector<bool> used(keys.size(), false);
    auto guid = [](const std::string& k) { return k.substr(0, k.find('#')); };
    for (const std::string& want : order) {
        int hit = -1;
        for (size_t i = 0; i < keys.size() && hit < 0; i++) if (!used[i] && keys[i] == want) hit = (int)i;
        for (size_t i = 0; i < keys.size() && hit < 0; i++) if (!used[i] && guid(keys[i]) == guid(want)) hit = (int)i;
        if (hit >= 0) { used[hit] = true; out.push_back(hit); }
    }
    for (size_t i = 0; i < keys.size(); i++) if (!used[i]) out.push_back((int)i);
    return out;
}

/* ------------------------------------------------------------------ JSON (small, enough for our own files) */

namespace {

typedef json::Value J;   // shared reader/writer (json.h)

bool jparse(const std::string& text, J* out) { return json::parse(text, out, json::ParseOptions{64, true}); }

void write_profile(std::ostringstream& o, const Profile& p, const char* ind) {
    o << ind << "{\"system\":" << json::quote(p.system) << ",\"axis_threshold\":" << p.axis_threshold << ",\n" << ind << " \"buttons\":{";
    bool first = true;
    for (auto& kv : p.buttons) { o << (first ? "" : ",") << json::quote(kv.first) << ":" << json::quote(kv.second); first = false; }
    o << "},\n" << ind << " \"analogs\":{";
    first = true;
    for (auto& kv : p.analogs) {
        o << (first ? "" : ",") << json::quote(kv.first) << ":{\"x\":" << json::quote(kv.second.x) << ",\"y\":" << json::quote(kv.second.y)
          << ",\"deadzone\":" << fmt_num(kv.second.deadzone) << ",\"sensitivity\":" << fmt_num(kv.second.sensitivity) << "}";
        first = false;
    }
    o << "},\n" << ind << " \"keys\":{";
    first = true;
    for (auto& kv : p.keys) { o << (first ? "" : ",") << json::quote(kv.first) << ":" << json::quote(kv.second); first = false; }
    o << "}" << (p.rumble ? ",\"rumble\":true" : "");
    if (!p.turbo.empty()) {
        o << ",\"turbo\":[";
        first = true;
        for (auto& t : p.turbo) { o << (first ? "" : ",") << json::quote(t); first = false; }
        o << "]";
    }
    o << "}";
}

bool read_profile(const J& j, const std::string& name, Profile* p) {
    if (j.type != J::Object) return false;
    const J* sys = j.get("system");
    if (!sys || sys->type != J::String || !is_system(sys->s)) return false;
    *p = default_profile(sys->s);   // missing entries fall back to the default (forward compatible)
    p->name = name;
    if (const J* t = j.get("axis_threshold")) if (t->type == J::Number && t->n >= 1 && t->n <= 32766) p->axis_threshold = (int)t->n;
    if (const J* b = j.get("buttons")) if (b->type == J::Object)
        for (auto& kv : b->o) if (kv.second.type == J::String && valid_expr(kv.second.s)) p->buttons[kv.first] = kv.second.s;
    if (const J* k = j.get("keys")) if (k->type == J::Object)
        for (auto& kv : k->o) if (kv.second.type == J::String && valid_keys(kv.second.s)) for (auto& c : key_controls_for(p->system)) if (c.name == kv.first) p->keys[kv.first] = kv.second.s;
    if (const J* r = j.get("rumble")) if (r->type == J::Bool && p->system == "n64") p->rumble = r->b;
    if (const J* t = j.get("turbo")) if (t->type == J::Array && turbo_supported(p->system))
        for (auto& e : t->a) if (e.type == J::String) for (auto& c : controls_for(p->system)) if (c.name == e.s && !c.analog) p->turbo.insert(e.s);
    if (const J* a = j.get("analogs")) if (a->type == J::Object)
        for (auto& kv : a->o) {
            if (kv.second.type != J::Object) continue;
            Analog an = p->analogs.count(kv.first) ? p->analogs[kv.first] : Analog{};
            if (auto* x = kv.second.get("x")) if (x->type == J::String && (x->s.empty() || axis_index(x->s) >= 0)) an.x = x->s;
            if (auto* y = kv.second.get("y")) if (y->type == J::String && (y->s.empty() || axis_index(y->s) >= 0)) an.y = y->s;
            if (auto* d = kv.second.get("deadzone")) if (d->type == J::Number && d->n >= 0 && d->n <= 0.95) an.deadzone = d->n;
            if (auto* sn = kv.second.get("sensitivity")) if (sn->type == J::Number && sn->n >= 0.1 && sn->n <= 4) an.sensitivity = sn->n;
            p->analogs[kv.first] = an;
        }
    return true;
}

void read_strs(const J* a, std::vector<std::string>* out) {
    if (a && a->type == J::Array) for (auto& e : a->a) if (e.type == J::String) out->push_back(e.s);
}

}  // namespace

std::string profile_to_json(const Profile& p) {
    std::ostringstream o;
    o << "{\"version\":1,\"name\":" << json::quote(p.name) << ",\"port_order\":[";
    for (size_t i = 0; i < p.port_order.size(); i++) o << (i ? "," : "") << json::quote(p.port_order[i]);
    o << "],\n\"profile\":\n";
    write_profile(o, p, "");
    o << "}\n";
    return o.str();
}

bool profile_from_json(const std::string& json, Profile* out) {
    J r;
    if (!jparse(json, &r) || r.type != J::Object) return false;
    const J* pj = r.get("profile");
    std::string name = r.get("name") && r.get("name")->type == J::String ? r.get("name")->s : "";
    Profile p;
    if (!pj || !read_profile(*pj, name, &p)) return false;
    read_strs(r.get("port_order"), &p.port_order);
    *out = p;
    return true;
}

std::string to_json(const Store& s) {
    std::ostringstream o;
    o << "{\"version\":1,\"stamp\":" << s.stamp << ",\n\"port_order\":[";
    for (size_t i = 0; i < s.port_order.size(); i++) o << (i ? "," : "") << json::quote(s.port_order[i]);
    o << "],\n\"system_default\":{";
    bool f = true;
    for (auto& kv : s.system_default) { o << (f ? "" : ",") << json::quote(kv.first) << ":" << json::quote(kv.second); f = false; }
    o << "},\n\"game_override\":{";
    f = true;
    for (auto& kv : s.game_override) { o << (f ? "" : ",") << json::quote(kv.first) << ":" << json::quote(kv.second); f = false; }
    o << "},\n\"profiles\":{";
    f = true;
    for (auto& kv : s.profiles) { o << (f ? "\n" : ",\n") << json::quote(kv.first) << ":\n"; write_profile(o, kv.second, " "); f = false; }
    o << "}}\n";
    return o.str();
}

bool from_json(const std::string& json, Store* out) {
    J r;
    if (!jparse(json, &r) || r.type != J::Object) return false;
    Store s;
    if (auto* t = r.get("stamp")) if (t->type == J::Number) s.stamp = (int64_t)t->n;
    read_strs(r.get("port_order"), &s.port_order);
    if (auto* sd = r.get("system_default")) if (sd->type == J::Object) for (auto& kv : sd->o) if (kv.second.type == J::String && is_system(kv.first)) s.system_default[kv.first] = kv.second.s;
    if (auto* go = r.get("game_override")) if (go->type == J::Object) for (auto& kv : go->o) if (kv.second.type == J::String) s.game_override[kv.first] = kv.second.s;
    if (auto* pr = r.get("profiles")) if (pr->type == J::Object)
        for (auto& kv : pr->o) { Profile p; if (read_profile(kv.second, kv.first, &p)) s.profiles[kv.first] = p; }
    *out = s;
    return true;
}

/* ------------------------------------------------------------------ files */

AnalogOut clamp_analog(AnalogTarget target, double deadzone, double sensitivity) {
    AnalogOut o;
    o.deadzone = std::min(0.95, std::max(0.0, deadzone));
    switch (target) {
        case AnalogTarget::N64Run: o.sensitivity = std::min(4.0, std::max(0.1, sensitivity)); break;
        case AnalogTarget::Lichii: o.sensitivity = std::min(1.5, std::max(0.25, sensitivity)); break;
        default: o.sensitivity = 1.0; break;
    }
    return o;
}

static std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
static bool spit(const fs::path& p, const std::string& t) {
    return hubcfg::write_file(p, t, false);   // durable: flush + one atomic replace, destination untouched on failure
}
static fs::path store_path(const std::string& dir) { return fs::u8path(dir) / "controls.json"; }

bool load_store(const std::string& userdata, const std::string& vault, Store* out) {
    Store a, b;
    bool ha = !userdata.empty() && from_json(slurp(store_path(userdata)), &a);
    bool hb = !vault.empty() && from_json(slurp(store_path(vault)), &b);
    if (ha && hb) *out = b.stamp > a.stamp ? b : a;
    else if (ha) *out = a;
    else if (hb) *out = b;
    else { *out = Store{}; return false; }
    return true;
}

bool save_store(const Store& s, const std::string& userdata, const std::string& vault) {
    std::string j = to_json(s);
    bool ok = true;
    if (!userdata.empty()) ok = spit(store_path(userdata), j) && ok;
    if (!vault.empty()) ok = spit(store_path(vault), j) && ok;
    return ok;
}

bool write_profile_file(const std::string& path, const Profile& p) { return spit(fs::u8path(path), profile_to_json(p)); }
bool read_profile_file(const std::string& path, Profile* out) { return profile_from_json(slurp(fs::u8path(path)), out); }

}  // namespace hubctl
