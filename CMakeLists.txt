cmake_minimum_required(VERSION 3.24)
project(RetroHub LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if (NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "RetroHub is 64-bit only")
endif()
if (APPLE)
    # macOS port: Apple Silicon only (docs/MACOS.md).
    set(CMAKE_OSX_ARCHITECTURES arm64 CACHE STRING "" FORCE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET 14.0 CACHE STRING "" FORCE)
    enable_language(OBJC OBJCXX)   # OBJC too: SDL2's .m files would otherwise be built as Objective-C++
    set(CMAKE_Swift_COMPILER_TARGET arm64-apple-macos14.0)   # CMake does not pass the deployment target to swiftc itself
    enable_language(Swift)   # CryptoKit AES-GCM shim (src/common/plat/plat_crypto_gcm_mac.swift)
elseif (NOT WIN32)
    message(FATAL_ERROR "RetroHub builds on Windows (x64) and macOS (arm64) only")
endif()

# Windows system libraries named in target_link_libraries across the tree. Off Windows they are empty targets, so the
# module CMakeLists keep linking them unconditionally; the macOS replacements are linked where the code needs them.
if (NOT WIN32)
    foreach(_winlib advapi32 bcrypt crypt32 d3d11 dxgi gdi32 mf mfplat mfreadwrite mfuuid mmdevapi ole32 oleaut32 opengl32
                    propsys setupapi shell32 strmiids user32 uuid windowsapp winhttp winmm wmcodecdspuuid ws2_32 xinput)
        add_library(${_winlib} INTERFACE)
    endforeach()
endif()

file(STRINGS "${CMAKE_SOURCE_DIR}/VERSION" HUB_VERSION LIMIT_COUNT 1)
string(STRIP "${HUB_VERSION}" HUB_VERSION)

if (MSVC)
    add_compile_options(/W3 /permissive- /utf-8 /MP)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
    # MSVC 14.52+ turns C++/WinRT's <experimental/coroutine> (C++17, used by toast_win / ext_media / capture) into an error.
    # Silencing keeps the current build; moving those files to C++20 <coroutine> is the lasting fix.
    add_compile_definitions(_SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

include(FetchContent)
set(FETCHCONTENT_QUIET ON)

# SDL2 (window, input, gamepads) -- shared, shipped next to the exes (the
# mupen64plus plugins load SDL2.dll too, so everything shares one copy).
FetchContent_Declare(SDL2
    URL https://github.com/libsdl-org/SDL/releases/download/release-2.30.9/SDL2-2.30.9.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(SDL2)

# Dear ImGui (hub UI)
FetchContent_Declare(imgui
    URL https://github.com/ocornut/imgui/archive/refs/tags/v1.91.5.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(imgui)
add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl2.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer2.cpp)
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui PUBLIC SDL2::SDL2)

# mupen64plus-core API headers only (the core itself ships as the official
# 2.6.0 win64 DLL, fetched by scripts/fetch-emu.ps1)
FetchContent_Declare(m64p_core
    URL https://github.com/mupen64plus/mupen64plus-core/archive/refs/tags/2.6.0.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Populate(m64p_core)
add_library(m64p_api INTERFACE)
target_include_directories(m64p_api INTERFACE ${m64p_core_SOURCE_DIR}/src/api)

# macOS: build libmupen64plus.dylib from the fetched 2.6.0 source (docs/MACOS.md, "N64 on macOS"). Same file list as
# projects/unix/Makefile with OS=OSX, CPU=ARM64: NO_ASM (the 2.6.0 Makefile disables assembly on Apple Silicon, so there is no
# dynarec: R4300Emulator=2 falls back to the cached interpreter), no on-screen display (M64P_OSD needs OGLFT + FreeType; RetroHub draws
# its own OSD), no netplay. libpng (screenshots) is built from a pinned source tarball, see below.
# The plugins (video / audio / rsp) are NOT built here: see the doc.
if(APPLE)
    # libpng 1.6.44 built from source and linked STATIC into the dylib (the Homebrew one is not redistributable); zlib is the macOS
    # system libz (always present, linked dynamically). So libmupen64plus.dylib depends on system libraries + the shared SDL2 only.
    find_package(ZLIB QUIET)
    if(ZLIB_FOUND)
        FetchContent_Declare(m64p_libpng
            URL https://github.com/pnggroup/libpng/archive/refs/tags/v1.6.44.tar.gz
            URL_HASH SHA256=0ef5b633d0c65f780c4fced27ff832998e71478c13b45dfb6e94f23a82f64f7c
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
        set(PNG_SHARED OFF CACHE BOOL "" FORCE)
        set(PNG_STATIC ON CACHE BOOL "" FORCE)
        set(PNG_TESTS OFF CACHE BOOL "" FORCE)
        set(PNG_TOOLS OFF CACHE BOOL "" FORCE)
        set(PNG_FRAMEWORK OFF CACHE BOOL "" FORCE)
        set(PNG_EXECUTABLES OFF CACHE BOOL "" FORCE)
        set(PNG_BUILD_ZLIB OFF CACHE BOOL "" FORCE)
        FetchContent_MakeAvailable(m64p_libpng)
        set_target_properties(png_static PROPERTIES POSITION_INDEPENDENT_CODE ON)
        set(_m "${m64p_core_SOURCE_DIR}/src")
        set(_m64p_srcs
            api/callbacks.c api/common.c api/config.c api/debugger.c api/frontend.c api/vidext.c
            backends/api/video_capture_backend.c backends/plugins_compat/audio_plugin_compat.c backends/plugins_compat/input_plugin_compat.c
            backends/clock_ctime_plus_delta.c backends/dummy_video_capture.c backends/file_storage.c
            device/cart/cart.c device/cart/af_rtc.c device/cart/cart_rom.c device/cart/eeprom.c device/cart/flashram.c device/cart/is_viewer.c device/cart/sram.c
            device/controllers/game_controller.c device/controllers/vru_controller.c device/controllers/paks/biopak.c device/controllers/paks/mempak.c
            device/controllers/paks/rumblepak.c device/controllers/paks/transferpak.c
            device/dd/dd_controller.c device/dd/disk.c device/device.c device/gb/gb_cart.c device/gb/mbc3_rtc.c device/gb/m64282fp.c
            device/memory/memory.c device/pif/bootrom_hle.c device/pif/cic.c device/pif/n64_cic_nus_6105.c device/pif/pif.c
            device/r4300/cached_interp.c device/r4300/cp0.c device/r4300/cp1.c device/r4300/cp2.c device/r4300/idec.c device/r4300/interrupt.c
            device/r4300/pure_interp.c device/r4300/r4300_core.c device/r4300/tlb.c
            device/rcp/ai/ai_controller.c device/rcp/mi/mi_controller.c device/rcp/pi/pi_controller.c device/rcp/rdp/fb.c device/rcp/rdp/rdp_core.c
            device/rcp/ri/ri_controller.c device/rcp/rsp/rsp_core.c device/rcp/si/si_controller.c device/rcp/vi/vi_controller.c device/rdram/rdram.c
            main/main.c main/util.c main/cheat.c main/eventloop.c main/rom.c main/savestates.c main/screenshot.c main/sdl_key_converter.c main/workqueue.c
            plugin/plugin.c plugin/dummy_video.c plugin/dummy_audio.c plugin/dummy_input.c plugin/dummy_rsp.c
            osal/dynamiclib_unix.c osal/files_macos.c)
        list(TRANSFORM _m64p_srcs PREPEND "${_m}/")
        set(_sub "${m64p_core_SOURCE_DIR}/subprojects")
        add_library(mupen64plus_core SHARED ${_m64p_srcs} ${_sub}/md5/md5.c ${_sub}/minizip/ioapi.c ${_sub}/minizip/zip.c ${_sub}/minizip/unzip.c)
        set_target_properties(mupen64plus_core PROPERTIES OUTPUT_NAME mupen64plus PREFIX "lib" SUFFIX ".dylib"
            LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/emu" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/emu"
            C_VISIBILITY_PRESET hidden POSITION_INDEPENDENT_CODE ON BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "@loader_path/..")
        target_compile_definitions(mupen64plus_core PRIVATE NO_ASM M64P_PARALLEL NOCRYPT NOUNCRYPT)
        target_compile_options(mupen64plus_core PRIVATE -fno-strict-aliasing -w)
        target_include_directories(mupen64plus_core PRIVATE ${_m} ${_m}/asm_defines ${_sub}/md5 ${_sub}/xxhash ${_sub}/minizip)
        target_link_libraries(mupen64plus_core PRIVATE SDL2::SDL2 ZLIB::ZLIB png_static "-framework CoreFoundation" "-framework OpenGL")
        # the core reads mupen64plus.ini / mupencheat.txt from the data path RetroHub gives it (= the emu dir, same as the Windows layout)
        add_custom_command(TARGET mupen64plus_core POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory ${m64p_core_SOURCE_DIR}/data ${CMAKE_BINARY_DIR}/bin/emu)
    else()
        message(STATUS "libmupen64plus.dylib target skipped: system zlib not found")
    endif()
endif()

include(src/beetle_psx/fetch.cmake)   # pinned Beetle PSX tree + generated PS1 serial database (before hubcommon)
# libchdr (BSD-3-Clause, github.com/rtissera/libchdr) pinned to commit 47d7941: reads .chd disc images (PS1/PS2) in src/common/disc_id.cpp.
# It bundles lzma, zstd and miniz; its miniz symbols are renamed (third_party/chdr_miniz_rename.h, force-included) so they cannot
# clash with the repo's own miniz (hubminiz).
FetchContent_Declare(libchdr
    URL https://github.com/rtissera/libchdr/archive/47d794151b2b64f6aba60304e6480f4f5a2bc24b.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
set(CHDR_WANT_TESTS OFF CACHE BOOL "" FORCE)
set(WITH_LZMA_ASM OFF CACHE BOOL "" FORCE)
set(INSTALL_STATIC_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(libchdr)
if(MSVC)
    foreach(t chdr-static miniz)
        target_compile_options(${t} PRIVATE /FI${CMAKE_CURRENT_SOURCE_DIR}/src/common/third_party/chdr_miniz_rename.h /W0)
    endforeach()
    target_compile_options(chdr-lzma PRIVATE /W0)
    target_compile_options(zstd PRIVATE /W0)
else()
    foreach(t chdr-static miniz)   # same symbol renaming with clang (-include), or binaries linking hubminiz too get duplicate symbols
        target_compile_options(${t} PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/src/common/third_party/chdr_miniz_rename.h)
    endforeach()
endif()

add_subdirectory(src/common)
add_subdirectory(src/saves)
add_subdirectory(src/net)
add_subdirectory(src/n64run)
add_subdirectory(third_party/rcheevos)   # RetroAchievements rcheevos (vendored, see THIRD_PARTY.md)
add_subdirectory(src/cheevos)
add_subdirectory(src/retrorun)
add_subdirectory(src/mgba_link)
add_subdirectory(src/sameboy_rb)
add_subdirectory(src/beetle_psx)
add_subdirectory(src/stream)
add_subdirectory(src/hub)

# ---- Tests (ctest) ----
# Offline (no network, no emulator): ctest -C Release -LE online
# Online (hit the live netplay/friends server): ctest -C Release -L online
enable_testing()
# Online tests require RETROHUB_TEST_SERVER (a LOCAL worker) at run time; production is refused unless RETROHUB_ALLOW_PROD_TESTS=1.
# Nothing is baked into the command lines, so set the env var when running ctest; never configure a URL here.

add_test(NAME json_test COMMAND json_test)
add_test(NAME plat_crypto_test COMMAND plat_crypto_test)   # plat_crypto: MD5/SHA-1/SHA-256/SHA-512, HMAC, random (known vectors)
if(APPLE)
    add_test(NAME plat_http_test COMMAND plat_http_test)   # plat_http: NSURLSession HTTP + WebSocket against a loopback server
    add_test(NAME plat_proc_test COMMAND plat_proc_test)   # plat_proc: posix_spawn args/cwd/env/exit codes, kill_tree, libproc lookups
endif()
if(APPLE)   # bash twin of qa/gb_gba_synctest.ps1 (needs scripts/fetch-cores.sh first; exits 77 = skipped without the cores)
    add_test(NAME gb_gba_synctest COMMAND bash ${CMAKE_SOURCE_DIR}/qa/gb_gba_synctest.sh ${CMAKE_BINARY_DIR})
    set_tests_properties(gb_gba_synctest PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600 ENVIRONMENT "RETROHUB_QA=1;RETRORUN_MUTE=1")
endif()
add_test(NAME runner_ctl_test COMMAND runner_ctl_test)   # hub<->runner control file, ack, slot/shot paths
add_test(NAME cheevos_test COMMAND cheevos_test)   # RetroAchievements: config/cache, hardcore rules, mocked login + rc_client session (no network, no RA account)
add_test(NAME osd_test COMMAND osd_test)   # OSD toast queue + font renderer
add_test(NAME prefs_test COMMAND prefs_test)   # synced account prefs: field-wise merge, library favorites mirror
add_test(NAME save_import_test COMMAND save_import_test)   # Bring your saves (Wave 3 L4)
add_test(NAME profile_test COMMAND profile_test)   # social profile + reaction tally logic
add_test(NAME winutil_test COMMAND winutil_test)
add_test(NAME durable_write_test COMMAND durable_write_test)   # crash-safe commit helper: replace, held-open destination, non-ASCII + long paths (temp dirs)
add_test(NAME u8file_test COMMAND u8file_test)   # UTF-8 path file helpers + account_code.txt legacy migration (temp dirs, multi-script names)
add_test(NAME starthint_test COMMAND starthint_test)
add_test(NAME hint_popup_test COMMAND hint_popup_test)
add_test(NAME cheats_test COMMAND cheats_test)                         # cheat file model + code parsing per format
add_test(NAME hubcommon_test COMMAND hubcommon_test)
add_test(NAME patcher_test COMMAND patcher_test)   # ROM patch engine: IPS/UPS/BPS/VCDIFF round trips, real xdelta3 fixtures, fuzzing, apply_file (scratch dirs only)
add_test(NAME hublibrary_test COMMAND hublibrary_test)
add_test(NAME hubkanto_test COMMAND hubkanto_test)                       # Kanto Together: package, install, rom pick, output parsing
add_test(NAME hubkantopad_test COMMAND hubkantopad_test)               # Kanto Together mGBA gamepad config writer
add_test(NAME nes_snes_test COMMAND nes_snes_test)                 # NES/SNES headers, scan, cheats, profiles, settings
if(WIN32)   # PowerShell script: bash port pending on macOS
  add_test(NAME runner_speed_headless COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_SOURCE_DIR}/qa/speed_headless.ps1)   # retrorun --headless --realtime: quick-menu speed steps 0.25x..Max, 1x restore, rapid changes, input off (skips without retrorun)
endif()
if(WIN32)
  set_tests_properties(runner_speed_headless PROPERTIES TIMEOUT 1200 SKIP_RETURN_CODE 77 RUN_SERIAL TRUE)   # wall-clock fps ratios: serial; exits 77 (skipped: machine too busy) when the 1x windows never steady
endif()
if(WIN32)   # PowerShell script: bash port pending on macOS
  add_test(NAME nes_snes_smoke COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_SOURCE_DIR}/qa/nes_snes_synctest.ps1)   # Nestopia + Snes9x headless run, .srm write, rollback SyncTest (skips without the cores)
endif()
if(WIN32)   # PowerShell script: bash port pending on macOS
  add_test(NAME gb_gba_synctest COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_SOURCE_DIR}/qa/gb_gba_synctest.ps1)   # Gambatte/SameBoy/mGBA headless run, .srm write, rollback SyncTest on generated homebrew ROMs (skips without the cores)
endif()
if(WIN32)
  set_tests_properties(gb_gba_synctest PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600 ENVIRONMENT "RETROHUB_QA=1")
endif()
add_test(NAME findgames_test COMMAND findgames_test)                   # Find my games: collapse/rank + scratch-tree scan
add_test(NAME hub_friend_games_test COMMAND hub_friend_games_test)   # greyed-out friend games: identity, ghosts, badge text, publish hash/debounce
add_test(NAME hub_gamepack_test COMMAND hub_gamepack_test)           # GamePack: Drive listing HTML parse, entity decode, safe names (no network)
add_test(NAME hub_discover_test COMMAND hub_discover_test ${CMAKE_SOURCE_DIR}/data/recommended.json ${CMAKE_SOURCE_DIR}/data/gameinfo.tsv)   # Discover: recommended.json schema (13 consoles, fields, no dupes, no URLs) + library/pack status matching
if(WIN32)   # PowerShell script: bash port pending on macOS
add_test(NAME pack_install_e2e COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_SOURCE_DIR}/qa/pack_install_e2e.ps1)   # pack install -> scan -> ghost dropped -> unpack, fake Drive on loopback
set_tests_properties(pack_install_e2e PROPERTIES SKIP_RETURN_CODE 77)   # fw2-ci: the script exits 77 when qa_gamepack.exe or python is missing
endif()
add_test(NAME hub_boot_art_test COMMAND hub_boot_art_test)   # boot-animation art: every System has console + media art
add_test(NAME hub_theme_test COMMAND hub_theme_test)   # every theme preset defines every palette slot and meets text contrast
add_test(NAME hub_picker_test COMMAND hub_picker_test)   # room game picker: search, chips, sections, virtual layout
add_test(NAME hub_ps2_online_test COMMAND hub_ps2_online_test)   # PS2 online: readiness reasons, retrorun args, exit texts, pinned LRPS2 download
add_test(NAME hub_online_caps_test COMMAND hub_online_caps_test)   # supports_online <-> launch_online branches (table-driven)
add_test(NAME hub_launch_text_test COMMAND hub_launch_text_test)   # double-launch guard, host-side wording of guest failures, UTF-8 launch files
add_test(NAME ps1_test COMMAND ps1_test)                                 # PlayStation: serials, catalog, synthetic discs, BIOS discovery (scratch dirs)
add_test(NAME cheats_db_test COMMAND cheats_db_test)
add_test(NAME psarchive_test COMMAND psarchive_test)                       # PS1/PS2 disc archives: identify by name/DB, truncated, extract+confirm (scratch dirs)
if(WIN32)   # PowerShell script: bash port pending on macOS
  add_test(NAME archives_headless COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_SOURCE_DIR}/qa/archives_headless.ps1)   # GBA .zip, NES/SNES/N64 .7z, PS1 cue/bin .zip unpacked + retrorun --headless
endif()
if(WIN32)
  set_tests_properties(archives_headless PROPERTIES SKIP_RETURN_CODE 77)
endif()
add_test(NAME verify_test COMMAND verify_test ${CMAKE_SOURCE_DIR}/data/known_dumps.bin)   # L3: known-dump list parse, z64/iNES/SNES normalization, hash cache, runner
find_package(Python3 QUIET COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME known_dumps_gen_selftest COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/gen_known_dumps.py --selftest)
endif()
add_test(NAME archives_all_test COMMAND archives_all_test)              # .zip/.7z of every system: keys, rescans, re-unpack, rom-cache (scratch dirs)
add_test(NAME gamepack2_layout_test COMMAND gamepack2_layout_test)                  # the user's real GamePack2 folder layout (odd names, ROMS / EMULATEURS / BIOS / __MACOSX junk): every game once, right system, stable key (scratch dir)
add_test(NAME scancancel_test COMMAND scancancel_test)                  # cancelled scan: prompt, cache untouched, full rescan; clear/trim vs unpack exclusion (scratch dirs)
add_test(NAME formats_matrix_test COMMAND formats_matrix_test --quiet)         # every console x container/layout/name: identify, title, key, unpack on Play, launch path, unknown files reported, small rom-cache limit (scratch dirs)
set_tests_properties(formats_matrix_test PROPERTIES TIMEOUT 900)
add_test(NAME addgames_test COMMAND addgames_test)                     # Add games: console sorting, destination, dedupe, copy job (scratch dirs)
add_test(NAME hubgamesettings_test COMMAND hubgamesettings_test)
add_test(NAME hubdolphincheats_test COMMAND hubdolphincheats_test)   # GameCube cheats: gecko/ar_gc + Dolphin GameSettings ini writer
add_test(NAME hubcheatstore_test COMMAND hubcheatstore_test)   # cheat choices: persistence/merge/custom codes/online rules/save backup
add_test(NAME hubcontrols_test COMMAND hubcontrols_test)             # controller profiles: defaults == old hardcoded maps
if(WIN32)   # PowerShell script: bash port pending on macOS
  add_test(NAME live_controls_headless COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_SOURCE_DIR}/qa/live_controls.ps1 -Root ${CMAKE_SOURCE_DIR})   # reload_controls: a rewritten profile changes the mapped mask of a running headless retrorun
