# macOS port

Status: in progress on branch `mac-port`. Target: Apple Silicon (arm64) only, macOS 14+, full console parity with Windows
(Switch / Switch 2 included). Mac and Windows do not need to interoperate yet (no cross-platform rooms or shared vault).

## Build (macOS)

```
brew install cmake ninja
cmake -S . -B build-mac -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-mac
ctest --test-dir build-mac -LE "online|gui" --output-on-failure
```

Windows is still built and released exactly as in CLAUDE.md. Every change on `mac-port` must keep the Windows build and its
tests green: push the branch and check the Windows CI run (`.github/workflows/ci.yml`) before merging into `main`.

## Rules for ported code

- `src/common/plat/plat.h`: `RH_WIN` / `RH_MAC`, `plat::kSep`, `plat::join`, monotonic clock, `sleep_ms`, `lib_open` / `lib_sym`.
- `plat.h` file helpers: `plat::fopen_path(std::filesystem::path, "rb")` (replaces `_wfopen(p.wstring().c_str(), L"rb")`),
  `plat::fseek64` / `plat::ftell64` (replace `_fseeki64` / `_ftelli64`), `plat::local_tm` / `plat::utc_tm` (localtime_s / gmtime_s).
- `src/common/plat/plat_crypto.h` (in hubbase): `plat::Hasher` / `plat::hash` / `plat::hmac` (MD5, SHA-1, SHA-256, SHA-512),
  `plat::random_bytes`, `plat::hex`. BCrypt on Windows, CommonCrypto on macOS. Replacing a BCrypt hash sequence with it is fine.
- `src/common/plat/plat_http.h` (macOS only, NSURLSession): `plat::http::perform` (blocking request, optional streaming /
  progress) and `plat::ws::Socket`. Every WinHTTP user keeps its Windows code under `#if RH_WIN` and calls this on macOS.
  Never hand-roll TLS.
- `src/common/plat/plat_sock.h`: include it instead of `<winsock2.h>`; `plat::socket_t`, `kBadSocket`, `sock_init`, `sock_close`,
  `sock_error`, `sock_would_block`, `sock_set_nonblocking`, `udp_ignore_connreset`, `sock_setopt`, `sock_poll`.
- Windows behaviour stays byte-identical: same API calls, same paths, same file names. Put Windows-only code under `#if RH_WIN`
  and give macOS a real implementation (or an explicit "not supported on this platform" result, never a fake success).
- Paths are UTF-8 `std::string` (or `std::filesystem::path`) on macOS. No hard-coded `'\\'` in new code; use `plat::kSep` /
  `plat::join` / `std::filesystem`.
- Windows system libraries named in `target_link_libraries` are empty targets off Windows (top-level CMakeLists.txt). Link the
  macOS frameworks a module needs under `if(APPLE)`.
- Data folder on macOS: `~/Library/Application Support/RetroHub` (Windows keeps its current location).

## Lanes

| # | Area | State |
|---|---|---|
| 0 | CMake for Apple arm64, `plat.h`, `plat_sock.h`, this doc | done |
| 1 | `src/common` hubbase (winutil, durable_write, u8file, cfg_write, hint_popup, osd, runner_ctl, start_hint, net_probe) | done |
| 2 | `src/net` on `plat_sock.h` | |
| 3 | rest of `src/common` (hubcommon: bcrypt -> CommonCrypto, kanto, ...) | |
| 4 | `src/saves` (winhttp -> NSURLSession or libcurl, bcrypt) | |
| 5 | `src/retrorun`, `src/n64run`, `src/cheevos`, cores as `.dylib` | |
| 6 | `src/hub`: process spawn (posix_spawn + process groups), named pipes -> Unix sockets, data folders, toasts, window focus | |
| 7 | External emulators: macOS pins + config paths for Dolphin, PCSX2, PPSSPP, Azahar, Cemu, Lichii (official macOS arm64 build), Fritchii (build from source), Hookshot (check) | |
| 8 | `src/stream` (Media Foundation -> VideoToolbox) | |
| 9 | Packaging: `.app` + `.dmg`, ad-hoc signing, notarization hooks (`scripts/package-macos.sh`); updater install + release script still to do | partly done |

## N64 on macOS

`n64run` (src/n64run) builds and its tests pass on macOS arm64 (`ctest -R n64run -LE "online|gui"`). What changed and what is still missing:

**Code.** Windows paths are unchanged (`#if RH_WIN`). Shared helpers added to `src/common/plat/plat.h` (same style as the rest):
`plat::tick_ms` (GetTickCount64), `plat::perf_counter` / `perf_freq` (QueryPerformanceCounter), `plat::lib_self` (GetModuleHandle(NULL) /
`dlopen(NULL)`), `plat::set_env`, `plat::strdup_c`. The core and plugins load with `plat::lib_open` / `lib_sym`
(`libmupen64plus.dylib`, `mupen64plus-<kind>-<name>.dylib`, in the emu dir `bin/emu` next to the exe; same layout as Windows' `emu\`).
The input plugin is still the executable itself: `PLUGIN_EXPORT` is `visibility("default")` and CMake sets `ENABLE_EXPORTS` so the
core's `dlsym(dlopen(NULL), "GetKeys")` finds it (verified with `nm -gU bin/n64run`). Not ported on macOS yet: the game-window caption
watcher and the start-tips popup (Win32 `EnumWindows`; the OSD drawn by `osd_gl.cpp` still shows corner text and toasts), and the
`--net-probe` firewall prompt is the generic one in `net_probe.h`.

**OpenGL.** `osd_gl.cpp` and the clip read-back use `<OpenGL/gl3.h>` with `GL_SILENCE_DEPRECATION`: macOS ships deprecated OpenGL up
to 4.1 core and nothing newer. The OSD is pure core profile (`#version 330 core`, VAO, no fixed function), so it works on the SDL GL
context the plugin creates. Anything that needs a compatibility profile above GL 2.1 cannot work on macOS: the headless video
extension (`headless.cpp`) maps a plugin's "compatibility profile" request to a core profile on macOS. Plugins must request a core
context (3.3 or 4.1) with forward-compat, which SDL2 does on macOS when the profile mask is CORE.

**What Windows uses** (`scripts/fetch-emu.ps1`, see THIRD_PARTY.md): the official `mupen64plus-bundle-win64-2.6.0.zip` from
github.com/mupen64plus/mupen64plus-core releases (core `mupen64plus.dll`, `mupen64plus-rsp-hle.dll`, `mupen64plus-audio-sdl.dll`,
plus SDL2 / libpng / zlib / FreeType / SDL2_net DLLs, `mupen64plus.ini`, `mupencheat.txt`, `font.ttf`) and the GLideN64 CI build
`GLideN64-a04081a-Windows-Mupen64Plus-CLI-x64.zip` (github.com/gonetz/GLideN64, `mupen64plus-video-GLideN64.dll`, `GLideN64.custom.ini`).
`n64run` forces `R4300Emulator=2` (dynarec), plugin names `video-GLideN64`, `audio-sdl`, `rsp-hle` and its own input plugin.

**Core on macOS.** There is no official macOS bundle for 2.6.0. The fetched 2.6.0 source builds cleanly with CMake: target
`mupen64plus_core` (top-level CMakeLists.txt, `if(APPLE)`) produces `build/bin/emu/libmupen64plus.dylib` and copies `mupen64plus.ini`,
`mupencheat.txt`, `font.ttf` beside it. libpng is built from a pinned source and linked statically (see Plugins below), and it shares the
SDL2 dylib with `n64run` (`@loader_path/..`). Built without the core OSD (needs OGLFT + FreeType; RetroHub draws its own) and without
netplay (RetroHub has its own lockstep). Checked: it loads, `CoreGetAPIVersions` returns 0x20302 / 0x20001 / 0x30300, and
`n64run --headless` with the dylib runs through ROM load and stops at the missing video plugin (expected).

**Dynarec.** 2.6.0 has an arm64 new_dynarec (`src/device/r4300/new_dynarec/arm64`, `NEW_DYNAREC=4`), but its upstream Makefile sets
`NO_ASM=1` on Apple Silicon ("assembly compilation not yet supported on macOS with Apple Silicon"), and the code maps its code buffer
`PROT_READ|PROT_WRITE|PROT_EXEC` with `mprotect`, which macOS arm64 refuses without `MAP_JIT` + `pthread_jit_write_protect_np` + the
`com.apple.security.cs.allow-jit` entitlement. So the dylib above has no dynarec: `R4300Emulator=2` silently falls back to the **cached
interpreter** (`#if defined(DYNAREC)` is off; value 1). Expect roughly a third to a half of dynarec speed: fine for most 2D / light 3D
games on an M-series chip, borderline for the heaviest (Conker, Perfect Dark, Smash Remix with big mods) in full-speed netplay.
Getting a dynarec means patching the core: allocate the buffer with `MAP_JIT`, toggle write/execute per translation block, sign `RetroHub`
with the allow-jit entitlement, and drop `NO_ASM` for the `.S` linkage (`linkage_arm64.S` needs the leading-underscore symbol
convention). Not attempted; uncertain whether the 2.6.0 arm64 dynarec is stable enough. Lockstep needs both peers to run the same CPU
mode only if they cross-play with Windows, which is not a goal now (a mixed dynarec / interpreter pair could desync).

**Plugins on macOS arm64 (built and verified).** `scripts/build-n64-plugins-mac.sh [build-dir]` fetches pinned source tarballs
(SHA-256 checked, each into its own fresh dir under `<build>/n64-plugins/`), builds arm64 dylibs and writes them to `<build>/bin/emu/`,
ad-hoc signed, with install names `@rpath/mupen64plus-<kind>-<name>.dylib`:

| plugin | pin | tarball sha256 |
|---|---|---|
| `mupen64plus-rsp-hle.dylib` | mupen64plus-rsp-hle tag 2.6.0, `make OS=OSX` | `55099a50...0f80e5` |
| `mupen64plus-audio-sdl.dylib` | mupen64plus-audio-sdl tag 2.6.0, `make OS=OSX` | `0803b848...f137` |
| `mupen64plus-video-GLideN64.dylib` | GLideN64 commit `a04081a` (same as Windows), CMake | `ef76a7d4...79e6` |

- *Video.* GLideN64 a04081a builds and runs on macOS arm64 unmodified (no fallback plugin needed): `-DMUPENPLUSAPI=On -DNOHQ=On
  -DNO_OSD=On -DUSE_IPO=Off`, `-undefined dynamic_lookup` (the core API is resolved from the core handle at runtime) and an arm64
  GL 3.3+ core context through the headless / SDL video extension. Differences from the Windows build: no hi-res texture pack support
  (`NOHQ`; needs libpng + zstd wiring), no plugin-drawn text (`NO_OSD`, avoids FreeType; RetroHub draws its own OSD) and no Qt config
  dialog (settings come from the core config / `--gfx`). It is video only, so none of this changes emulation results. Links only OpenGL
  and libc++/libSystem. Copies `GLideN64.custom.ini` beside it.
- *RSP.* `mupen64plus-rsp-hle` links libSystem only.
- *Audio.* `mupen64plus-audio-sdl` is built **against the project's own SDL2 dylib** (`<build>/bin/libSDL2-2.0.0.dylib`, headers from the
  FetchContent tree, rpath `@loader_path/..`), not Homebrew, so the bundle is self-contained and only one SDL copy is loaded. No
  speexdsp / libsamplerate (`NO_SPEEX=1 NO_SRC=1`, so no `pkg-config` either): it uses the built-in trivial resampler.
