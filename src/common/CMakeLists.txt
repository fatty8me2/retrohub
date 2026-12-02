# Shared JSON reader/writer + Windows helpers (UTF-8/UTF-16, exe dir, quoting, file I/O). Tiny static lib, no deps.
add_library(hubbase STATIC json.cpp winutil.cpp durable_write.cpp cheats.cpp runner_ctl.cpp start_hint.cpp hint_popup.cpp osd.cpp)
target_link_libraries(hubbase PUBLIC user32 gdi32)
target_sources(hubbase PRIVATE plat/plat_crypto.cpp)   # docs/MACOS.md: hashes / HMAC / random on both platforms
target_link_libraries(hubbase PUBLIC bcrypt)
if(APPLE)
    target_link_libraries(hubbase PUBLIC "-framework Security" "-framework CoreFoundation")
    target_sources(hubbase PRIVATE plat/plat_http_mac.mm plat/plat_crypto_gcm_mac.swift)   # NSURLSession HTTP + WebSocket; CryptoKit AES-GCM (CommonCrypto has no public GCM)
    set_source_files_properties(plat/plat_http_mac.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
    target_link_libraries(hubbase PUBLIC "-framework Foundation")
    target_sources(hubbase PRIVATE plat/plat_proc_mac.mm)   # posix_spawn / libproc / NSWorkspace / CoreGraphics process + window helpers
    set_source_files_properties(plat/plat_proc_mac.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
    target_link_libraries(hubbase PUBLIC "-framework AppKit" "-framework ApplicationServices")
endif()
add_executable(plat_crypto_test plat/test_plat_crypto.cpp)
target_link_libraries(plat_crypto_test PRIVATE hubbase)
if(APPLE)
    add_executable(plat_http_test plat/test_plat_http.cpp)
    target_link_libraries(plat_http_test PRIVATE hubbase)
    add_executable(plat_proc_test plat/test_plat_proc.cpp)
    target_link_libraries(plat_proc_test PRIVATE hubbase)
endif()
target_include_directories(hubbase PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(hubbase PUBLIC cxx_std_17)

add_executable(json_test test_json.cpp)
target_link_libraries(json_test PRIVATE hubbase)
add_executable(durable_write_test test_durable_write.cpp)
target_link_libraries(durable_write_test PRIVATE hubbase)
add_executable(u8file_test test_u8file.cpp)
target_link_libraries(u8file_test PRIVATE hubbase)
add_executable(winutil_test test_winutil.cpp)
target_link_libraries(winutil_test PRIVATE hubbase shell32)

add_library(hubcommon STATIC ps1.cpp ${PS1_DB_CPP} disc_id.cpp psp.cpp nx.cpp ps2.cpp ps2_db.cpp kanto.cpp kanto_pad.cpp controls.cpp game_settings.cpp games.cpp library.cpp emu_formats.cpp emu_saves.cpp wiiu_meta.cpp findgames.cpp addgames.cpp verify.cpp cheats.cpp cheats_db.cpp cheat_store.cpp dolphin_cheats.cpp gameinfo.cpp gametdb.cpp netgate.cpp real_boot.cpp prefs.cpp save_import.cpp)
target_include_directories(hubcommon PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(hubcommon PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(hubcommon PUBLIC cxx_std_17)
target_link_libraries(hubcommon PUBLIC hubbase ws2_32 PRIVATE bcrypt hubminiz chdr-static zstd)   # hubminiz: defined in src/saves (zipped ROMs)
target_include_directories(hubcommon PRIVATE ${libchdr_SOURCE_DIR}/deps/zstd-1.5.7)   # wiiu_meta.cpp: .wua (ZArchive) blocks are zstd

# ROM patch engine: IPS / UPS / BPS / VCDIFF (docs/PATCHES.md). VCDIFF secondary compression uses the LZMA SDK subset in
# third_party/lzma (public domain) and the DJW / FGK decoders derived from xdelta3 in third_party/xdelta3 (Apache-2.0).
target_sources(hubcommon PRIVATE patcher.cpp patcher_vcdiff.cpp
    ${CMAKE_SOURCE_DIR}/third_party/xdelta3/djw_decode.cpp ${CMAKE_SOURCE_DIR}/third_party/xdelta3/fgk_decode.cpp
    ${CMAKE_SOURCE_DIR}/third_party/lzma/LzmaDec.c ${CMAKE_SOURCE_DIR}/third_party/lzma/Lzma2Dec.c)
target_include_directories(hubcommon PRIVATE ${CMAKE_SOURCE_DIR}/third_party/xdelta3 ${CMAKE_SOURCE_DIR}/third_party/lzma)
if(MSVC)
    set_source_files_properties(${CMAKE_SOURCE_DIR}/third_party/lzma/LzmaDec.c ${CMAKE_SOURCE_DIR}/third_party/lzma/Lzma2Dec.c PROPERTIES COMPILE_OPTIONS /W0)
endif()
# Patcher test: round trips with in-test encoders, hand-built VCDIFF windows, real xdelta3 fixtures (testdata/patcher), fuzzing, apply_file.
add_executable(patcher_test test_patcher.cpp)
target_link_libraries(patcher_test PRIVATE hubcommon)
target_compile_definitions(patcher_test PRIVATE PATCHER_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata/patcher")

target_sources(hubcommon PRIVATE dump_check.cpp)   # incomplete-dump check (tests: hub_nx_test)
target_sources(hubcommon PRIVATE nup_repair.cpp)   # damaged-member repair for Switch .nup games (tests: nuprepair_test)

# Damaged-member repair: synthetic NUPs (stand-in choice, base + update merge, TOC bounds, apply / ensure / remove, manifest). Real-file QA: --scan / --apply / --ensure <file.nup> (never run by ctest).
add_executable(nuprepair_test test_nup_repair.cpp)
target_link_libraries(nuprepair_test PRIVATE hubcommon bcrypt)

# Console-only unit test (no WIN32 flag, so it stays a console app).
add_executable(hubcommon_test test_games.cpp)
target_link_libraries(hubcommon_test PRIVATE hubcommon)

# Per-game settings: defaults/merge/serialization/online filtering/emitters.
add_executable(hubgamesettings_test test_game_settings.cpp)
target_link_libraries(hubgamesettings_test PRIVATE hubcommon)

# Library (multi-system identification, scan, cache, state) test. Optional argv[1]: a real
# folder to scan and print.
add_executable(hublibrary_test test_library.cpp)
target_link_libraries(hublibrary_test PRIVATE hubcommon hubminiz)

# Archives (.zip/.7z) of every system: same key as the plain file, no re-identification on rescan, re-unpack on change, rom-cache API.
add_executable(archives_all_test test_archives_all.cpp)
target_link_libraries(archives_all_test PRIVATE hubcommon hubminiz)
add_executable(gamepack2_layout_test test_gamepack2_layout.cpp)
target_link_libraries(gamepack2_layout_test PRIVATE hubcommon hubminiz)

# Scan cancel (app exit) + ROM-cache clear/trim exclusion against a running scan (scratch dirs).
add_executable(scancancel_test test_scancancel.cpp)
target_link_libraries(scancancel_test PRIVATE hubcommon hubminiz)

# Formats matrix: every console x container/layout/name (loose, zip, 7z, rar, sub folders, junk, unicode, misfiled folders, unknown files, small rom-cache limit).
add_executable(formats_matrix_test test_formats_matrix.cpp)
target_link_libraries(formats_matrix_test PRIVATE hubcommon hubminiz)

# Verify my games: known-dump list parse, header / byte-order normalization, hash cache, background runner.
add_executable(verify_test test_verify.cpp)
target_link_libraries(verify_test PRIVATE hubcommon hubminiz)

add_executable(scan_bench scan_bench.cpp)   # QA: times scan_library cold/warm on real folders (scratch data dir)
target_link_libraries(scan_bench PRIVATE hubcommon)

# SDL half of the controller profiles (pad list, capture, gamecontrollerdb); the runners and the Controllers page link this.
add_library(hubcontrols_sdl STATIC controls_sdl.cpp)
target_include_directories(hubcontrols_sdl PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hubcontrols_sdl PUBLIC hubcommon SDL2::SDL2)

# Profile model, defaults-vs-legacy equivalence, storage, generated emulator configs' inputs.
add_executable(hubcontrols_test test_controls.cpp)
target_include_directories(hubcontrols_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../n64run ${CMAKE_CURRENT_SOURCE_DIR}/../retrorun)
target_link_libraries(hubcontrols_test PRIVATE hubcommon)

# NES / SNES: header detection, scan, cheat formats, profiles, settings.
add_executable(nes_snes_test test_nes_snes.cpp)
target_link_libraries(nes_snes_test PRIVATE hubcommon hubminiz)

# "Find my games": folder ranking / collapsing, emulator config parsers, bounded scan of a scratch tree.
add_executable(findgames_test test_findgames.cpp)
target_link_libraries(findgames_test PRIVATE hubcommon)

# Kanto Together (friend's FireRed co-op hack): package detection/install, ROM pick, launcher output parsing (scratch dirs only).
add_executable(hubkantopad_test test_kanto_pad.cpp)
target_link_libraries(hubkantopad_test PRIVATE hubcommon hubminiz)
add_executable(hubkanto_test test_kanto.cpp)
target_link_libraries(hubkanto_test PRIVATE hubcommon hubminiz)

# PlayStation 1: serials, catalog, synthetic discs (cue/bin, m3u, iso), PS1-vs-PS2, BIOS discovery, DualShock profile.
add_executable(ps1_test test_ps1.cpp)
target_link_libraries(ps1_test PRIVATE hubcommon)

# PlayStation disc archives (.7z/.rar): name/title-DB identification, truncated archives, extraction + SYSTEM.CNF confirm.
add_executable(psarchive_test test_psarchive.cpp)
target_link_libraries(psarchive_test PRIVATE hubcommon)

# "Add games": sorting / destination / dedupe / copy job (scratch dirs only).
add_executable(addgames_test test_addgames.cpp)
target_link_libraries(addgames_test PRIVATE hubcommon)

# Cheat choices per game (vault), custom codes, online rules, save backup/restore (scratch dirs only).
add_executable(hubcheatstore_test test_cheat_store.cpp)
target_link_libraries(hubcheatstore_test PRIVATE hubcommon)

# Cheat database (libretro cht bundle + curated featured list): matching, regions, ranking, the user's real ROM names.
add_executable(cheats_db_test test_cheats_db.cpp)
target_link_libraries(cheats_db_test PRIVATE hubcommon hubminiz)
target_compile_definitions(cheats_db_test PRIVATE CHEATS_DATA_DIR="${CMAKE_SOURCE_DIR}/data")
# GameCube cheats: gecko / ar_gc validation, Dolphin GameSettings ini patching (user codes kept), EnableCheats, file writer.
add_executable(hubdolphincheats_test test_dolphin_cheats.cpp)
target_link_libraries(hubdolphincheats_test PRIVATE hubcommon)
# Cheat model: JSON, per-format code validation (N64 mupen codes, libretro strings), netplay hash.
add_executable(cheats_test test_cheats.cpp)
target_link_libraries(cheats_test PRIVATE hubbase)

add_executable(runner_ctl_test test_runner_ctl.cpp)
target_link_libraries(runner_ctl_test PRIVATE hubbase)

# Game-start controller tips: timing, row text, rendered card (pure logic + GDI rasteriser).
add_executable(starthint_test test_start_hint.cpp)
target_link_libraries(starthint_test PRIVATE hubbase)

# Popup behaviour on a private desktop: no-activate, click-through, foreground unchanged, auto-closes (~6 s).
add_executable(hint_popup_test test_hint_popup.cpp)
target_link_libraries(hint_popup_test PRIVATE hubbase)

# Real console startup (own IPL / BIOS / boot ROM detection, config edits) + custom startup sound decoding.
add_executable(real_boot_test test_real_boot.cpp)
target_link_libraries(real_boot_test PRIVATE hubcommon)

# OSD: toast queue, corner slot, bitmap font renderer + blend (pure).
add_executable(osd_test test_osd.cpp)
target_link_libraries(osd_test PRIVATE hubbase)

# Synced account prefs: JSON, field-wise merge with per-field timestamps, library favorites mirror (scratch dirs).
add_executable(save_import_test test_save_import.cpp)   # Bring your saves: detection, per-emulator conversion, matching, backup-before-overwrite
target_link_libraries(save_import_test PRIVATE hubcommon)
add_executable(prefs_test test_prefs.cpp)
target_link_libraries(prefs_test PRIVATE hubcommon)

# Instant replay (docs/RUNNER_CTL.md): downscaled frame ring + Media Foundation H.264 MP4 writer/verifier. Used by retrorun and n64run.
add_library(hubclip STATIC clip.cpp)
target_include_directories(hubclip PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(hubclip PUBLIC cxx_std_17)
if(APPLE)   # AVFoundation (VideoToolbox H.264) back end in clip_mac.mm
    target_sources(hubclip PRIVATE clip_mac.mm)
    target_link_libraries(hubclip PUBLIC "-framework AVFoundation" "-framework CoreMedia" "-framework CoreVideo" "-framework Foundation")
else()
    target_link_libraries(hubclip PUBLIC mfplat mf mfreadwrite mfuuid ole32)
endif()
add_executable(clip_test test_clip.cpp)
target_link_libraries(clip_test PRIVATE hubclip)
if(NOT WIN32 AND NOT APPLE)
    set_target_properties(clip_test PROPERTIES EXCLUDE_FROM_ALL ON)   # no MP4 encoder on other platforms
endif()
add_executable(profile_test test_profile.cpp)
target_link_libraries(profile_test PRIVATE hubcommon)