endif()
if(WIN32)
  set_tests_properties(live_controls_headless PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)
endif()
add_test(NAME retrorun_ds_test COMMAND retrorun_ds_test)
add_test(NAME retrorun_fx_test COMMAND retrorun_fx_test)
add_test(NAME retrorun_dslink_test COMMAND retrorun_dslink_test)
add_test(NAME retrorun_link_test COMMAND retrorun_link_test)
add_test(NAME retrorun_rollback_test COMMAND retrorun_rollback_test)
add_test(NAME retrorun_port_plan_test COMMAND retrorun_port_plan_test)   # per-system port devices, 4-pad adapter rules, offline player count
add_test(NAME retrorun_slot2_test COMMAND retrorun_slot2_test)   # Wave 3 X3: DS Slot-2 refusal rules, subsystem pick, save copy-back, backup pruning
add_test(NAME hub_palpark_test COMMAND hub_palpark_test)   # Wave 3 X3: Pal Park rows, choice order, save matching, args, stored choice
if(WIN32)   # PowerShell script: bash port pending on macOS
  add_test(NAME palpark_headless COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_SOURCE_DIR}/qa/palpark_headless.ps1 -Root ${CMAKE_SOURCE_DIR})   # retrorun --slot2-* flags parsed offline, refused with --net / --ds-link