- *Input.* None needed: `n64run` itself.
- *libpng.* The core's screenshot code needs libpng: the `mupen64plus_core` target builds libpng 1.6.44 from a pinned source tarball
  (FetchContent, sha256 `0ef5b633...4f7c`) as a static library, zlib is the system `/usr/lib/libz.1.dylib`. `otool -L libmupen64plus.dylib`
  shows only SDL2 (`@rpath`), libz, CoreFoundation, OpenGL and libSystem.
- *Test ROM.* `python3 qa/mk_n64_test_rom.py out.z64` writes a tiny original hand-assembled ROM (no Nintendo code) that polls the pad and
  submits an F3DEX display list each frame; `N64RUN_MUTE=1 RETROHUB_QA=1 n64run --rom out.z64 --game rhtest --emu-dir <build>/bin/emu
  --headless --frames 300` runs 300 frames through the three plugins with a hidden window (GLideN64 draws, `--screenshot` works).
  Still to do: ad-hoc / Developer-ID signing together with the `.app` (lane 9).

**To run an N64 game on macOS now:** (1) build `n64run` and `mupen64plus_core`; (2) run `scripts/build-n64-plugins-mac.sh <build>` (puts the three plugins into `<build>/bin/emu/`); (3) run
`n64run --rom game.z64 --game id --emu-dir build/bin/emu`; the hub (lane 6) still has to launch it and pass the macOS paths. Expected
first-run risks: GLideN64's GL context request on macOS, the interpreter's speed, and window-title / tips features that are not ported.

## Cores on macOS

Libretro cores (retrorun) are `.dylib` files in `<build>/bin/cores/`. Details and the pinned hashes are in `docs/CORES.md` ("macOS").

```
cmake --build build-mac --target retrorun sameboy_rb_libretro beetle_psx_libretro   # the two rollback cores build with clang
scripts/fetch-cores.sh build-mac                                                    # buildbot arm64 nightlies, SHA-256 pinned
qa/gb_gba_synctest.sh build-mac                                                     # headless, muted GB/GBC/GBA SyncTest
```

