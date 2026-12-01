#include "json.h"
#include "game_settings.h"

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <set>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <atomic>
#include <chrono>
#include <thread>

namespace fs = std::filesystem;

namespace hub {
namespace gs {

unsigned sys_bit(System s) { return 1u << (unsigned)s; }

namespace {

const unsigned N64 = 1u << (unsigned)System::N64;
const unsigned GB = (1u << (unsigned)System::GB) | (1u << (unsigned)System::GBC);
const unsigned GBA = 1u << (unsigned)System::GBA;
const unsigned NDS = 1u << (unsigned)System::NDS;
const unsigned GC = 1u << (unsigned)System::GC;
const unsigned PS1 = 1u << (unsigned)System::PS1;
const unsigned N3DS = 1u << (unsigned)System::N3DS;
const unsigned WIIU = 1u << (unsigned)System::WiiU;
const unsigned PS2 = 1u << (unsigned)System::PS2;
const unsigned NES = 1u << (unsigned)System::NES;
const unsigned SNES = 1u << (unsigned)System::SNES;
const unsigned PSP = 1u << (unsigned)System::PSP;
const unsigned SWITCH = 1u << (unsigned)System::Switch;
const unsigned WII = 1u << (unsigned)System::Wii;
const unsigned ALL = N64 | GB | GBA | NDS | PS1 | GC | N3DS | WIIU | PS2 | NES | SNES | PSP | SWITCH | WII;

Option mk(const char* key, const char* label, const char* group, unsigned sys, Kind k, Scope sc, const char* def,
          std::vector<Choice> ch = {}) {
    Option o;
    o.key = key; o.label = label; o.group = group; o.systems = sys; o.kind = k; o.scope = sc; o.def = def;
    o.choices = std::move(ch);
    return o;
}

std::vector<Option> build() {
    using S = Scope; using K = Kind;
    std::vector<Option> v;
    // help(): the one-sentence tip for the option just added (shown on hover and controller focus). Plain words, what the player will notice.
    auto help = [&v](const char* t) { v.back().help = t; };
    v.push_back(mk("fullscreen", "Fullscreen", "Video", ALL, K::Bool, S::Visual, "false"));
    v.push_back(mk("volume", "Volume", "Audio", ALL, K::Choice, S::Visual, "100",
                   {{"0", "0% (silent)"}, {"10", "10%"}, {"20", "20%"}, {"30", "30%"}, {"40", "40%"}, {"50", "50%"}, {"60", "60%"},
                    {"70", "70%"}, {"80", "80%"}, {"90", "90%"}, {"100", "100%"}}));

    // ---- N64 (GLideN64 via n64run)
    v.push_back(mk("n64.res", "Internal resolution", "Video", N64, K::Choice, S::Visual, "0",
                   {{"0", "Match window"}, {"1", "1x native"}, {"2", "2x"}, {"3", "3x"}, {"4", "4x"}, {"6", "6x"}}));
    v.push_back(mk("n64.aspect", "Aspect ratio", "Video", N64, K::Choice, S::Visual, "4:3",
                   {{"4:3", "4:3"}, {"stretch", "Stretch to window"}, {"16:9", "16:9 (stretched)"},
                    {"widescreen", "Widescreen (adjust to window)"}}));
    v.push_back(mk("n64.aa", "Anti-aliasing (MSAA)", "Video", N64, K::Choice, S::Visual, "0",
                   {{"0", "Off"}, {"2", "2x"}, {"4", "4x"}, {"8", "8x"}, {"16", "16x"}}));
    help("Smooths jagged edges; higher values need a stronger graphics card.");
    v.push_back(mk("n64.fxaa", "FXAA", "Video", N64, K::Bool, S::Visual, "false"));
    help("Smooths jagged edges on any graphics card, but the picture gets a little softer.");
    v.push_back(mk("n64.texfilter", "Texture filtering", "Video", N64, K::Choice, S::Visual, "3point",
                   {{"3point", "3-point (N64 look)"}, {"bilinear", "Bilinear"}}));
    help("3-point blends textures like a real N64, while Bilinear looks a little smoother.");
    v.push_back(mk("n64.texpack", "Texture pack folder", "Video", N64, K::Text, S::Visual, ""));
    // Framebuffer emulation changes what lands in RDRAM (and the lockstep hash): locked online.
    v.push_back(mk("n64.fb_emulation", "Framebuffer emulation", "Advanced", N64, K::Choice, S::Locked, "default",
                   {{"default", "Default"}, {"on", "On"}, {"off", "Off"}}));
    help("Needed for effects that reuse the picture, such as some pause screens and motion blur.");
    v.push_back(mk("n64.copy_color", "Copy color buffer to RDRAM", "Advanced", N64, K::Choice, S::Locked, "default",
                   {{"default", "Default"}, {"off", "Off"}, {"sync", "Synchronous"}, {"async", "Asynchronous"}}));
    help("Lets a game read back its own picture, which a few games need for effects such as pause screen backgrounds.");
    v.push_back(mk("n64.copy_depth", "Copy depth buffer to RDRAM", "Advanced", N64, K::Choice, S::Locked, "default",
                   {{"default", "Default"}, {"off", "Off"}, {"sw", "Software"}, {"fast", "Fast"}}));
    help("Lets a game see what is in front of what, which a few games need for effects such as sun glare.");

    // ---- Game Boy / GBC / GBA / DS (retrorun)
    v.push_back(mk("scale.filter", "Screen scaling", "Video", GB | GBA | NDS | PS1 | NES | SNES, K::Choice, S::Visual, "auto",
                   {{"auto", "Automatic"}, {"nearest", "Sharp pixels"}, {"linear", "Smooth"}}));
    v.push_back(mk("scale.integer", "Integer scaling", "Video", GB | GBA | NES | SNES, K::Bool, S::Visual, "true"));
    help("Enlarges the picture only by whole steps so every pixel is the same size, which can leave a border around it.");
    v.push_back(mk("fx.filter", "Screen filter", "Video", GB | GBA | NDS | PS1 | NES | SNES, K::Choice, S::Visual, "off",
                   {{"off", "Off"}, {"crt", "CRT"}, {"lcd", "LCD grid"}, {"dmg", "Game Boy green"}, {"sharp", "Sharp bilinear"}}));
    v.push_back(mk("fx.bezel", "Console frame (bezel)", "Video", GB | GBA | NDS | PS1 | NES | SNES, K::Bool, S::Visual, "false"));
    // Offline only (retrorun refuses both online). Auto run-ahead = 1 frame on NES/SNES/GB/GBC/GBA; rewind is automatic per system.
    // Group "Emulation" (shown under Gameplay): only the heading changed (it was "Video"); the keys and stored values are the same.
    v.push_back(mk("play.runahead", "Run-ahead (less input lag)", "Emulation", GB | GBA | NES | SNES | NDS | PS1, K::Choice, S::Visual, "off",
                   {{"off", "Off"}, {"1", "1 frame"}, {"2", "2 frames"}, {"auto", "Auto"}}));
    help("Makes the game answer your buttons a frame or two sooner, using more of your PC; offline only.");
    v.push_back(mk("play.rewind", "Rewind (offline only)", "Emulation", GB | GBA | NES | SNES | NDS | PS1, K::Choice, S::Visual, "auto",
                   {{"auto", "Automatic"}, {"off", "Off"}}));
    v.push_back(mk("gb.color", "Color correction", "Color", GB | GBA, K::Choice, S::Visual, "auto",
                   {{"auto", "Core default"}, {"off", "Off"}, {"on", "On"}}));
    help("Shows softer, less vivid colors, like the console's own screen.");
    v.push_back(mk("ds.layout", "Screen layout", "Video", NDS, K::Choice, S::Visual, "top-bottom",
                   {{"top-bottom", "Top / bottom"}, {"left-right", "Side by side"},
                    {"largescreen-top", "Large top screen"}, {"hybrid-top", "Hybrid"}}));
    // ---- NES (Nestopia UE) / SNES (Snes9x) through retrorun. Region changes the frame rate and timing: synced online.
    v.push_back(mk("nes.region", "Video standard", "Emulation", NES, K::Choice, S::Sync, "auto",
                   {{"auto", "Automatic (from the game)"}, {"ntsc", "NTSC (60 Hz)"}, {"pal", "PAL (50 Hz)"}}));
    help("NTSC runs at 60 frames a second and PAL at 50, and Automatic uses the one the game was made for.");
    v.push_back(mk("snes.region", "Video standard", "Emulation", SNES, K::Choice, S::Sync, "auto",
                   {{"auto", "Automatic (from the game)"}, {"ntsc", "NTSC (60 Hz)"}, {"pal", "PAL (50 Hz)"}}));
    help("NTSC runs at 60 frames a second and PAL at 50, and Automatic uses the one the game was made for.");
    v.push_back(mk("snes.multitap", "Multitap (3-4 players)", "Controls", SNES, K::Choice, S::Sync, "auto",
                   {{"auto", "Automatic (3+ controllers)"}, {"off", "Off"}, {"on", "On"}}));
    // ---- PlayStation (retrorun + Beetle PSX, software renderer)
    v.push_back(mk("ps1.res", "Internal resolution", "Video", PS1, K::Choice, S::Visual, "1x(native)",
                   {{"1x(native)", "1x native"}, {"2x", "2x"}, {"4x", "4x"}, {"8x", "8x"}}));
    v.push_back(mk("ps1.widescreen", "Widescreen hack", "Video", PS1, K::Bool, S::Visual, "false"));
    v.push_back(mk("ps1.multitap", "Multitap (3-4 players)", "Controls", PS1, K::Choice, S::Sync, "auto",
                   {{"auto", "Automatic (3+ controllers)"}, {"off", "Off"}, {"on", "On"}}));
    v.push_back(mk("ps1.memcard2", "Memory card 2", "Saves", PS1, K::Bool, S::Locked, "false"));   // <game>.1.mcr in the vault battery folder; offline only (online it stays off)
    // Results-changing: the host's value goes to guests.
    v.push_back(mk("gb.hardware", "Game Boy hardware", "Emulation", GB, K::Choice, S::Sync, "auto",
                   {{"auto", "Automatic"}, {"dmg", "Game Boy"}, {"cgb", "Game Boy Color"}, {"agb", "Game Boy Advance"}}));
    v.push_back(mk("gba.skip_bios", "Skip BIOS intro", "Emulation", GBA, K::Bool, S::Sync, "false"));

    // ---- GameCube (Dolphin), 3DS (Azahar), Wii U (Cemu)
    v.push_back(mk("gc.res", "Internal resolution", "Video", GC, K::Choice, S::Visual, "2",
                   {{"1", "1x native"}, {"2", "2x"}, {"3", "3x"}, {"4", "4x"}, {"5", "5x"}, {"6", "6x"}}));
    v.push_back(mk("gc.widescreen", "Widescreen hack", "Video", GC, K::Bool, S::Visual, "false"));
    // ---- Wii (Dolphin)
    v.push_back(mk("wii.res", "Internal resolution", "Video", WII, K::Choice, S::Visual, "2",
                   {{"1", "1x native"}, {"2", "2x"}, {"3", "3x"}, {"4", "4x"}, {"5", "5x"}, {"6", "6x"}}));
    v.push_back(mk("wii.aspect", "Aspect ratio", "Video", WII, K::Choice, S::Visual, "16:9",
                   {{"16:9", "16:9 widescreen"}, {"4:3", "4:3 standard"}}));
    help("Sets the Wii's own TV aspect ratio (most Wii games support true 16:9 widescreen).");
    v.push_back(mk("wii.controller", "Controller mode", "Controls", WII, K::Choice, S::Visual, "auto",
                   {{"auto", "Automatic"}, {"nunchuk", "Wii Remote + Nunchuk"}, {"sideways", "Sideways Wii Remote"},
                    {"classic", "Classic Controller"}, {"gc", "GameCube Controller"}}));
    help("Automatic picks the best layout per game (for example Classic Controller for Mario Kart Wii and Brawl, Sideways for 2D platformers, and Wii Remote + Nunchuk for the rest).");
    v.push_back(mk("3ds.res", "Resolution", "Video", N3DS, K::Choice, S::Visual, "1",
                   {{"1", "1x native"}, {"2", "2x"}, {"3", "3x"}, {"4", "4x"}, {"5", "5x"}, {"6", "6x"}}));
    v.push_back(mk("3ds.layout", "Screen layout", "Video", N3DS, K::Choice, S::Visual, "default",
                   {{"default", "Default"}, {"single", "Single screen"}, {"large", "Large screen"},
                    {"side", "Side by side"}, {"hybrid", "Hybrid"}}));
    v.push_back(mk("wiiu.graphic_packs", "Graphic packs", "Video", WIIU, K::Bool, S::Visual, "true"));
    // Written into Cemu's per-game profile (gameProfiles\<title id>.ini) for the session and put back afterwards.
    v.push_back(mk("wiiu.cpu_mode", "CPU mode", "Emulation", WIIU, K::Choice, S::Visual, "game",
                   {{"game", "Cemu's profile for this game"}, {"single-interp", "Single-core interpreter"}, {"single-rec", "Single-core recompiler"},
                    {"dual-rec", "Dual-core recompiler"}, {"triple-rec", "Triple-core recompiler"}}));
    help("How Cemu runs the console's processor: more cores run faster, but a few games only work on one core.");
    // What Cemu's player 1 (controller0.xml) is when RetroHub manages Cemu's controls (hubemu::cemu_player1; a user's own Cemu with "Let RetroHub manage
    // Wii U controls" off keeps its own). "auto" = a Pro Controller for the few games whose GamePad screen menus are worked by touch (Twilight Princess HD:
    // items and map; hubemu::cemu_prefers_pro, by title id, disc serial or catalog id), the GamePad for the rest.
    v.push_back(mk("wiiu.p1_controller", "Player 1 controller", "Controls", WIIU, K::Choice, S::Visual, "auto",
                   {{"auto", "Automatic"}, {"gamepad", "Wii U GamePad"}, {"pro", "Wii U Pro Controller"}}));
    help("When RetroHub manages Wii U controls, Automatic uses a Pro Controller for games such as Twilight Princess HD whose GamePad menus need a touch screen, and the GamePad for the rest.");
    // ---- PlayStation 2 (PCSX2)
    v.push_back(mk("ps2.res", "Internal resolution", "Video", PS2, K::Choice, S::Visual, "2",
                   {{"1", "1x native"}, {"2", "2x"}, {"3", "3x"}, {"4", "4x"}, {"6", "6x"}, {"8", "8x"}}));
    v.push_back(mk("ps2.renderer", "Graphics API", "Video", PS2, K::Choice, S::Visual, "auto",
                   {{"auto", "Automatic"}, {"vulkan", "Vulkan"}, {"dx12", "Direct3D 12"}, {"dx11", "Direct3D 11"}}));
    help("How PCSX2 talks to your graphics card; if a game looks wrong or crashes, try another one.");
    v.push_back(mk("ps2.widescreen", "Widescreen patches", "Video", PS2, K::Bool, S::Visual, "false"));
    // ---- PlayStation Portable (PPSSPP): InternalResolution of ppsspp.ini ([Graphics], 1 = 1x PSP screen)
    v.push_back(mk("psp.res", "Internal resolution", "Video", PSP, K::Choice, S::Visual, "2",
                   {{"1", "1x native (480x272)"}, {"2", "2x"}, {"3", "3x"}, {"4", "4x"}, {"5", "5x"}, {"6", "6x"}, {"8", "8x"}}));
    // ---- Nintendo Switch / Switch 2 (Lichii): [Renderer] keys of Lichii's qt-config.ini (lichii.h). resolution_setup index: 3 = 1x (720p docked).
    v.push_back(mk("switch.res", "Resolution", "Video", SWITCH, K::Choice, S::Visual, "3",
                   {{"1", "0.5x (faster)"}, {"2", "0.75x"}, {"3", "1x native"}, {"5", "1.5x"}, {"6", "2x"}, {"7", "3x"}, {"8", "4x"}}));
    // Lichii build 88 FSR3 frame generation (off by default in Lichii): a 30 fps game shown at 60 (2x) or more.
    v.push_back(mk("switch.framegen", "Frame generation (FSR3)", "Video", SWITCH, K::Choice, S::Visual, "off",
                   {{"off", "Off"}, {"2", "2x (30 to 60 fps)"}, {"3", "3x"}, {"4", "4x"}}));
    help("Adds in-between frames so a 30 fps game looks like 60 or more, with small glitches around fast motion; Fritchii does not use it.");
    // Lichii frame pacing (frame_pacing_mode): a game running between 30 and 60 fps is shown unevenly on a 60 / 120 Hz screen (each
    // frame held for 3 or 4 refreshes), which reads as micro-stutter; a steady 30 is perfectly even, and "Smooth 60" doubles that
    // steady 30 with FSR3 frame generation (it overrides the frame generation setting above; it keeps the game at 30 real frames even
    // where it could run 60 on its own).
    v.push_back(mk("switch.pacing", "Frame pacing", "Video", SWITCH, K::Choice, S::Visual, "lichii",
                   {{"lichii", "Use Lichii's setting"}, {"auto", "As fast as it runs"}, {"30", "Steady 30 fps"}, {"60", "Steady 60 fps"},
                    {"smooth60", "Smooth 60 (steady 30 + frame generation)"}}));
    help("A steady 30 or 60 shows every frame for the same time, which removes the small stutter of a game that swings between the two.");
    v.push_back(mk("switch.vsync", "VSync", "Video", SWITCH, K::Choice, S::Visual, "fifo",
                   {{"fifo", "On (FIFO)"}, {"mailbox", "Mailbox (low latency)"}, {"off", "Off (may tear)"}}));
    help("On waits for your screen so the picture never tears, Mailbox reacts a little faster, and Off is fastest but the picture may tear.");
    // use_asynchronous_shaders: a shader the game has not used before is built in the background instead of freezing the game (less stutter
    // the first time a place or effect shows up; the thing may appear a few frames late). "lichii" leaves whatever is set inside Lichii.
    v.push_back(mk("switch.async_shaders", "Asynchronous shaders (less stutter)", "Video", SWITCH, K::Choice, S::Visual, "on",
                   {{"on", "On"}, {"off", "Off"}, {"lichii", "Use Lichii's setting"}}));
    help("Prepares new effects in the background so the game stutters less, though an effect can show up a moment late.");
    // gpu_accuracy (Lichii: Low 0 / High 1, its default High). Measured 2026-11-06 on Ocarina of Time (Switch 2), i9-14900K + RTX 3090 Ti,
    // Kokiri Forest gameplay: High ~30 fps, Low ~40 fps. CPU accuracy Unsafe, CPU clock Boost, fence Immediate, reactive flushing off and
    // DMA Unsafe added nothing on top of Low, so only this is exposed. "lichii" leaves whatever is set inside Lichii.
    v.push_back(mk("switch.gpu_accuracy", "GPU accuracy", "Video", SWITCH, K::Choice, S::Visual, "low",
                   {{"low", "Low (faster)"}, {"high", "High (more accurate, slower)"}, {"lichii", "Use Lichii's setting"}}));
    help("Low is faster, while High draws some effects more correctly but can cost a lot of speed.");
    // (Since build 130 the cache is lichii-cache.v2.bin + .driver.bin per title, an old vulkan.fork-v5x.bin is converted once; build 177 reuses it as is.)
    // Lichii builds only the cached shaders recent sessions used at start (at most 3000 without a used-list); the rest are built in the background or
    // when first needed, which hitches. "all" writes [Renderer] build_all_cached_shaders=true into Lichii's qt-config.ini (hubemu::lichii_ini_launch; build 160 removed the EDEN_NX2_PRELOAD_ALL_PIPELINES variable; Lichii caps it at a quarter of RAM): every cached shader is built at start (about
    // 0.45 MB of driver memory each, ~19 GB for a 43k cache). "auto" does that on PCs with 60 GiB or more of RAM (a "64 GB" PC reports ~63.7 GiB);
    // until 1.40.3 it was 30 GiB, which on a 32 GB PC meant ~19 GB of driver memory and, after a Lichii update, ~27 minutes before the first frame.
    // Longer help (docs/EMULATORS.md): "All loads every shader Lichii has cached when the game starts: a longer start and more memory, fewer hitches. Auto does this on PCs with
    // 64 GB of RAM or more." Lichii only: Fritchii v5.8.4 prepares shaders itself and gets no key. The key is written on every launch (true or false), so "recent" resets a stale true.
    // Default "recent" since 1.40.4 (the owner's call: a full preload of a big cache took minutes and filled a 32 GB PC's memory); "auto" stays a choice.
    v.push_back(mk("switch.preload_shaders", "Shaders at start", "Video", SWITCH, K::Choice, S::Visual, "recent",
                   {{"auto", "Auto"}, {"all", "All cached shaders"}, {"recent", "Recently used"}}));
    help("All gets every saved shader ready when the game starts, for fewer hitches but a longer start and more memory, and Auto does this on PCs with 64 GB of RAM or more.");
    // "Faster GPU reads" (default on): sets EDEN_NX2_NO_REACTIVE=1 for every Lichii-family launch (hubemu::lichii_fast_reads, lichii.cpp). Lichii build 125+ (still read in build 177) drops
    // its read traps on Switch 2 programs, so a CPU read of GPU-written memory no longer waits for the whole GPU (Ocarina of Time fell from ~60 to ~17 fps in
    // places; upstream Lichii issues #944 and #416). Rarely a CPU read can see stale data. Lichii's own use_reactive_flushing is left alone.
    // Longer help (docs/EMULATORS.md): "Lichii skips waiting for the GPU when a game reads back graphics memory. Much faster in parts of Ocarina of Time. Rarely a small glitch: turn
    // it off if something looks wrong." Read by the launch only, never written to Lichii's ini.
    v.push_back(mk("switch.fast_reads", "Faster GPU reads", "Video", SWITCH, K::Choice, S::Visual, "on",
                   {{"on", "On"}, {"off", "Off"}}));
    help("Much faster in parts of some games such as Ocarina of Time, with a rare small glitch, so turn it off if something looks wrong.");
    // "Frames ahead": EDEN_NX2_FRAMES_AHEAD for the launch (hubemu::lichii_frames_ahead, lichii.cpp). Lichii (Switch 2 programs) lets the CPU run this many frames ahead of the GPU; Lichii's own per-title
    // default is 0 for Donkey Kong Bananza (about 30 fps) and 1 for Ocarina of Time; Lichii issue #1419 measured 1 taking Bananza to about 60 fps (GPU fence Default; RetroHub never writes a fence key).
    // "auto" = 1 for Bananza (040074A01BF12000), and for every other game the variable is NOT set (Lichii keeps its per-title default). 0 / 1 / 2 are sent as chosen.
    v.push_back(mk("switch.frames_ahead", "Frames ahead (smoother on some games)", "Video", SWITCH, K::Choice, S::Visual, "auto",
                   {{"auto", "Auto"}, {"0", "0"}, {"1", "1"}, {"2", "2"}}));
    help("A higher number can make some games run smoother, and Auto uses a known good value for each game.");
    // Which program plays a Switch game: Lichii (default), Fritchii (Frizti's Ocarina-of-Time fork of Lichii, opt-in, RetroHub's own download), Hookshot or Longshot (experimental native
    // PC builds RetroHub makes from the player's own Ocarina of Time; that game only). A chosen native build that is not built never falls back quietly: Play asks (build it / Lichii this time).
    // Shown ONLY for that game (settings_games_ui.cpp); offline only, ignored by online / sync code.
    // v1.37.0 stored "auto" (= Hookshot); it is no longer a choice, so loading / merging / resolving drops it and the default (Lichii) applies.
    v.push_back(mk("switch.runner", "Plays with", "Emulation", SWITCH, K::Choice, S::Visual, "lichii",
                   {{"lichii", "Lichii (emulator)"}, {"fritchii", "Fritchii (made for Ocarina of Time)"}, {"hookshot", "Hookshot (native)"}, {"longshot", "Longshot (native)"}}));
    help("Which program runs the game: Lichii is the usual emulator, Fritchii is made for Ocarina of Time, and Hookshot and Longshot are PC versions built from your own copy.");
    // Fritchii v5.8.4 Ocarina of Time options (keys and enum values unchanged since v5.7) (hubemu::fritchii_oot_keys, lichii.cpp): written to Fritchii's qt-config.ini [Renderer] before launch, only for a value the player chose.
    // "default" writes nothing, so Fritchii keeps its own value (a key an earlier launch wrote gets "key\default=true", so Fritchii's own value applies again). Shown only for Ocarina of Time played with Fritchii (settings_games_ui.cpp).
    // Help text: "Above 60 fps at normal game speed. Experimental: some scenes may misbehave. The cap never goes above your screen's refresh rate." (Option has no help field; see docs/EMULATORS.md.)
    v.push_back(mk("switch.oot_high_refresh", "High refresh rate (experimental)", "Video", SWITCH, K::Choice, S::Visual, "default",
                   {{"default", "Fritchii's setting"}, {"on", "On"}, {"off", "Off"}}));
    v.push_back(mk("switch.oot_refresh_cap", "High refresh rate limit", "Video", SWITCH, K::Choice, S::Visual, "default",
                   {{"default", "Fritchii's setting"}, {"display", "Screen refresh rate"}, {"90", "90 fps"}, {"120", "120 fps"}, {"144", "144 fps"}, {"165", "165 fps"}}));
    v.push_back(mk("switch.oot_aa", "Anti-aliasing", "Video", SWITCH, K::Choice, S::Visual, "default",
                   {{"default", "Fritchii's setting"}, {"game", "Game's own"}, {"nosharp", "Game's own, no sharpening"}, {"fsr3", "AMD FSR 3.1"}, {"fsr4", "AMD FSR 4 (AMD GPUs only, otherwise FSR 3.1)"}}));
    // Damaged-file repair (hub::nuprepair, nup_repair.h): before a .nup game starts in Lichii or Fritchii, RetroHub puts an intact sibling file of the same copy in
    // the emulator's LayeredFS mod folder for every game file whose first bytes are zeroed (the Water Temple walls of some Ocarina of Time copies). Anything but "off" is on.
    // Help text: "RetroHub fills in the files of a damaged copy with a matching intact file from the same copy, for example the Water Temple walls in some Ocarina of Time
    // copies. Off: the game gets its files as they are." (Option has no help field, so it lives here and in docs/EMULATORS.md.) The game file itself is never changed.
    v.push_back(mk("switch.repair_damaged", "Repair damaged game files", "Emulation", SWITCH, K::Choice, S::Visual, "on",
                   {{"on", "On"}, {"off", "Off"}}));
    return v;
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

// ---- JSON via the shared reader (json.h): {"a":{"k":"v"},...} strings only
void jesc(std::string& o, const std::string& s) { o += json::quote(s); }

// An object whose values are all strings -> Values; false for anything else.
bool to_flat(const json::Value& v, Values* o) {
    if (v.type != json::Value::Object) return false;
    for (const auto& kv : v.o) {
        if (kv.second.type != json::Value::String) return false;
        (*o)[kv.first] = kv.second.s;
    }
    return true;
}
bool to_nested(const json::Value& v, std::map<std::string, Values>* o) {
    if (v.type != json::Value::Object) return false;
    for (const auto& kv : v.o) {
        Values f;
        if (!to_flat(kv.second, &f)) return false;
        (*o)[kv.first] = f;
    }
    return true;
}

const char* sys_name(System s) { return system_short(s); }

std::atomic<int64_t> g_clock{0};
int64_t stamp_now() { int64_t c = g_clock.load(); return c ? c : (int64_t)std::time(nullptr); }

void put_group(std::string& o, const char* name, const std::map<std::string, Values>& m, const std::map<std::string, int64_t>& st, const std::string& pfx) {
    o += "  "; jesc(o, name); o += ": {";
    std::set<std::string> keys;
    for (auto& kv : m) if (!kv.second.empty()) keys.insert(kv.first);
    for (auto& kv : st) if (kv.first.compare(0, pfx.size(), pfx) == 0) keys.insert(kv.first.substr(pfx.size()));   // stamped but emptied: a tombstone
    bool first = true;
    static const Values none;
    for (auto& k : keys) {
        o += first ? "\n    " : ",\n    "; first = false;
        jesc(o, k); o += ": {";
        bool f2 = true;
        auto mi = m.find(k);
        const Values& vals = mi == m.end() ? none : mi->second;
        for (auto& e : vals) { if (!f2) o += ", "; f2 = false; jesc(o, e.first); o += ": "; jesc(o, e.second); }
        auto si = st.find(pfx + k);
        if (si != st.end()) { if (!f2) o += ", "; jesc(o, "_t"); o += ": "; jesc(o, std::to_string(si->second)); }
        o += "}";
    }
    o += first ? "}" : "\n  }";
}

/* "_t" (the entry's stamp) is taken out of the values before they are validated; older RetroHubs drop it as an unknown option. */
void take_stamps(std::map<std::string, Values>* groups, const std::string& pfx, std::map<std::string, int64_t>* st) {
    for (auto& kv : *groups) {
        auto t = kv.second.find("_t");
        if (t == kv.second.end()) continue;
        int64_t v = std::strtoll(t->second.c_str(), nullptr, 10);
        if (v > 0) (*st)[pfx + kv.first] = v;
        kv.second.erase(t);
    }
}

void keep_valid(Values* v) {
    for (auto it = v->begin(); it != v->end();) {
        const Option* o = find_option(it->first);
        std::string n;
        if (!o || !normalize(*o, it->second, &n)) it = v->erase(it);
        else { it->second = n; ++it; }
    }
}

}  // namespace

const std::vector<Option>& options() { static const std::vector<Option> v = build(); return v; }

const Option* find_option(const std::string& key) {
    for (auto& o : options()) if (o.key == key) return &o;
    return nullptr;
}

std::vector<const Option*> options_for(System s) {
    std::vector<const Option*> r;
    for (auto& o : options()) if (o.systems & sys_bit(s)) r.push_back(&o);
    return r;
}

bool normalize(const Option& o, const std::string& value, std::string* out) {
    std::string v = trim(value);
    switch (o.kind) {
        case Kind::Bool: {
            std::string l;
            for (char c : v) l += (char)std::tolower((unsigned char)c);
            if (l == "true" || l == "1" || l == "on" || l == "yes") { *out = "true"; return true; }
            if (l == "false" || l == "0" || l == "off" || l == "no") { *out = "false"; return true; }
            return false;
        }
        case Kind::Choice:
            for (auto& c : o.choices) if (c.value == v) { *out = v; return true; }
            return false;
        case Kind::Text:
            if (v.size() > 520) return false;
            for (unsigned char c : v) if (c < 0x20) return false;
            *out = v;
            return true;
    }
    return false;
}

Values defaults_for(System s) {
    Values v;
    for (auto& o : options()) if (o.systems & sys_bit(s)) v[o.key] = o.def;
    if (s == System::PS2 || s == System::PSP || s == System::Switch) v["fullscreen"] = "true";   // PCSX2 starts fullscreen (a windowed PS2 under the hub is rarely wanted)
    return v;
}

// ---------------------------------------------------------------- Store

bool Store::set_system(System s, const std::string& key, const std::string& value) {
    const Option* o = find_option(key);
    std::string n;
    if (!o || !(o->systems & sys_bit(s)) || !normalize(*o, value, &n)) return false;
    sys_[sys_name(s)][key] = n;
    touch(std::string("s:") + sys_name(s));
    return true;
}

bool Store::set_game(const std::string& game_key, System s, const std::string& key, const std::string& value) {
    const Option* o = find_option(key);
    std::string n;
    if (game_key.empty() || !o || !(o->systems & sys_bit(s)) || !normalize(*o, value, &n)) return false;
    game_[game_key][key] = n;
    touch("g:" + game_key);
    return true;
}

void Store::clear_system_key(System s, const std::string& key) {
    auto it = sys_.find(sys_name(s));
    if (it != sys_.end()) { it->second.erase(key); if (it->second.empty()) sys_.erase(it); touch(std::string("s:") + sys_name(s)); }
}

void Store::clear_game_key(const std::string& g, const std::string& key) {
    auto it = game_.find(g);
    if (it != game_.end()) { it->second.erase(key); if (it->second.empty()) game_.erase(it); touch("g:" + g); }
}

void Store::touch(const std::string& k) { stamp_[k] = stamp_now(); }
void Store::reset_game(const std::string& g) { if (game_.erase(g) || stamp_.count("g:" + g)) touch("g:" + g); }
void Store::reset_system(System s) { if (sys_.erase(sys_name(s)) || stamp_.count(std::string("s:") + sys_name(s))) touch(std::string("s:") + sys_name(s)); }
void Store::reset_all() {
    for (auto& kv : sys_) touch("s:" + kv.first);
    for (auto& kv : game_) touch("g:" + kv.first);
    sys_.clear(); game_.clear();
}
bool Store::has_game_overrides(const std::string& g) const { auto it = game_.find(g); return it != game_.end() && !it->second.empty(); }

Values Store::resolve(System s, const std::string& g) const {
    Values v = defaults_for(s);
    auto layer = [&](const Values& m) {
        for (auto& kv : m) {
            if (!v.count(kv.first)) continue;
            // a stored value that is no longer a choice (switch.runner "auto" from v1.37.0) falls back to the lower layer / default
            const Option* o = find_option(kv.first);
            std::string n;
            if (o && !normalize(*o, kv.second, &n)) continue;
            v[kv.first] = o ? n : kv.second;
        }
    };
    auto si = sys_.find(sys_name(s));
    if (si != sys_.end()) layer(si->second);
    auto gi = game_.find(g);
    if (gi != game_.end()) layer(gi->second);
    return v;
}

int Store::source(System s, const std::string& g, const std::string& key) const {
    auto gi = game_.find(g);
    if (gi != game_.end() && gi->second.count(key)) return 2;
    auto si = sys_.find(sys_name(s));
    if (si != sys_.end() && si->second.count(key)) return 1;
    return 0;
}

// ---------------------------------------------------------------- console layer (Nintendo Switch 2 on top of Nintendo Switch)

namespace {
/* The sys_ entry a console edits: system_short for a system console, "switch2" for Switch 2; "" for an unknown id. */
std::string console_entry(const std::string& console) {
    if (console_is_switch2(console)) return kConsoleSwitch2;
    System s = system_from_short(console);
    return s == System::Unknown ? std::string() : std::string(system_short(s));
}
}

bool Store::set_console(const std::string& console, const std::string& key, const std::string& value) {
    const std::string ent = console_entry(console);
    if (ent.empty()) return false;
    const System s = console_system(console);
    const Option* o = find_option(key);
    std::string n;
    if (!o || !(o->systems & sys_bit(s)) || !normalize(*o, value, &n)) return false;
    sys_[ent][key] = n;
    touch("s:" + ent);
    return true;
}

void Store::clear_console_key(const std::string& console, const std::string& key) {
    const std::string ent = console_entry(console);
    if (ent.empty()) return;
    auto it = sys_.find(ent);
    if (it != sys_.end()) { it->second.erase(key); if (it->second.empty()) sys_.erase(it); touch("s:" + ent); }
}

void Store::reset_console(const std::string& console) {
    const std::string ent = console_entry(console);
    if (ent.empty()) return;
    if (sys_.erase(ent) || stamp_.count("s:" + ent)) touch("s:" + ent);
}

Values Store::resolve_console(const std::string& console, const std::string& g) const {
    const std::string ent = console_entry(console);
    if (ent.empty()) return Values();
    const System s = console_system(console);
    Values v = defaults_for(s);
    auto layer = [&](const Values& m) {
        for (auto& kv : m) {
            if (!v.count(kv.first)) continue;
            const Option* o = find_option(kv.first);
            std::string n;
            if (o && !normalize(*o, kv.second, &n)) continue;
            v[kv.first] = o ? n : kv.second;
        }
    };
    auto si = sys_.find(sys_name(s));
    if (si != sys_.end()) layer(si->second);
    if (ent == kConsoleSwitch2) {
        auto s2 = sys_.find(ent);
        if (s2 != sys_.end()) layer(s2->second);
    }
    auto gi = game_.find(g);
    if (gi != game_.end()) layer(gi->second);
    return v;
}

bool Store::has_console_value(const std::string& console, const std::string& key) const {
    const std::string ent = console_entry(console);
    auto si = ent.empty() ? sys_.end() : sys_.find(ent);
    return si != sys_.end() && si->second.count(key) != 0;
}

int Store::source_console(const std::string& console, const std::string& g, const std::string& key) const {
    const std::string ent = console_entry(console);
    if (ent.empty()) return 0;
    auto gi = game_.find(g);
    if (gi != game_.end() && gi->second.count(key)) return 2;
    auto has = [&](const std::string& e) { auto si = sys_.find(e); return si != sys_.end() && si->second.count(key); };
    if (has(sys_name(console_system(console)))) return 1;
    if (ent == kConsoleSwitch2 && has(ent)) return 1;
    return 0;
}

std::string Store::to_json() const {
    std::string o = "{\n  \"version\": \"1\",\n";
    put_group(o, "systems", sys_, stamp_, "s:");
    o += ",\n";
    put_group(o, "games", game_, stamp_, "g:");
    o += "\n}\n";
    return o;
}

bool Store::from_json(const std::string& text) {
    json::Value root;
    if (!json::parse(text, &root, json::ParseOptions{64, true}) || root.type != json::Value::Object) return false;
    std::map<std::string, Values> sys, game;
    for (const auto& kv : root.o) {
        if (kv.first == "systems") { if (!to_nested(kv.second, &sys)) return false; }
        else if (kv.first == "games") { if (!to_nested(kv.second, &game)) return false; }
        else if (kv.second.type != json::Value::String) return false;
    }
    std::map<std::string, int64_t> st;
    take_stamps(&sys, "s:", &st);
    take_stamps(&game, "g:", &st);
    for (auto it = sys.begin(); it != sys.end();) { keep_valid(&it->second); it = it->second.empty() ? sys.erase(it) : std::next(it); }
    for (auto it = game.begin(); it != game.end();) { keep_valid(&it->second); it = it->second.empty() ? game.erase(it) : std::next(it); }
    sys_ = std::move(sys);
    game_ = std::move(game);
    stamp_ = std::move(st);
    return true;
}

void Store::merge_from(const Store& o) {
    auto ok = [](const std::string& key, const std::string& val) {
        const Option* op = find_option(key);
        std::string n;
        return !op || normalize(*op, val, &n);   // drops values that are no longer choices (old "auto" runner)
    };
    for (auto& kv : o.sys_) for (auto& e : kv.second) if (ok(e.first, e.second)) sys_[kv.first][e.first] = e.second;
    for (auto& kv : o.game_) for (auto& e : kv.second) if (ok(e.first, e.second)) game_[kv.first][e.first] = e.second;
}

std::mutex& files_mutex() { static std::mutex m; return m; }
void set_stamp_clock(int64_t fixed_unix) { g_clock.store(fixed_unix); }

void Store::merge_newest(const Store& o) {
    auto ok = [](const std::string& key, const std::string& val) {
        const Option* op = find_option(key);
        std::string n;
        return !op || normalize(*op, val, &n);
    };
    auto stamp_of = [](const Store& s, const std::string& k) { auto i = s.stamp_.find(k); return i == s.stamp_.end() ? (int64_t)0 : i->second; };
    auto group = [&](std::map<std::string, Values>& mine, const std::map<std::string, Values>& theirs, const std::string& pfx) {
        std::set<std::string> keys;
        for (auto& kv : theirs) keys.insert(kv.first);
        for (auto& kv : o.stamp_) if (kv.first.compare(0, pfx.size(), pfx) == 0) keys.insert(kv.first.substr(pfx.size()));
        for (const std::string& k : keys) {
            const int64_t ms = stamp_of(*this, pfx + k), ts = stamp_of(o, pfx + k);
            auto ti = theirs.find(k);
            if ((ms == 0) != (ts == 0) && ti != theirs.end()) {   // one side is an older, unstamped file: keep every key of both, the stamped side wins a clash
                const bool theirs_wins = ts > 0;
                for (auto& e : ti->second) if (ok(e.first, e.second) && (theirs_wins || !mine[k].count(e.first))) mine[k][e.first] = e.second;
                if (mine[k].empty()) mine.erase(k);
                if (theirs_wins) stamp_[pfx + k] = ts;
            } else if ((ms == 0) != (ts == 0)) {   // (the other side has no keys to add: nothing to do)
            } else if (ts > ms) {   // the other side changed this entry later: take it whole (an empty one is a reset)
                Values nv;
                if (ti != theirs.end()) for (auto& e : ti->second) if (ok(e.first, e.second)) nv[e.first] = e.second;
                if (nv.empty()) mine.erase(k); else mine[k] = nv;
                stamp_[pfx + k] = ts;
            } else if (ts == ms && ti != theirs.end()) {   // same stamp (or both unstamped, an older file): keep both sides' keys, this side wins a clash
                for (auto& e : ti->second) if (ok(e.first, e.second) && !mine[k].count(e.first)) mine[k][e.first] = e.second;
                if (mine[k].empty()) mine.erase(k);
            }
        }
    };
    group(sys_, o.sys_, "s:");
    group(game_, o.game_, "g:");
}

bool Store::write_file(const std::string& vault_dir, const std::string& text) {
    std::error_code ec;
    fs::path p = fs::u8path(file_path(vault_dir));
    fs::create_directories(p.parent_path(), ec);
    fs::path tmp = p; tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << text;
        f.flush();
        if (!f) return false;
    }
    for (int attempt = 0; attempt < 8; ++attempt) {   // another program (a sync tool, an antivirus scan) may hold the file for a moment
        ec.clear();
        fs::rename(tmp, p, ec);
        if (!ec) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    std::error_code e2;
    fs::remove(tmp, e2);
    return false;
}

bool preserve_unreadable(const std::string& file_path_utf8, const std::string& vault_dir) {
    std::error_code ec;
    fs::path src = fs::u8path(file_path_utf8);
    if (!fs::is_regular_file(src, ec)) return true;
    static std::atomic<unsigned> counter{0};
    const long long ms = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    fs::path dst = fs::u8path(vault_dir) / "_conflicts" / "_settings" / (src.filename().u8string() + ".unreadable-" + std::to_string(ms) + "-" + std::to_string(counter++));
    fs::create_directories(dst.parent_path(), ec);
    if (ec) return false;
    fs::copy_file(src, dst, fs::copy_options::none, ec);
    return !ec;
}

bool merge_cloud_into_vault(const std::string& vault_dir, const std::string& cloud_json) {
    Store cloud;
    if (!cloud.from_json(cloud_json)) return false;
    std::lock_guard<std::mutex> lk(files_mutex());
    Store disk;
    if (!disk.load_unlocked(vault_dir)) {   // unreadable local file: keep a copy of it, then treat it as empty
        if (!preserve_unreadable(Store::file_path(vault_dir), vault_dir)) return false;
        disk.clear_unstamped();
    }
    disk.merge_newest(cloud);
    return Store::write_file(vault_dir, disk.to_json());
}

std::string Store::file_path(const std::string& vault_dir) {
    return (fs::u8path(vault_dir) / "_settings" / "game_settings.json").u8string();
}

bool Store::load(const std::string& vault_dir) {
    std::lock_guard<std::mutex> lk(files_mutex());
    return load_unlocked(vault_dir);
}

bool Store::load_unlocked(const std::string& vault_dir) {
    std::ifstream f(fs::u8path(file_path(vault_dir)), std::ios::binary);
    if (!f) { clear_unstamped(); return true; }
    std::stringstream ss; ss << f.rdbuf();
    return from_json(ss.str());
}

/* Merge-on-write: what is on disk (another save, or the cloud engine pulling another PC's choices) is merged in first, per game, newer stamp wins, so a
 * store that was loaded long ago can never write stale data over a newer file. */
bool Store::save(const std::string& vault_dir) const {
    std::lock_guard<std::mutex> lk(files_mutex());
    Store out = *this;
    Store disk;
    if (disk.load_unlocked(vault_dir)) out.merge_newest(disk);   // a missing file loads as empty
    else if (!preserve_unreadable(file_path(vault_dir), vault_dir)) return false;   // a malformed file is only replaced after a copy of it was kept
    return write_file(vault_dir, out.to_json());
}

// ---------------------------------------------------------------- online

Values sync_subset(const Values& r) {
    Values o;
    for (auto& kv : r) { const Option* op = find_option(kv.first); if (op && op->scope == Scope::Sync) o[kv.first] = kv.second; }
    return o;
}

std::string sync_fragment(const Values& resolved) {
    Values s = sync_subset(resolved);
    if (s.empty()) return "";
    std::string o = ",\"gs\":{";
    bool first = true;
    for (auto& kv : s) { if (!first) o += ","; first = false; jesc(o, kv.first); o += ":"; jesc(o, kv.second); }
    return o + "}";
}

Values extract_sync(const std::string& json) {
    Values v;
    size_t k = json.find("\"gs\"");
    size_t start = 0;
    if (k != std::string::npos) {
        start = json.find('{', k);
        if (start == std::string::npos) return {};
    } else {
        start = json.find_first_not_of(" \t\r\n");
        if (start == std::string::npos || json[start] != '{' || json.find("\"gs\"") != std::string::npos) return {};
        // bare object only accepted when it has no nested braces
        if (json.find('{', start + 1) != std::string::npos) return {};
    }
    json::Value root;
    if (!json::parse(json.data() + start, json.size() - start, &root, json::ParseOptions{64, true}) || !to_flat(root, &v)) return {};
    for (auto it = v.begin(); it != v.end();) {
        const Option* o = find_option(it->first);
        std::string n;
        if (!o || o->scope != Scope::Sync || !normalize(*o, it->second, &n)) it = v.erase(it);
        else { it->second = n; ++it; }
    }
    return v;
}

Values online_effective(System s, const Values& local, const Values& host_sync) {
    Values r = local;
    for (auto& kv : r) {
        const Option* o = find_option(kv.first);
        if (!o) continue;
        if (o->scope == Scope::Locked) kv.second = o->def;
        else if (o->scope == Scope::Sync) {
            auto h = host_sync.find(kv.first);
            kv.second = h != host_sync.end() ? h->second : o->def;
        }
    }
    (void)s;
    return r;
}

// ---------------------------------------------------------------- emitters

bool n64_key_locked_online(const std::string& k) {
    return k == "EnableFBEmulation" || k == "EnableCopyColorToRDRAM" || k == "EnableCopyDepthToRDRAM";
}

int volume_of(const Values& v) {
    auto i = v.find("volume");
    if (i == v.end()) return 100;
    int n = std::atoi(i->second.c_str());
    return n < 0 ? 0 : n > 100 ? 100 : n;
}
bool is_fullscreen(const Values& v) { auto i = v.find("fullscreen"); return i != v.end() && i->second == "true"; }

static std::string get(const Values& v, const char* k) {
    auto i = v.find(k);
    if (i != v.end()) return i->second;
    const Option* o = find_option(k);
    return o ? o->def : "";
}

std::vector<std::pair<std::string, std::string>> n64_gliden_params(const Values& v) {
    std::vector<std::pair<std::string, std::string>> r;
    auto add = [&](const char* k, const std::string& t) { r.push_back({k, t}); };
    std::string res = get(v, "n64.res");
    if (res != "0") add("UseNativeResolutionFactor", "i:" + res);
    std::string a = get(v, "n64.aspect");
    if (a != "4:3") add("AspectRatio", std::string("i:") + (a == "stretch" ? "0" : a == "16:9" ? "2" : "3"));
    else add("AspectRatio", "i:1");
    if (get(v, "n64.aa") != "0") add("MultiSampling", "i:" + get(v, "n64.aa"));
    if (get(v, "n64.fxaa") == "true") add("EnableFXAA", "b:1");
    if (get(v, "n64.texfilter") == "bilinear") add("bilinearMode", "i:1");
    std::string tp = get(v, "n64.texpack");
    if (!tp.empty()) { add("txPath", "s:" + tp); add("txHiresEnable", "b:1"); }
    std::string fb = get(v, "n64.fb_emulation");
    if (fb != "default") add("EnableFBEmulation", fb == "on" ? "b:1" : "b:0");
    std::string cc = get(v, "n64.copy_color");
    if (cc != "default") add("EnableCopyColorToRDRAM", std::string("i:") + (cc == "off" ? "0" : cc == "sync" ? "1" : "2"));
    std::string cd = get(v, "n64.copy_depth");
    if (cd != "default") add("EnableCopyDepthToRDRAM", std::string("i:") + (cd == "off" ? "0" : cd == "sw" ? "1" : "2"));
    return r;
}

std::vector<std::string> n64_args(const Values& v) {
    std::vector<std::string> r;
    for (auto& p : n64_gliden_params(v)) { r.push_back("--gfx"); r.push_back(p.first + "=" + p.second); }
    return r;
}

bool parse_gfx_arg(const std::string& arg, GfxParam* out) {
    size_t eq = arg.find('=');
    if (eq == std::string::npos || eq == 0 || arg.size() < eq + 3 || arg[eq + 2] != ':') return false;
    char t = arg[eq + 1];
    std::string val = arg.substr(eq + 3);
    GfxParam p;
    p.key = arg.substr(0, eq); p.type = t; p.sval = val;
    if (t == 'i' || t == 'b') {
        char* e = nullptr;
        long n = std::strtol(val.c_str(), &e, 10);
        if (val.empty() || *e) return false;
        p.ival = (int)n;
        if (t == 'b' && n != 0 && n != 1) return false;
    } else if (t != 's') return false;
    *out = p;
    return true;
}

std::vector<std::string> retrorun_args(System s, const Values& v) {
    std::vector<std::string> r;
    auto opt = [&](const std::string& k, const std::string& val) { r.push_back("--opt"); r.push_back(k + "=" + val); };
    std::string f = get(v, "scale.filter");
    if (f != "auto") { r.push_back("--filter"); r.push_back(f); }
    if (get(v, "play.runahead") != "off" && !get(v, "play.runahead").empty()) { r.push_back("--runahead"); r.push_back(get(v, "play.runahead")); }
    if (get(v, "play.rewind") == "off") { r.push_back("--rewind"); r.push_back("off"); }   // auto (default) = retrorun decides per system, as before
    if (s != System::NDS && s != System::PS1 && get(v, "scale.integer") == "false") { r.push_back("--integer-scale"); r.push_back("0"); }
    if (get(v, "fx.filter") != "off" && !get(v, "fx.filter").empty()) { r.push_back("--fx"); r.push_back(get(v, "fx.filter")); }
    if (get(v, "fx.bezel") == "true") { r.push_back("--bezel"); r.push_back("1"); }
    std::string cc = get(v, "gb.color");
    if (cc != "auto" && (s == System::GB || s == System::GBC)) {
        bool on = cc == "on";
        opt("gambatte_gbc_color_correction", on ? "always" : "disabled");
        opt("sameboy_color_correction_mode", on ? "emulate hardware" : "off");
    } else if (cc != "auto" && s == System::GBA) {
        opt("mgba_color_correction", cc == "on" ? "Auto" : "OFF");
    }
    if (s == System::GB || s == System::GBC) {
        std::string hw = get(v, "gb.hardware");
        if (hw != "auto") {
            opt("gambatte_gb_hwmode", hw == "dmg" ? "GB" : hw == "cgb" ? "GBC" : "GBA");
            opt("sameboy_model", hw == "dmg" ? "Game Boy" : hw == "cgb" ? "Game Boy Color" : "Game Boy Advance");
        }
    }
    if (s == System::GBA && get(v, "gba.skip_bios") == "true") opt("mgba_skip_bios", "ON");
    if (s == System::NES && get(v, "nes.region") != "auto") opt("nestopia_force_system", get(v, "nes.region") == "pal" ? "pal" : "ntsc");
    if (s == System::SNES) {
        if (get(v, "snes.region") != "auto") opt("snes9x_region", get(v, "snes.region") == "pal" ? "pal" : "ntsc");
        std::string mt = get(v, "snes.multitap");
        if (mt == "on") r.push_back("--multitap"); else if (mt == "off") r.push_back("--no-multitap");
    }
    if (s == System::NDS) opt("melonds_screen_layout1", get(v, "ds.layout"));
    if (s == System::PS1) {
        opt("beetle_psx_internal_resolution", get(v, "ps1.res"));
        opt("beetle_psx_widescreen_hack", get(v, "ps1.widescreen") == "true" ? "enabled" : "disabled");
        if (get(v, "ps1.memcard2") == "true") opt("beetle_psx_enable_memcard1", "enabled");
        if (get(v, "ps1.multitap") == "on") opt("beetle_psx_enable_multitap_port1", "enabled");   // "auto": retrorun switches it on from the third controller / port
        else if (get(v, "ps1.multitap") == "off") r.push_back("--no-multitap");                  // the user turned it off: players stay on the two console ports
    }
    return r;
}

}  // namespace gs
}  // namespace hub