endif()
if(WIN32)
  set_tests_properties(palpark_headless PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600)
endif()
add_test(NAME retrorun_rewind_test COMMAND retrorun_rewind_test)   # rewind ring size/limits, rewind->replay hashes, run-ahead == normal shifted (fake core)
add_test(NAME retrorun_savewrite_test COMMAND retrorun_savewrite_test)   # save writes: one attempt in game, flushed + retried at exit while the old save is held
add_test(NAME clip_test COMMAND clip_test)   # frame ring caps + MP4 encode and decode round trip (Media Foundation, no window)
add_test(NAME retrorun_rollback_stall_test COMMAND retrorun_rollback_stall_test)
add_test(NAME retrorun_dropin_test COMMAND retrorun_dropin_test)   # drop-in: admit frame, joiner takeover, 2-4 peers, old peer refusal, crashed joiner
add_test(NAME retrorun_joinid_test COMMAND retrorun_joinid_test)   # join fingerprint game id: zip vs unpacked, NES/SNES/N64 headers, disc sheets + serials
add_test(NAME retrorun_resync_test COMMAND retrorun_resync_test)   # desync recovery: host state transfer, 2-4 peers, loss, give-up after 3
if(WIN32)   # PowerShell script: bash port pending on macOS
  add_test(NAME ps1_synctest COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_SOURCE_DIR}/qa/ps1_synctest.ps1)   # Beetle PSX rollback SyncTest on homebrew discs (skips without the core / python)