`retrorun` no longer hard-codes `\` when it builds the `.srm`, `.state`, `.png`, `.json` and screenshot paths (`plat::kSep`). The QA script is
not registered in CTest yet: add `add_test(NAME gb_gba_synctest COMMAND bash ${CMAKE_SOURCE_DIR}/qa/gb_gba_synctest.sh ${CMAKE_BINARY_DIR})`
under `if(APPLE)` with `SKIP_RETURN_CODE 77`.


## Packaging

```
scripts/package-macos.sh build-mac-pkg      # builds, fetches cores, builds the N64 plugins, assembles + signs the .app, makes the .dmg
scripts/package-macos.sh build-mac-pkg --skip-build [--no-dmg]
```

Output: `<build>/package/RetroHub.app` and `<build>/package/RetroHub-macos-arm64.dmg` (the asset name `src/hub/updater.cpp` expects; the dmg
holds the app and an `/Applications` symlink). The script builds `RetroHub retrorun n64run streamrun mupen64plus_core mgba_link_libretro
sameboy_rb_libretro beetle_psx_libretro`, runs `scripts/fetch-cores.sh` and, if the three plugins are missing from `<build>/bin/emu`,
`scripts/build-n64-plugins-mac.sh`. Windows packaging is untouched.

**Bundle layout** (the Windows exe-relative layout, so no path code differs; `hub::exe_dir()` is `Contents/MacOS/`):

```
RetroHub.app/Contents/
  Info.plist  PkgInfo
  MacOS/  RetroHub retrorun n64run streamrun            (rpath @executable_path/../Frameworks)
          cores/*_libretro.dylib   cores/info -> ../../Resources/rh/cores-info
          emu/libmupen64plus.dylib + mupen64plus-{video-GLideN64,audio-sdl,rsp-hle}.dylib, emu/*.ini|txt|ttf -> Resources symlinks
          libSDL2-2.0.0.dylib -> ../Frameworks/libSDL2-2.0.0.dylib   (the emu/ dylibs have rpath @loader_path/.. and no header room for another)
          data -> ../Resources/rh/data   controls -> ../Resources/rh/controls   VERSION -> ../Resources/rh/VERSION
  Frameworks/libSDL2-2.0.0.dylib
  Resources/RetroHub.icns  licenses/  rh/{data,controls,cores-info,emu,VERSION}
```

Non-code files sit in `Resources/rh` with symlinks from `MacOS/`: `codesign` only seals Mach-O files in `Contents/MacOS` and rejects the
bundle (`code object is not signed at all ... In subcomponent: MacOS/data/x.json`) when data files live there. The Windows-only
`data/helpers` (PowerShell UI Automation scripts) is not shipped. The bundle is read-only: user data goes to
`~/Library/Application Support/RetroHub/userdata/` (`hub::data_dir()` switches when the exe path contains `.app/Contents/MacOS/`), and the
updater does not install anything on macOS yet, so nothing writes into the bundle.

**Info.plist** (`scripts/macos/Info.plist.in`): `com.fatty8me2.retrohub`, name `RetroHub`, version from `VERSION`, `LSMinimumSystemVersion` 14.0,
`LSArchitecturePriority` arm64, `NSHighResolutionCapable`, `retrohub://` in `CFBundleURLTypes` (invite links, `url_events_mac.mm`). No
microphone or Apple Events usage keys: the code uses neither. The icon is built from `assets/brand/png/*` (the sizes the `.ico` is made from) with `iconutil`.

**Signing.**
- Default: ad-hoc (`codesign -s -`), inside out (dylibs, runners, then the app); the script then checks `codesign --verify --deep --strict` and that
  every Mach-O references only `/usr/lib`, `/System`, `@rpath`, `@executable_path`, `@loader_path`. Not Developer ID signed, not notarized: a copy downloaded
  by a browser is quarantined and Gatekeeper blocks it until the user runs `xattr -dr com.apple.quarantine RetroHub.app` (or right-click > Open).
- Developer ID: `DEVELOPER_ID_APP="Developer ID Application: Name (TEAMID)" scripts/package-macos.sh build-mac-pkg` signs with the hardened runtime,
  a secure timestamp and `scripts/macos/RetroHub.entitlements` (executables and the app), and signs the dmg.
- Notarization: also set `NOTARY_PROFILE=<keychain profile>` (made once with `xcrun notarytool store-credentials <profile>`). The script then runs
  `xcrun notarytool submit --wait` on a zip of the app and `xcrun stapler staple` on it, then notarizes and staples the dmg too.
  This path is written but untested (needs the owner's Apple account).

**Entitlements** (`scripts/macos/RetroHub.entitlements`, hardened runtime only): `com.apple.security.cs.allow-jit` (emulator dynarecs, e.g. the
N64 core's arm64 dynarec once it uses `MAP_JIT`); `com.apple.security.cs.allow-unsigned-executable-memory` (cores / plugins that mprotect their own
RWX buffers); `com.apple.security.cs.disable-library-validation` (RetroHub `dlopen`s libretro cores and mupen64plus plugins that are not signed by our team).