endif()
if(WIN32)
  set_tests_properties(ps1_synctest PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 900 ENVIRONMENT "RETROHUB_QA=1")
endif()
if(WIN32)   # PowerShell script: bash port pending on macOS
  add_test(NAME ps1_discs COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_SOURCE_DIR}/qa/ps1_discs.ps1)   # 2-disc homebrew .m3u: libretro disk-control swap + rollback SyncTest with swap events
endif()
if(WIN32)
  set_tests_properties(ps1_discs PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600 ENVIRONMENT "RETROHUB_QA=1")
endif()
add_test(NAME hubhistory_test COMMAND hubhistory_test)
add_test(NAME hubsaves_test COMMAND hubsaves_test)
add_test(NAME hubsaves_cloud_test COMMAND hubsaves_cloud_test)   # e2e part runs only with RETROHUB_TEST_SAVES_URL (qa\saves_cloud.ps1)
add_test(NAME hubsaves_engine_test COMMAND hubsaves_engine_test)   # cloud saves v2 engine against an in-process mock Worker (loopback only)
add_test(NAME hubsaves_wire_fuzz_test COMMAND hubsaves_wire_fuzz_test)   # hostile server replies: malformed / truncated / huge / NUL inputs rejected safely (offline)
add_test(NAME hub_logic_test COMMAND hub_logic_test)
add_test(NAME hub_homefun_test COMMAND hub_homefun_test)               # attract mode idle/slideshow, Surprise-me weighting + reel, Wrapped aggregation
add_test(NAME hub_continue_test COMMAND hub_continue_test)           # Home Continue hero: hero pick, backdrop source, relative time, Continue/Play label, Jump back in row
add_test(NAME hub_playtime_test COMMAND hub_playtime_test)           # Steam-style play time: hours text, last played, game stats, stats strip
add_test(NAME hub_libcompact_test COMMAND hub_libcompact_test)       # library top area on small windows: compact threshold, icon-only fallback plan
add_test(NAME hub_option_rows_test COMMAND hub_option_rows_test)     # game option rows: every heading drawn, "Plays with" shows what runs, help texts
add_test(NAME hub_option_sections_test COMMAND hub_option_sections_test)   # game option pages: sections open by default, summaries, open / closed memory, controls, pill words
add_test(NAME hub_gamepage_test COMMAND hub_gamepage_test)           # game page layout: header tiers, buttons beside / under the title, icons, readable width, About columns
add_test(NAME hub_states_test COMMAND hub_states_test)              # save-state slot listing, resume wording, library sort
add_test(NAME hub_cases_test COMMAND hub_cases_test)   # Cases view: slot pose maths, case shapes, wrap/clamp, tab memory, flip/inspect modes, layout key round-trip
add_test(NAME hub_homescroll_test COMMAND hub_homescroll_test)   # Home wheel routing (vertical/horizontal/Shift/diagonal) + eased page spring
add_test(NAME hub_shelf_test COMMAND hub_shelf_test)   # Shelf view: media per console, row packing, focus movement, slide-out spring
add_test(NAME hub_libview_test COMMAND hub_libview_test)               # All Games layouts: A-Z jump runs, list column sort keys, virtual rows, settings round-trip
add_test(NAME hub_desk_test COMMAND hub_desk_test)                     # Library desk: groups, search, open/closed groups, row movement, virtual rows, ui_layout setting
add_test(NAME hub_uikit_test COMMAND hub_uikit_test)                   # UI kit layout math: paging, focus margin, scrollbar thumb, sheet split, dialog sizes, option columns, tabs
add_test(NAME hub_customize_test COMMAND hub_customize_test)   # custom shelves ops, Home composition, renames, rename-aware search
add_test(NAME hub_progress_test COMMAND hub_progress_test)   # completion status + notes, smart shelf rule evaluation
add_test(NAME hub_recycle_test COMMAND hub_recycle_test)              # screenshot delete: Recycle Bin helper seams (no real bin call)
add_test(NAME hub_console_names_test COMMAND hub_console_names_test)   # every console has a full and a short on-screen name
add_test(NAME hub_osk_test COMMAND hub_osk_test)                       # OSK key layout / edit logic / folder browser (scratch dirs)
add_test(NAME hub_convenience_test COMMAND hub_convenience_test)   # Discord frames + opt-in gate, diagnostics exclusion, NAT verdict (loopback STUN), pad glyphs, palette ranking
add_test(NAME hub_crashlog_test COMMAND hub_crashlog_test $<TARGET_FILE:hub_crashlog_test_helper>)   # hub.log rotation/header/scrub, crash report format, diag zip (non-ASCII dir), child-process crash of a windowless helper (temp dirs)
set_tests_properties(hub_crashlog_test PROPERTIES TIMEOUT 300)
add_test(NAME hub_session_test COMMAND hub_session_test)               # Smash save migrate, post-exit rules, queued join (scratch dirs only)
add_test(NAME hub_qm_test COMMAND hub_qm_test)
add_test(NAME hub_tex_cache_test COMMAND hub_tex_cache_test)         # thumbnail texture caches never free a texture drawn this frame (tex_cache_logic.h)
add_test(NAME hub_qm_nav_test COMMAND hub_qm_nav_test)               # quick menu controls: release gate, repeat, row nav (qm_nav.h)
add_test(NAME hub_disc_id_test COMMAND hub_disc_id_test)              # PS1/PS2 serials: file-name serial, SYSTEM.CNF boot line, normalisation (pure strings)
add_test(NAME hub_resume_more_test COMMAND hub_resume_more_test)      # auto-resume guard: newest battery pick, remembered answers, per-system table, newer-save decision (temp dir)
add_test(NAME hub_tiles_logic_test COMMAND hub_tiles_logic_test)      # tile file-size wording and cover-less initials (pure strings)
add_test(NAME hub_ext_media_logic_test COMMAND hub_ext_media_logic_test)   # was-the-capture-black check on synthetic BGRA buffers
add_test(NAME hub_save_jobs_logic_test COMMAND hub_save_jobs_logic_test)   # sync / import result wording
# Headless end-to-end quick menu run: RetroHub.exe on SDL's dummy video driver, input only from an SDL virtual game controller (real pads are
# never opened), 13 scenarios incl. the phantom press from quickmenu.log (src/hub/qm_e2e.cpp). No window, no audio.
find_program(RETROHUB_POWERSHELL NAMES powershell pwsh)   # shared guard for PowerShell-based tests
if(RETROHUB_POWERSHELL)   # no PowerShell on macOS/Linux: don't register the test (ctest would report "Unable to find executable")
add_test(NAME hub_qm_e2e COMMAND ${RETROHUB_POWERSHELL} -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_SOURCE_DIR}/qa/qm_e2e.ps1 -Exe $<TARGET_FILE:RetroHub>)
set_tests_properties(hub_qm_e2e PROPERTIES TIMEOUT 900 LABELS gui RUN_SERIAL TRUE)   # gui: needs a desktop session; CI skips these (-LE "online|gui")
endif()
add_test(NAME hub_launchset_test COMMAND hub_launchset_test)
add_test(NAME hub_launch_logic_test COMMAND hub_launch_logic_test)   # fw2-ci: runner/core choice, title + save-stem quoting, resume rules, launch guard (pure)
add_test(NAME hub_dolphin_speed_test COMMAND hub_dolphin_speed_test)   # DSU speed pad: ini text, press sequencing, title parsing, loopback (offline)
# Live: boots Dolphin 2509 (deps\dolphin) on a hidden desktop with a generated homebrew .dol, muted, throwaway user dir; drives speed via the DSU pad
# and measures the achieved speed from the guest's PowerPC timebase (read from Dolphin's memory; Dolphin 2509 shows no speed in its title). Offline (loopback only) but slow (~1 min) and needs deps\dolphin: label `dolphin`; exclude with -LE dolphin. Skips (77) if absent.
add_test(NAME hub_dolphin_speed_live COMMAND hub_dolphin_speed_live --dolphin ${CMAKE_SOURCE_DIR}/deps/dolphin --work ${CMAKE_BINARY_DIR}/dolphin_speed_work)
set_tests_properties(hub_dolphin_speed_live PROPERTIES LABELS "dolphin;gui" SKIP_RETURN_CODE 77 TIMEOUT 300)
add_test(NAME hub_boot_anim_test COMMAND hub_boot_anim_test)           # start animation: media map, timeline, launch rules, state machine, settings
add_test(NAME real_boot_test COMMAND real_boot_test)                       # real console startup: own IPL/BIOS detection, config edits, custom sound decode
add_test(NAME hub_art_test COMMAND hub_art_test)                       # offline: no --live
add_test(NAME hub_gameinfo_test COMMAND hub_gameinfo_test)   # game info: offline metadata, Wikidata matching on recorded fixtures, cache
add_test(NAME hub_gameinfo_rows_test COMMAND hub_gameinfo_rows_test)   # shared detail info rows: unknown hidden, rating folded into Released, order preserved (pure)
add_test(NAME hub_updater_test COMMAND hub_updater_test --offline)     # unit checks only
if(WIN32)   # Win32 update applier only (see src/hub/CMakeLists.txt)
  add_test(NAME hub_apply_test COMMAND hub_apply_test $<TARGET_FILE:RetroHub>)   # scratch dirs only, never relaunches
endif()
add_test(NAME hub_shell_test COMMAND hub_shell_test)
add_test(NAME hub_changelog_test COMMAND hub_changelog_test ${CMAKE_SOURCE_DIR}/data/changelog.json)   # patch notes parser + show-once rule
add_test(NAME hub_welcome_test COMMAND hub_welcome_test)   # Welcome back card: versions since, collapse/cap, labels, keyword->page, show/defer rules
add_test(NAME hub_gamenight_test COMMAND hub_gamenight_test)     # game night plans: DM tag, reminder timing, persistence
add_test(NAME hub_padspots_test COMMAND hub_padspots_test)       # controller reach: which toast Y presses, Sort chip arrow and reverse keys
add_test(NAME hub_dialogs2b_test COMMAND hub_dialogs2b_test)     # batch 2b dialogs: game night card row / dialog lifetime, avatar grid, Kanto dialog order
add_test(NAME hub_notice_test COMMAND hub_notice_test)           # toasts placed clear of a real dialog (fallback over it), friend cards hidden over one with their clock stopped
add_test(NAME hub_group_test COMMAND hub_group_test)             # recent groups + notification history persistence/expiry
add_test(NAME hub_rivals_test COMMAND hub_rivals_test)         # rivalry result parsing, ranking, storage union, head-to-head
add_test(NAME hub_results_test COMMAND hub_results_test)       # Plan 4: match results (ranks, mid-run watcher) + auto-resume guard (saves-F1)
add_test(NAME hub_party_test COMMAND hub_party_test)           # Plan 4: party mode reducer, points, shuffle, votes
add_test(NAME hub_bracket_test COMMAND hub_bracket_test)       # Plan 4: brackets (single/double elimination) + Elo
add_test(NAME hub_cheat_view_test COMMAND hub_cheat_view_test)   # cheats list display: de-duplication, version suffix
add_test(NAME hub_pad_name_test COMMAND hub_pad_name_test)         # Controllers page: device label without a repeated brand
add_test(NAME hubchallenge_test COMMAND hubchallenge_test)   # Plan 4 p4-social: challenge cards, leaderboard, rules, attach helpers (pure)
add_test(NAME hub_tpak_test COMMAND hub_tpak_test)             # Plan 4 W3 X1: Transfer Pak matching, save file, backups, args
add_test(NAME hub_hack_test COMMAND hub_hack_test)             # Plan 4: ROM hack keys, base finder, hack.json
if(WIN32)
add_test(NAME rh_helper_test COMMAND rh_helper_test $<TARGET_FILE:rh-helper> ${CMAKE_SOURCE_DIR}/data/helpers)   # rh-helper: script allowlist, path rejection, command-line split, exit codes
endif()
add_test(NAME hub_popup_guard_test COMMAND hub_popup_guard_test)   # never pop up over a game: guard logic + lint of every raise/show/MessageBox/synthetic-input site in src/hub and src/common
add_test(NAME hub_display_test COMMAND hub_display_test)            # window placement (monitor gone / off screen / maximized), UI scale, reduce-motion default
add_test(NAME hub_font_size_test COMMAND hub_font_size_test)            # "Larger small text" font pixel sizes
add_test(NAME hub_input_gate_test COMMAND hub_input_gate_test)   # a pad press polled by ImGui's SDL backend never reaches the UI while a game owns the pad; picker focus guard
add_test(NAME hub_idle_test COMMAND hub_idle_test)                  # idle throttle: when the hub may skip drawing a frame (pumps keep their cadence)
add_test(NAME hub_toast_test COMMAND hub_toast_test)                  # toast XML/activation/policy with a mock notifier (no real toasts)
add_test(NAME hub_wizard_test COMMAND hub_wizard_test)
add_test(NAME hub_emu_error_text_test COMMAND hub_emu_error_text_test)   # plain wording for emulator install failures
add_test(NAME hub_cloud_ui_test COMMAND hub_cloud_ui_test)             # cloud saves v2 status/label/dialog logic
add_test(NAME hub_tv_test COMMAND hub_tv_test)   # TV mode scale, hero, Run-key value, clock, avatar plan
add_test(NAME hub_username_test COMMAND hub_username_test)        # username rules, suggestions, availability checker, wizard name step
add_test(NAME hub_toast_win_test COMMAND hub_toast_win_test)               # real WinRT apartment init + XML load, nothing shown
add_test(NAME hub_invite_test COMMAND hub_invite_test)                   # invite parsing + pipe handoff (no network, no windows)
add_test(NAME hub_uisound_test COMMAND hub_uisound_test)   # menu UI sounds + ambient render non-silent within limits; mute policy (not played)
add_test(NAME hub_bootsound_test COMMAND hub_bootsound_test)       # procedural startup sounds render to WAVs (not played)
add_test(NAME hub_gcnp_test COMMAND hub_gcnp_test)                     # GameCube netplay spec/config (no network)
add_test(NAME dsu_test COMMAND dsu_test)   # DSU packets + loopback server round trip
add_test(NAME hub_gbalink_test COMMAND hub_gbalink_test)                 # GameCube <-> GBA link (offline, temp dir)
add_test(NAME hub_emuproc_test COMMAND hub_emuproc_test)           # emulator process lane: mlc_path entities, env restore, suspended spawn, session journal (temp dirs, no emulator)
add_test(NAME hub_emu_test COMMAND hub_emu_test)                     # 3DS/Wii U parsers, save mapping, config (no network)
add_test(NAME hub_wiiu_test COMMAND hub_wiiu_test)               # offline Wii U: meta.xml/.wua, own-Cemu settings backup+revert, profiles, saves, archives, art names
add_test(NAME hub_ps2_test COMMAND hub_ps2_test)                   # PS2: images, BIOS, PCSX2.ini, pads, card session (no network)
add_test(NAME hub_ext_pads_test COMMAND hub_ext_pads_test)           # external emulators' pad configs for 1-4 fake pads (PCSX2 multitap, Dolphin ports, Cemu players, Azahar, PPSSPP)
add_test(NAME hub_emucfg_test COMMAND hub_emucfg_test)                   # emulator config writers: durable commit, managed Cemu graphic packs, analog clamp, PPSSPP controls merge
add_test(NAME hub_hookshot_test COMMAND hub_hookshot_test)           # Hookshot: ready/stamp, use_for + switch.runner, vault <-> Hookshot save session (temp dirs)
add_test(NAME hub_nx_runner_test COMMAND hub_nx_runner_test)         # Fritchii runner: save sync across Lichii / Fritchii / vault (newest wins, backups), shader + key seed (temp dirs, no network)
add_test(NAME hub_switch_test COMMAND hub_switch_test)               # Switch (Lichii): qt-config.ini merge, controls, profiles.dat, keys/firmware import, save session (no network)
add_test(NAME hub_hookshot_saves_qa COMMAND hub_hookshot_saves_qa)   # QA: Hookshot <-> Lichii saves through one vault (temp dirs; qa\hookshot_saves.ps1)
add_test(NAME hub_hookshot_build_test COMMAND hub_hookshot_build_test)   # Hookshot build: protocol parser, jobs, hashes, pins, requirement texts, folder swap keeps user\ (temp dirs, no network)
add_test(NAME hub_psp_test COMMAND hub_psp_test)                   # PSP: SFO/ISO/CSO/CHD/PBP ids (synthetic), PS1-vs-PSP, scan, SAVEDATA session, PPSSPP config (no network)
add_test(NAME hub_wii_test COMMAND hub_wii_test)                   # Wii (Dolphin): ISO/RVZ/WIA/WBFS/CISO/GCZ ids, GameTDB split, WiimoteNew.ini, NAND save session (no network)
add_test(NAME nuprepair_test COMMAND nuprepair_test)           # Switch .nup damaged-file repair: synthetic NUPs, stand-in rule, apply / ensure / remove, manifest (temp dirs)
add_test(NAME hub_nx_test COMMAND hub_nx_test)                     # Switch / Switch 2: PFS0/XCI/NRO/NPDM ids, loose exefs dumps, scan + cache nx2 (synthetic, no network)
add_test(NAME hub_np3ds_test COMMAND hub_np3ds_test)
add_test(NAME stream_core_test COMMAND stream_core_test)            # remote play: packetizer, FEC, NACK, jitter buffer, codecs, bitrate
add_test(NAME n64run_lockstep_test COMMAND n64run_lockstep_test)
add_test(NAME n64run_spectate_test COMMAND n64run_spectate_test)
add_test(NAME n64run_dropagree_test COMMAND n64run_dropagree_test)
add_test(NAME n64run_resync_test COMMAND n64run_resync_test)
add_test(NAME n64run_dropin_test COMMAND n64run_dropin_test)
add_test(NAME n64run_match_test COMMAND n64run_match_test)
add_test(NAME n64run_match_result_test COMMAND n64run_match_result_test)
add_test(NAME n64run_corner_test COMMAND n64run_corner_test)
add_test(NAME n64run_det_gfx_test COMMAND n64run_det_gfx_test)
add_test(NAME n64run_gs_cheat_test COMMAND n64run_gs_cheat_test)
add_test(NAME n64run_testinput_test COMMAND n64run_testinput_test)
add_test(NAME n64run_save_sync_test COMMAND n64run_save_sync_test)    # simulated network only
add_test(NAME n64run_mempak_test COMMAND n64run_mempak_test)          # controller pak policy (no network)

# Online: need the live server.
add_test(NAME hubreconnect_test COMMAND hubreconnect_test)   # Session WS reconnect state machine (offline)
add_test(NAME hubnet_blip_test COMMAND hubnet_test)   # WS blip mid-session: sessions survive (needs the local server; online)
set_tests_properties(hubnet_blip_test PROPERTIES ENVIRONMENT "HUBNET_BLIP_TEST=1;RETROHUB_QA=1")
add_test(NAME hub_gcfw_latency COMMAND hub_gcfw_latency)   # GC forwarder delay through the local server (online)
set_tests_properties(hub_gcfw_latency PROPERTIES LABELS online)
add_test(NAME hubnet_test COMMAND hubnet_test)                           # server: $RETROHUB_TEST_SERVER at run time
add_test(NAME hubattach_test COMMAND hubattach_test)                     # DM attachment round trip; server: $RETROHUB_TEST_SERVER at run time (local wrangler)
add_test(NAME hubfriends_offline_test COMMAND hubfriends_test)   # fw2-ci: the offline half of test_friends.cpp (identity/parsing), no server needed
set_tests_properties(hubfriends_offline_test PROPERTIES ENVIRONMENT "HUBFRIENDS_OFFLINE=1")
add_test(NAME hubfriends_test COMMAND hubfriends_test)                   # server: $RETROHUB_TEST_SERVER at run time
add_test(NAME hubidbackup_test COMMAND hubidbackup_test)               # identity backup outside the install folder (offline, temp dirs)
add_test(NAME hubws_error_text_test COMMAND hubws_error_text_test)   # WebSocket error -> player text table (offline, pure)
add_test(NAME hubws_close_test COMMAND hubws_close_test)   # WebSocket close never blocks (local loopback server only)
add_test(NAME hubfriends_dedupe_test COMMAND hubfriends_dedupe_test)   # friends list: one entry per uid (no network)
add_test(NAME hubfriends_outbox_test COMMAND hubfriends_outbox_test)   # offline outbox rules (no network)
add_test(NAME hubfriends_live_test COMMAND hubfriends_live_test)         # socket liveness rules (no network)
add_test(NAME hub_iconrefresh_test COMMAND hub_iconrefresh_test)           # shortcut icon refresh: once per version, idle only
add_test(NAME hub_hangwatch_test COMMAND hub_hangwatch_test)           # Lichii exit-hang watchdog decision (no network)
add_test(NAME hub_crashnote_test COMMAND hub_crashnote_test)             # "emulator crashed" note: exit-code classification + crash dump lookup (no network)
add_test(NAME hub_lockout_test COMMAND hub_lockout_test)               # whole-app lock verdict state machine (no network)
add_test(NAME hubadmin_test COMMAND hubadmin_test)                       # owner dashboard + account access rules (no network)
add_test(NAME hublink_test COMMAND hublink_test)                         # link-a-new-PC crypto/adopt/export (no network)
set_tests_properties(hubnet_test hublink_test n64run_save_sync_test n64run_lockstep_test n64run_testinput_test retrorun_link_test
                     retrorun_rollback_test retrorun_rollback_stall_test retrorun_resync_test retrorun_dropin_test retrorun_dslink_test hub_bootsound_test PROPERTIES ENVIRONMENT "RETROHUB_QA=1")   # QA-only env switches (HUBNET_LOOPBACK, N64RUN_TEST_INPUT)
add_test(NAME hub_updater_live_test COMMAND hub_updater_test)         # checks GitHub releases
set_tests_properties(hubnet_test hubnet_blip_test hubfriends_test hubattach_test hub_updater_live_test PROPERTIES LABELS online)
# fw2-ci: tests that need a real desktop session, windows, WinRT or Media Foundation encoders. Local runs keep them; CI runs ctest -LE "online|gui".
set_tests_properties(hint_popup_test hub_toast_win_test PROPERTIES LABELS gui)
if(NOT APPLE)
    set_tests_properties(clip_test PROPERTIES LABELS gui)   # Media Foundation encoders; on macOS clip_test (AVAssetWriter) is headless and runs offline
endif()
