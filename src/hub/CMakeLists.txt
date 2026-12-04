add_library(hublogic STATIC changelog.cpp osk_logic.cpp logic.cpp toast.cpp netplay_3ds.cpp smash_save.cpp state_slots.cpp
    party_logic.cpp bracket_logic.cpp hack_logic.cpp libview_logic.cpp shelf_logic.cpp crash_note.cpp
    recycle_bin.cpp)   # recycle_bin.cpp: hub-only Recycle Bin delete (shell32); the runners do not link hublogic   # Plan 4: party mode, brackets/ladder, ROM hack identity (pure)
target_link_libraries(hublogic PUBLIC hubbase hubinvite)   # hubinvite: room_code_from_text() reuses invite_parse_url
target_include_directories(hublogic PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../common ${CMAKE_CURRENT_SOURCE_DIR}/../saves)
target_compile_features(hublogic PUBLIC cxx_std_17)

# Console-only unit test for the pure logic.
add_executable(hub_logic_test test_logic.cpp)
target_link_libraries(hub_logic_test PRIVATE hublogic)

add_executable(hub_libview_test test_libview.cpp)
target_link_libraries(hub_libview_test PRIVATE hublogic)
add_executable(hub_desk_test test_desk.cpp)   # Library desk list model (desk_logic.h) + the ui_layout setting
target_link_libraries(hub_desk_test PRIVATE hublogic)

add_executable(hub_shelf_test test_shelf.cpp)
target_link_libraries(hub_shelf_test PRIVATE hublogic)

add_executable(hub_cases_test test_cases.cpp)
target_link_libraries(hub_cases_test PRIVATE hublogic)

add_executable(hub_progress_test test_progress.cpp)
target_link_libraries(hub_progress_test PRIVATE hublogic hubcommon)

add_executable(hub_customize_test test_customize.cpp)
target_link_libraries(hub_customize_test PRIVATE hublogic hubcommon)

add_executable(hub_console_names_test test_console_names.cpp)
target_link_libraries(hub_console_names_test PRIVATE hublogic hubcommon)

add_executable(hub_states_test test_state_slots.cpp)
target_link_libraries(hub_states_test PRIVATE hublogic)

add_executable(hub_launch_text_test test_launch_text.cpp)   # online launch guard, host view of guest failures, launch wording, UTF-8 file helpers
target_include_directories(hub_launch_text_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../common)
add_executable(hub_online_caps_test test_online_caps.cpp)
target_link_libraries(hub_online_caps_test PRIVATE hublogic hubcommon)
add_executable(hub_picker_test test_picker.cpp)
target_include_directories(hub_picker_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(hub_crashnote_test test_crash_note.cpp)   # crash classification + dump lookup (pure)
target_link_libraries(hub_crashnote_test PRIVATE hublogic)

add_executable(hub_lockout_test test_lockout.cpp)   # whole-app lock verdict state machine (pure)
target_include_directories(hub_lockout_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../net)

add_executable(hub_hangwatch_test test_hangwatch.cpp)   # Lichii exit-hang watchdog decision (pure)
target_include_directories(hub_hangwatch_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(hub_iconrefresh_test test_icon_refresh.cpp)   # once-per-version shortcut icon refresh policy (pure)
target_include_directories(hub_iconrefresh_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(hub_friend_games_test test_friend_games.cpp)
target_include_directories(hub_friend_games_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../net)

# GamePack: shared Drive pack (pure logic: listing HTML parse, entity decode, safe names; the network job is not tested)
add_executable(hub_gamepack_test test_gamepack.cpp gamepack.cpp)
target_include_directories(hub_gamepack_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../net)
target_link_libraries(hub_gamepack_test PRIVATE hubcommon winhttp)
add_executable(hub_discover_test test_discover.cpp discover_logic.cpp discover_browse.cpp gamepack.cpp)
target_include_directories(hub_discover_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../net ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_discover_test PRIVATE hubcommon winhttp)
add_executable(qa_gamepack qa_gamepack.cpp gamepack.cpp)   # QA driver against a local fake (qa/gamepack_qa.py); not a ctest
target_include_directories(qa_gamepack PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../net)
target_link_libraries(qa_gamepack PRIVATE hubcommon winhttp)
add_executable(hub_theme_test test_theme.cpp)
target_include_directories(hub_theme_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(hub_theme_test PRIVATE cxx_std_17)

add_executable(hub_boot_art_test test_boot_art.cpp boot_art.cpp)
target_include_directories(hub_boot_art_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_boot_art_test PRIVATE imgui)
target_compile_features(hub_boot_art_test PRIVATE cxx_std_17)

add_executable(hub_changelog_test test_changelog.cpp)
target_link_libraries(hub_changelog_test PRIVATE hublogic)
add_executable(hub_welcome_test test_welcome.cpp)   # Welcome back card rules (pure)
target_link_libraries(hub_welcome_test PRIVATE hublogic)

# Session-level rules: Smash save one-time copy (scratch dirs), post-exit touch/sync, queued friend join.
add_executable(hub_recycle_test test_recycle.cpp)   # Recycle Bin helper: double-NUL buffer, drive rule, injected delete seam (no real bin call)
target_link_libraries(hub_recycle_test PRIVATE hublogic shell32)
add_executable(hub_osk_test test_osk.cpp)
target_link_libraries(hub_osk_test PRIVATE hublogic)

add_executable(hub_tv_test test_tv_mode.cpp)
target_include_directories(hub_tv_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(hub_tv_test PRIVATE cxx_std_17)

add_executable(hub_username_test test_username.cpp)
target_link_libraries(hub_username_test PRIVATE hublogic)
target_include_directories(hub_username_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../net)

# Home fun (Wave 3 L6/L7/L8): attract-mode idle + slideshow maths, Surprise-me pick weighting, Wrapped aggregation (pure headers).
add_executable(hub_homefun_test test_homefun.cpp)
target_link_libraries(hub_homefun_test PRIVATE hublogic hubattach)

# Home Continue hero + Recently played row: hero pick, backdrop source, relative time, Continue/Play label (pure header).
add_executable(hub_continue_test test_continue.cpp)
target_include_directories(hub_continue_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../saves)
target_compile_features(hub_continue_test PRIVATE cxx_std_17)

# Steam-style play time (hours, last played, game page stats strip): pure header; playtime_logic.h only includes playstats.h for its Session type (no hubsaves link).
add_executable(hub_playtime_test test_playtime.cpp)
target_include_directories(hub_playtime_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../saves)
target_compile_features(hub_playtime_test PRIVATE cxx_std_17)

# Library top area on small windows (compact threshold, icon-only fallback planner): pure header.
add_executable(hub_libcompact_test test_libcompact.cpp)
target_include_directories(hub_libcompact_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(hub_libcompact_test PRIVATE cxx_std_17)

# Game page layout (game_page_layout.h): header tiers, buttons beside / under the title, icon fallback, readable width, About columns.
add_executable(hub_gamepage_test test_gamepage_layout.cpp)
target_include_directories(hub_gamepage_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(hub_gamepage_test PRIVATE cxx_std_17)

# Game option rows (option_rows.h): label / control widths, heading order, the "Plays with" value shown; plus the option table's headings and help texts.
add_executable(hub_option_rows_test test_option_rows.cpp)
target_include_directories(hub_option_rows_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hub_option_rows_test PRIVATE hubcommon)
target_compile_features(hub_option_rows_test PRIVATE cxx_std_17)
# Game option pages with the UI kit (option_sections.h): which sections start open, summaries, the hub.json open / closed memory, controls, pill words.
add_executable(hub_option_sections_test test_option_sections.cpp)
target_link_libraries(hub_option_sections_test PRIVATE hublogic hubcommon)

# Home scrolling: wheel axis routing + eased page spring (pure header).
add_executable(hub_homescroll_test test_homescroll.cpp)
target_include_directories(hub_homescroll_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(hub_homescroll_test PRIVATE cxx_std_17)

# Plan 4 p4-social: DM attachments (async upload/download through the Worker) + friend challenge logic (cards, leaderboard, rules)
add_library(hubattach STATIC attach_xfer.cpp challenge_logic.cpp)
target_include_directories(hubattach PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../net ${CMAKE_CURRENT_SOURCE_DIR}/../common ${CMAKE_CURRENT_SOURCE_DIR}/../saves)
target_compile_features(hubattach PUBLIC cxx_std_17)
target_link_libraries(hubattach PUBLIC hubsaves hubnet hubbase)
add_executable(hubchallenge_test test_challenge.cpp)
target_link_libraries(hubchallenge_test PRIVATE hubattach)
add_executable(hubattach_test test_attach.cpp)
target_include_directories(hubattach_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../net)
target_link_libraries(hubattach_test PRIVATE hubattach)

add_executable(hub_session_test test_session.cpp)
target_link_libraries(hub_session_test PRIVATE hublogic)

# Release version: hub_version.cpp (kHubVersion -> HUB_VERSION_STR) and hub_version_rc.h (RH_VER_*) are generated AT BUILD TIME
# from VERSION (cmake/gen_hub_version.cmake, writes a file only if its text changed). A VERSION bump therefore needs no
# reconfigure and recompiles just hub_version.cpp + retrohub.rc; it is not a compile definition on any target.
set(HUB_VERSION_GEN ${CMAKE_BINARY_DIR}/version_gen)
add_custom_command(OUTPUT ${HUB_VERSION_GEN}/hub_version.cpp ${HUB_VERSION_GEN}/hub_version_rc.h
    COMMAND ${CMAKE_COMMAND} -DVERSION_FILE=${CMAKE_SOURCE_DIR}/VERSION -DOUT_DIR=${HUB_VERSION_GEN}
            -P ${CMAKE_SOURCE_DIR}/cmake/gen_hub_version.cmake
    DEPENDS ${CMAKE_SOURCE_DIR}/VERSION ${CMAKE_SOURCE_DIR}/cmake/gen_hub_version.cmake
    COMMENT "Generating hub version files" VERBATIM)
# Plan 4 Wave 2 C: diagnostics zip + connection test (no UI)
add_library(hubconv STATIC diag_logic.cpp nettest.cpp)
target_include_directories(hubconv PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hubconv PUBLIC hubminiz ws2_32 winhttp)
target_compile_features(hubconv PUBLIC cxx_std_17)
add_executable(hub_convenience_test test_convenience.cpp)
target_include_directories(hub_convenience_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_convenience_test PRIVATE hubconv)
if(APPLE)
    target_link_libraries(hub_convenience_test PRIVATE hubbase)   # plat::http (nettest.cpp on macOS)
endif()

# Hub log (rotating, scrubbed) + RetroHub's own crash report (no dbghelp / minidump: see hang_watchdog.cpp)
add_library(hubcrashlog STATIC hub_log.cpp crash_report.cpp)
target_include_directories(hubcrashlog PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(hubcrashlog PUBLIC cxx_std_17)
add_executable(hub_crashlog_test_helper WIN32 test_crashlog_helper.cpp)   # test helper only: crashes on purpose, windowless
target_link_libraries(hub_crashlog_test_helper PRIVATE hubcrashlog user32 shell32)
add_executable(hub_crashlog_test test_crashlog.cpp)
target_link_libraries(hub_crashlog_test PRIVATE hubcrashlog hubconv user32)
add_dependencies(hub_crashlog_test hub_crashlog_test_helper)

add_library(hubversion STATIC ${HUB_VERSION_GEN}/hub_version.cpp ${HUB_VERSION_GEN}/hub_version_rc.h)
set(RETROHUB_UI_SOURCES
    main.cpp input_gate.cpp app.cpp util.cpp lib_state.cpp save_jobs.cpp launch.cpp launch_online.cpp lobby.cpp spectate_ui.cpp dropin_ui.cpp
    ui_common.cpp username_ui.cpp kanto_ui.cpp tiles.cpp shelves.cpp page_library.cpp libview_ui.cpp shelf_draw.cpp cases_draw.cpp cases_media.cpp cases_flow.cpp states_ui.cpp match_ui.cpp page_online.cpp picker_ui.cpp friends_ui.cpp friend_pick_ui.cpp challenge_ui.cpp gamenight_ui.cpp friend_games_ui.cpp group_ui.cpp
    page_controllers.cpp page_admin.cpp page_saves.cpp cloud_ui.cpp history_ui.cpp page_settings.cpp theme_ui.cpp account_ui.cpp settings_games_ui.cpp emu_dialogs.cpp ps1_ui.cpp libcopies_ui.cpp find_games_ui.cpp add_games_ui.cpp page_about.cpp page_changelog.cpp welcome_ui.cpp cheats_ui.cpp gameinfo_ui.cpp gameinfo_rows.cpp quickmenu.cpp qm_pad.cpp qm_e2e.cpp shot_viewer.cpp customize_ui.cpp tv_mode.cpp display.cpp osk.cpp onboarding.cpp crash_note_ui.cpp crash_report_ui.cpp frame.cpp shot.cpp autotest.cpp userflow.cpp boot_art_shot.cpp gamepack.cpp cases_audit.cpp
    attract.cpp continue_ui.cpp hang_watchdog.cpp surprise.cpp wrapped_ui.cpp achievements_ui.cpp page_discover.cpp discover_logic.cpp discover_browse.cpp
    party_ui.cpp party_view.cpp bracket_ui.cpp hack_ui.cpp hack_core.cpp qm_party.cpp   # Plan 4 Wave 1
    lockout.cpp icon_refresh.cpp discord_ipc.cpp discord_ui.cpp diag_ui.cpp nettest_ui.cpp palette_ui.cpp help_ui.cpp glyph_ui.cpp   # Plan 4 Wave 2 C (convenience)
    transferpak.cpp gba_link.cpp palpark.cpp resume_more.cpp progress_ui.cpp verify_ui.cpp save_import_ui.cpp   # Plan 4 Wave 3
    desk_view.cpp qa_diskio.cpp page_cache.cpp)   # UI overhaul: the Library desk layout; QA: the game page's disk calls (HUB_SHOT_DISKIO); the page's cached disk facts
list(APPEND RETROHUB_UI_SOURCES game_page.cpp game_page_view.cpp)   # the game page: its pieces, and their one layout in a ui::sheet (full-window page + Library desk pane)
add_executable(RetroHub WIN32 ${RETROHUB_UI_SOURCES} ui_kit.cpp art.cpp art_match.cpp boot_anim.cpp boot_flow.cpp boot_art.cpp boot_sound.cpp boot_synth.cpp ui_sound.cpp real_boot_ui.cpp)
target_include_directories(RetroHub PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../net ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(RetroHub PRIVATE hubcrashlog hubconv hubattach hubcheevos hubversion hubgameinfo_net hublogic imgui hubnet hubcommon hubcontrols_sdl hubsaves SDL2::SDL2
    ole32 shell32 uuid winhttp)
# main.cpp defines SDL_MAIN_HANDLED and provides WinMain itself, so SDL2main is not needed.

# UI kit (UI overhaul): scroll area, page sheet + dialog, sections / option rows / tab bar, and the HUB_SHOT_KITDEMO demo.
target_sources(RetroHub PRIVATE ui_scroll.cpp ui_sheet.cpp ui_controls.cpp ui_kitdemo.cpp)
add_executable(hub_uikit_test test_uikit.cpp)   # the kit's pure layout math (ui_layout_logic.h)
target_include_directories(hub_uikit_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(hub_uikit_test PRIVATE cxx_std_17)

add_custom_command(TARGET RetroHub POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL2::SDL2> $<TARGET_FILE_DIR:RetroHub>)

# Cheat database (data/cheats_db.bin + data/cheats_featured.json) ships next to RetroHub.exe in data\ (hub::cheats_db_set_dir default).
add_custom_command(TARGET RetroHub POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:RetroHub>/data
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/data/cheats_db.bin ${CMAKE_SOURCE_DIR}/data/cheats_featured.json ${CMAKE_SOURCE_DIR}/data/changelog.json ${CMAKE_SOURCE_DIR}/data/gameinfo.tsv ${CMAKE_SOURCE_DIR}/data/recommended.json ${CMAKE_SOURCE_DIR}/data/known_dumps.bin $<TARGET_FILE_DIR:RetroHub>/data)
# Hookshot build kit inputs (hookshot_build.h): the audited source zip, requirements.txt, unpack_tar.py -> data\hookshot beside RetroHub.exe
add_custom_command(TARGET RetroHub POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/data/hookshot $<TARGET_FILE_DIR:RetroHub>/data/hookshot)

# Cover art: pure matching logic + console test (live network check with --live <cache> [rom]).
add_executable(qa_pack_art qa_pack_art.cpp gamepack.cpp art.cpp art_match.cpp)   # cover-art coverage check over the real pack index + library (qa/pack_art_check.ps1); not a ctest
target_include_directories(qa_pack_art PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common ${CMAKE_CURRENT_SOURCE_DIR}/../net)
target_link_libraries(qa_pack_art PRIVATE hubcommon SDL2::SDL2 winhttp)
add_custom_command(TARGET qa_pack_art POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL2::SDL2> $<TARGET_FILE_DIR:qa_pack_art>)
add_executable(hub_art_test test_art.cpp art.cpp art_match.cpp cases_audit.cpp)
target_include_directories(hub_art_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common ${CMAKE_CURRENT_SOURCE_DIR}/../net)
target_link_libraries(hub_art_test PRIVATE hubcommon SDL2::SDL2 winhttp)
add_custom_command(TARGET hub_art_test POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL2::SDL2> $<TARGET_FILE_DIR:hub_art_test>)

# Auto-updater (GitHub releases of fatty8me2/retrohub). Console test: version/JSON/trust/markdown
# cases + a live release check (never downloads or installs).
target_sources(RetroHub PRIVATE updater.cpp update_apply.cpp)
target_link_libraries(RetroHub PRIVATE bcrypt)
add_executable(hub_updater_test test_updater.cpp updater.cpp update_apply.cpp)
target_include_directories(hub_updater_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_updater_test PRIVATE hubcommon bcrypt shell32 ws2_32)
target_link_libraries(hub_updater_test PRIVATE hubversion)
target_link_libraries(hub_updater_test PRIVATE hubcrashlog)   # updater.cpp forwards its log lines to hublog::info
target_compile_definitions(hub_updater_test PRIVATE RETROHUB_UPDATER_TESTING)   # the test-only key override in updater.cpp; never defined for RetroHub.exe
if(APPLE)   # macOS: ECDSA verification through Security.framework (the Windows build uses BCrypt)
    target_sources(hub_updater_test PRIVATE updater_mac.mm)
    target_link_libraries(hub_updater_test PRIVATE "-framework Security" "-framework Foundation")
endif()

# ---- Branding: icon + version resources, Windows shell integration (assets/brand/retrohub.ico) ----
set(RH_BRAND_RC_DIRS ${HUB_VERSION_GEN} ${CMAKE_CURRENT_SOURCE_DIR})
set_source_files_properties(retrohub.rc PROPERTIES OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/assets/brand/retrohub.ico;${HUB_VERSION_GEN}/hub_version_rc.h")
target_sources(RetroHub PRIVATE shell_integration.cpp toast_win.cpp ext_media.cpp window_guard.cpp retrohub.rc)
if(APPLE)   # lane 7a: NSOpenPanel / NSSavePanel + Reduce Motion (util.cpp, display.cpp)
    target_sources(RetroHub PRIVATE dialogs_mac.mm updater_mac.mm)   # updater_mac.mm: update signature check (Security.framework)
    target_link_libraries(RetroHub PRIVATE "-framework Cocoa" "-framework UniformTypeIdentifiers" "-framework Security")
endif()
if(APPLE)   # ext_media on macOS: ScreenCaptureKit window grab (ext_media_mac.mm)
    target_sources(RetroHub PRIVATE ext_media_mac.mm)
    target_link_libraries(RetroHub PRIVATE "-framework ScreenCaptureKit" "-framework CoreGraphics" "-framework Foundation")
endif()
target_include_directories(RetroHub PRIVATE ${RH_BRAND_RC_DIRS})
target_link_libraries(RetroHub PRIVATE propsys windowsapp)

add_executable(hub_cloud_ui_test test_cloud_ui.cpp)
target_link_libraries(hub_cloud_ui_test PRIVATE hublogic)

add_executable(hub_emu_error_text_test test_emu_error_text.cpp)
target_link_libraries(hub_emu_error_text_test PRIVATE hublogic)

add_executable(hub_wizard_test test_wizard.cpp)
target_link_libraries(hub_wizard_test PRIVATE hublogic)
target_include_directories(hub_wizard_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../net)

add_executable(hub_gamenight_test test_gamenight.cpp)
target_link_libraries(hub_gamenight_test PRIVATE hublogic)
add_executable(hub_padspots_test test_padspots.cpp)   # controller paths onto mouse-only controls (padspots_logic.h)
target_link_libraries(hub_padspots_test PRIVATE hublogic)
add_executable(hub_dialogs2b_test test_dialogs2b.cpp)   # batch 2b dialogs: game night card row, avatar grid, Kanto dialog order (dialogs2b_logic.h)
target_include_directories(hub_dialogs2b_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(hub_dialogs2b_test PRIVATE cxx_std_17)
add_executable(hub_notice_test test_notice.cpp)   # toasts placed clear of a dialog, friend cards hidden over one with their clock stopped (notice_logic.h)
target_include_directories(hub_notice_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(hub_notice_test PRIVATE cxx_std_17)

add_executable(hub_group_test test_group.cpp)
target_link_libraries(hub_group_test PRIVATE hublogic)

add_executable(hub_rivals_test test_rivals.cpp)
target_link_libraries(hub_rivals_test PRIVATE hublogic)

# Plan 4 Wave 1: shared match results + resume guard, party mode, brackets/ladder, ROM hack identity (pure logic, console tests)
add_executable(hub_results_test test_results.cpp)
target_link_libraries(hub_results_test PRIVATE hublogic)
add_executable(hub_party_test test_party.cpp)
target_link_libraries(hub_party_test PRIVATE hublogic)
add_executable(hub_bracket_test test_bracket.cpp)
target_link_libraries(hub_bracket_test PRIVATE hublogic)
add_executable(hub_cheat_view_test test_cheat_view.cpp)
target_link_libraries(hub_cheat_view_test PRIVATE hublogic)
add_executable(hub_pad_name_test test_pad_name.cpp)
target_link_libraries(hub_pad_name_test PRIVATE hublogic)
add_executable(hub_hack_test test_hack.cpp hack_core.cpp)
target_link_libraries(hub_hack_test PRIVATE hublogic hubcommon)

add_executable(hub_tpak_test test_transferpak.cpp)
target_include_directories(hub_tpak_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(hub_tpak_test PRIVATE cxx_std_17)

add_executable(hub_toast_test test_toast.cpp)
target_link_libraries(hub_toast_test PRIVATE hublogic)

add_executable(hub_popup_guard_test test_popup_guard.cpp)
target_compile_definitions(hub_popup_guard_test PRIVATE HUB_SRC_DIR="${CMAKE_CURRENT_SOURCE_DIR}")   # the lint also scans ${HUB_SRC_DIR}/../common

add_executable(hub_display_test test_display.cpp)
target_include_directories(hub_display_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(hub_display_test PRIVATE cxx_std_17)

add_executable(hub_font_size_test test_font_size.cpp)
target_include_directories(hub_font_size_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(hub_font_size_test PRIVATE cxx_std_17)

add_executable(hub_input_gate_test test_input_gate.cpp input_gate.cpp)
target_include_directories(hub_input_gate_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hub_input_gate_test PRIVATE imgui)
target_compile_features(hub_input_gate_test PRIVATE cxx_std_17)

add_executable(hub_idle_test test_idle.cpp)
target_include_directories(hub_idle_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(hub_idle_test PRIVATE cxx_std_17)

add_executable(hub_toast_win_test test_toast_win.cpp toast_win.cpp shell_integration.cpp)
target_link_libraries(hub_toast_win_test PRIVATE hublogic hubbase SDL2::SDL2 ole32 shell32 uuid propsys user32 windowsapp)
add_custom_command(TARGET hub_toast_win_test POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL2::SDL2> $<TARGET_FILE_DIR:hub_toast_win_test>)

add_executable(hub_shell_test test_shell.cpp shell_integration.cpp)
target_link_libraries(hub_shell_test PRIVATE hubbase SDL2::SDL2 ole32 shell32 uuid propsys user32)
add_custom_command(TARGET hub_shell_test POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL2::SDL2> $<TARGET_FILE_DIR:hub_shell_test>)

# ---- 3DS (Azahar) / Wii U (Cemu): external emulators, downloaded on demand (docs/EMULATORS.md) ----
target_sources(RetroHub PRIVATE emulators.cpp netplay_3ds_run.cpp netplay_3ds_join.cpp)
target_sources(RetroHub PRIVATE proc_spawn.cpp session_journal.cpp)   # suspended spawn into a job, pending-session journal
target_link_libraries(RetroHub PRIVATE ws2_32)
target_link_libraries(RetroHub PRIVATE xinput setupapi)
target_link_libraries(RetroHub PRIVATE hubminiz)
add_executable(hub_emuproc_test test_session_journal.cpp proc_spawn.cpp session_journal.cpp emulators.cpp lichii.cpp ppsspp.cpp)   # emulator process lane: mlc_path entities, env restore, suspended spawn, pending-session journal (temp dirs)
target_include_directories(hub_emuproc_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_emuproc_test PRIVATE hubcrashlog hublogic hubcommon hubminiz bcrypt winhttp xinput setupapi)
add_executable(hub_emu_test test_emulators.cpp lichii.cpp emulators.cpp ppsspp.cpp)
target_include_directories(hub_emu_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_emu_test PRIVATE hubcrashlog hublogic hubcommon hubminiz bcrypt winhttp xinput setupapi)
add_executable(hub_gbalink_test test_gba_link.cpp emulators.cpp lichii.cpp ppsspp.cpp)   # X2 GC<->GBA: targets, choices, Dolphin.ini, save round trip, pads coexistence
target_include_directories(hub_gbalink_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_gbalink_test PRIVATE hubcrashlog hublogic hubcommon hubminiz bcrypt winhttp xinput setupapi)
add_executable(hub_wiiu_test test_wiiu_offline.cpp emulators.cpp lichii.cpp art_match.cpp)   # offline Wii U: .wua/meta.xml, own-Cemu settings, profiles, saves, art names
target_include_directories(hub_wiiu_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common ${libchdr_SOURCE_DIR}/deps/zstd-1.5.7)
target_link_libraries(hub_wiiu_test PRIVATE hublogic hubcommon hubminiz bcrypt winhttp xinput setupapi)

# GameCube online via Dolphin NetPlay
target_sources(RetroHub PRIVATE netplay_dolphin.cpp)
add_executable(hub_gcnp_test test_netplay_dolphin.cpp netplay_dolphin.cpp)
target_link_libraries(hub_gcnp_test PRIVATE hubbase)
target_compile_definitions(hub_gcnp_test PRIVATE GCNP_DRIVER_PS1="${CMAKE_SOURCE_DIR}/data/helpers/dolphin_netplay_driver.ps1")
add_executable(hub_gcfw_latency test_gcfw_latency.cpp netplay_3ds_run.cpp)
target_include_directories(hub_gcfw_latency PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../net)
target_link_libraries(hub_gcfw_latency PRIVATE hublogic hubcommon hubnet user32 ws2_32 winhttp winmm)
if(NOT APPLE)   # TODO(macOS lane 7): QA tool driving Windows-only Dolphin NetPlay UI automation + winsock
add_executable(hub_gc_speed gc_speed.cpp emulators.cpp lichii.cpp netplay_dolphin.cpp netplay_3ds_run.cpp)   # QA: GameCube online speed matrix (qa/gc_online_speed.ps1)
target_include_directories(hub_gc_speed PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common ${CMAKE_CURRENT_SOURCE_DIR}/../net)
target_link_libraries(hub_gc_speed PRIVATE dsuserver hublogic hubcommon hubminiz hubnet bcrypt winhttp xinput setupapi user32 ws2_32 winmm)
endif()
if(NOT APPLE)   # TODO(macOS lane 7): QA tool (Dolphin NetPlay UI automation, Windows only)
add_executable(hub_gcnp_live gcnp_live.cpp netplay_dolphin.cpp netplay_3ds_run.cpp)
target_include_directories(hub_gcnp_live PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../net)
target_link_libraries(hub_gcnp_live PRIVATE hublogic hubcommon hubnet user32 ws2_32 winhttp)
endif()
if(NOT APPLE)   # TODO(macOS lane 7): QA tool (Azahar Direct Connect UI automation, Windows only)
add_executable(hub_n3ds_live n3ds_live.cpp netplay_3ds_run.cpp netplay_3ds_join.cpp)
target_include_directories(hub_n3ds_live PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../net)
target_link_libraries(hub_n3ds_live PRIVATE hublogic hubcommon hubnet user32 ws2_32 winhttp)
endif()

# Live launch driver: runs the 3DS / Wii U launch path without the UI (manual tool, not a ctest)
add_executable(hub_emu_live emu_live.cpp emulators.cpp lichii.cpp)
target_include_directories(hub_emu_live PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common ${CMAKE_CURRENT_SOURCE_DIR}/../saves)
target_link_libraries(hub_emu_live PRIVATE hublogic hubcommon hubsaves hubminiz bcrypt winhttp user32 gdi32 xinput setupapi)

# Lichii install / in-place upgrade with the REAL pinned download (manual QA tool, not a ctest: needs github.com; launches nothing)
add_executable(hub_lichii_upgrade_qa lichii_upgrade_qa.cpp emulators.cpp lichii.cpp)
target_include_directories(hub_lichii_upgrade_qa PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common ${CMAKE_CURRENT_SOURCE_DIR}/../saves)
target_link_libraries(hub_lichii_upgrade_qa PRIVATE hublogic hubcommon hubsaves hubminiz bcrypt winhttp user32 gdi32 xinput setupapi)

# 3DS local wireless over rooms (np_3ds): pure-logic test (no network, no emulator)
add_executable(hub_np3ds_test test_netplay_3ds.cpp netplay_3ds_join.cpp)
target_link_libraries(hub_np3ds_test PRIVATE hublogic hubcommon)
target_compile_definitions(hub_np3ds_test PRIVATE N3DS_JOIN_PS1="${CMAKE_SOURCE_DIR}/data/helpers/n3ds_join.ps1")

# Native update applier: unit tests + integration dry-run of `RetroHub.exe --apply-update` in scratch dirs.
if(WIN32)   # the applier is the Win32 `RetroHub.exe --apply-update`; macOS updates through updater_mac.mm (no applier to test)
add_executable(hub_apply_test test_update_apply.cpp update_apply.cpp)
target_link_libraries(hub_apply_test PRIVATE hubbase shell32)
add_dependencies(hub_apply_test RetroHub)
endif()
# ---- Clickable invite links (retrohub://join/<CODE>, --join <CODE>, single-instance handoff) ----
add_library(hubinvite STATIC invite.cpp)
target_include_directories(hubinvite PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(hubinvite PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../net)
target_link_libraries(hubinvite PUBLIC hubbase shell32 user32 advapi32)
target_compile_features(hubinvite PUBLIC cxx_std_17)
if(APPLE)   # Apple Event URL handler (retrohub://...) + NSPasteboard
    target_sources(hubinvite PRIVATE url_events_mac.mm)
    target_link_libraries(hubinvite PUBLIC "-framework Cocoa")
endif()
target_link_libraries(RetroHub PRIVATE hubinvite advapi32)
target_link_libraries(hub_shell_test PRIVATE hubinvite advapi32)
target_link_libraries(hub_toast_win_test PRIVATE hubinvite advapi32)

add_executable(hub_invite_test test_invite.cpp)
target_link_libraries(hub_invite_test PRIVATE hubinvite)

# Quick menu speed/volume logic (pure), then per-game settings launch wiring helpers (pure).
add_executable(hub_qm_test test_qm_logic.cpp)
target_link_libraries(hub_qm_test PRIVATE hubcommon)
add_executable(hub_qm_nav_test test_qm_nav.cpp)
add_executable(hub_tex_cache_test test_tex_cache.cpp)   # thumbnail texture cache: LRU, deferred destroy, decode budget (tex_cache_logic.h)
add_executable(hub_disc_id_test test_disc_id.cpp)
add_executable(hub_resume_more_test test_resume_more.cpp)
add_executable(hub_tiles_logic_test test_tiles_logic.cpp)
add_executable(hub_ext_media_logic_test test_ext_media_logic.cpp)
add_executable(hub_save_jobs_logic_test test_save_jobs_logic.cpp)
target_link_libraries(hub_save_jobs_logic_test PRIVATE hubsaves)
target_link_libraries(hub_disc_id_test PRIVATE hubcommon)

# Dolphin speed over a virtual DSU pad (no keyboard injection / focus): server wrapper + title readback; pure logic test; hidden-desktop live test.
target_sources(RetroHub PRIVATE dolphin_speed.cpp)
target_link_libraries(RetroHub PRIVATE dsuserver)
add_executable(hub_dolphin_speed_test test_dolphin_speed.cpp dolphin_speed.cpp)
target_link_libraries(hub_dolphin_speed_test PRIVATE dsuserver hubcommon ws2_32)
add_executable(hub_dolphin_speed_live dolphin_speed_live.cpp dolphin_speed.cpp emulators.cpp lichii.cpp)
target_include_directories(hub_dolphin_speed_live PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_dolphin_speed_live PRIVATE dsuserver hublogic hubcommon hubminiz bcrypt winhttp xinput setupapi user32 ws2_32)

add_executable(hub_launchset_test test_launch_settings.cpp)
target_link_libraries(hub_launchset_test PRIVATE hublogic hubcommon)
# fw2-ci: launch decisions (which runner / core, title + save-stem quoting, resume rules, launch guard), pure
add_executable(hub_launch_logic_test test_launch_logic.cpp)
target_link_libraries(hub_launch_logic_test PRIVATE hublogic hubcommon)

# Manual live driver for Kanto Together (hidden desktop, local relay). Not a ctest.
add_executable(kanto_live kanto_live.cpp)
target_link_libraries(kanto_live PRIVATE hubcommon hubminiz)

# PlayStation 2 via PCSX2 (docs/PS2.md): BIOS discovery, PCSX2.ini writers, pad bindings, card session; library scan of PS2 images
target_sources(RetroHub PRIVATE pcsx2.cpp ppsspp.cpp lichii.cpp switch_ui.cpp nx_runner.cpp nx_prep_ui.cpp)   # nx_runner: Fritchii (Lichii fork) runner choice, save sync, shader seed; nx_prep_ui: the launch-time prep job
target_sources(RetroHub PRIVATE hookshot.cpp hookshot_run_ui.cpp)   # Hookshot: native Ocarina of Time (Switch 2) build, runner + saves (hookshot.h)
target_sources(RetroHub PRIVATE hookshot_build.cpp hookshot_ui.cpp)   # Hookshot build pipeline (kit download, make_game.py run, swap) + the game-page card (hookshot_build.h)
target_link_libraries(RetroHub PRIVATE mfplat mfuuid)   # Hookshot: the AV1 decoder check (Media Foundation)
add_executable(hub_ps2_test test_pcsx2.cpp pcsx2.cpp emulators.cpp lichii.cpp)
target_include_directories(hub_ps2_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_ps2_test PRIVATE hublogic hubcommon hubminiz bcrypt winhttp xinput setupapi)

# Nintendo Switch via Lichii (docs/EMULATORS.md): qt-config.ini merge, controls, profiles.dat, keys/firmware import, save session
add_executable(hub_switch_test test_switch.cpp emulators.cpp lichii.cpp nx_runner.cpp)
target_include_directories(hub_switch_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_switch_test PRIVATE hublogic hubcommon hubminiz bcrypt winhttp xinput setupapi)

# Fritchii runner (nx_runner.h): runner resolution, env, save sync across Lichii / Fritchii / vault, key + shader seed (temp dirs only)
add_executable(hub_nx_runner_test test_nx_runner.cpp nx_runner.cpp emulators.cpp lichii.cpp)
target_include_directories(hub_nx_runner_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_nx_runner_test PRIVATE hublogic hubcommon hubminiz bcrypt winhttp xinput setupapi)

# Hookshot build pipeline (hookshot_build.h): protocol lines, RX_JOBS, hashes, pins, requirement texts, folder swap (temp folders; no downloads, no builds)
add_executable(hub_hookshot_build_test test_hookshot_build.cpp hookshot_build.cpp hookshot.cpp emulators.cpp lichii.cpp)
target_include_directories(hub_hookshot_build_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_compile_definitions(hub_hookshot_build_test PRIVATE HOOKSHOT_DATA_DIR="${CMAKE_SOURCE_DIR}/data/hookshot")
target_link_libraries(hub_hookshot_build_test PRIVATE hublogic hubcommon hubminiz bcrypt winhttp xinput setupapi mfplat mfuuid ole32)   # (hookshot.cpp: the AV1 check)

# PlayStation Portable via PPSSPP (docs/EMULATORS.md): PARAM.SFO / ISO / CSO / CHD / PBP identification (synthetic images), PS1-vs-PSP routing, scan, SAVEDATA mapping, ppsspp.ini + controls.ini
add_executable(hub_psp_test test_psp.cpp ppsspp.cpp emulators.cpp lichii.cpp)
target_include_directories(hub_psp_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_psp_test PRIVATE hubcrashlog hublogic hubcommon hubminiz bcrypt winhttp xinput setupapi)

# Nintendo Wii via Dolphin: disc identification (ISO/RVZ/WIA/WBFS/CISO/GCZ), GameTDB split, WiimoteNew.ini, args, NAND save session
add_executable(hub_wii_test test_wii.cpp emulators.cpp lichii.cpp)
target_include_directories(hub_wii_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_wii_test PRIVATE hubcrashlog hublogic hubcommon hubminiz bcrypt winhttp xinput setupapi)

# Hookshot (native Ocarina of Time, docs/EMULATORS.md): ready/stamp/use_for + save session in temp dirs
add_executable(hub_hookshot_test test_hookshot.cpp hookshot.cpp emulators.cpp lichii.cpp)
target_include_directories(hub_hookshot_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_hookshot_test PRIVATE hublogic hubcommon hubminiz bcrypt winhttp xinput setupapi mfplat mfuuid ole32)

# QA-only harness: runs the real Hookshot build end to end (not an add_test; see src/hub/hookshot_e2e.cpp)
add_executable(hub_hookshot_e2e hookshot_e2e.cpp hookshot_build.cpp hookshot.cpp emulators.cpp lichii.cpp)
target_include_directories(hub_hookshot_e2e PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_hookshot_e2e PRIVATE hublogic hubcommon hubminiz bcrypt winhttp xinput setupapi mfplat mfuuid ole32)

# Nintendo Switch / Switch 2 identification (src/common/nx.h): PFS0 / XCI / NRO / NPDM, loose exefs dumps, scan + cache (synthetic files)
add_executable(hub_nx_test test_nx.cpp)
target_include_directories(hub_nx_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_nx_test PRIVATE hublogic hubcommon hubminiz bcrypt winhttp xinput setupapi)

# External emulators' pad configs for 1-4 fake pads (PCSX2, Dolphin, Cemu, Azahar, PPSSPP): distinct correct devices, full button sets, nothing bound twice
add_executable(hub_ext_pads_test test_ext_pads.cpp pcsx2.cpp ppsspp.cpp emulators.cpp lichii.cpp)
target_include_directories(hub_ext_pads_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_ext_pads_test PRIVATE hubcrashlog hublogic hubcommon hubminiz bcrypt winhttp xinput setupapi)

# Emulator config writers: durable commit (bytes identical to the old helper), managed Cemu graphic-pack parking, analog clamp, PCSX2 deadzone, PPSSPP controls.ini merge (temp dirs only)
add_executable(hub_emucfg_test test_emucfg.cpp pcsx2.cpp ppsspp.cpp emulators.cpp lichii.cpp)
target_include_directories(hub_emucfg_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_emucfg_test PRIVATE hubcrashlog hublogic hubcommon hubminiz bcrypt winhttp xinput setupapi)

# PS2 online (docs/PS2_ONLINE.md): readiness reasons, retrorun arguments, exit-code texts, the pinned LRPS2 download
add_executable(hub_ps2_online_test test_ps2_online.cpp emulators.cpp lichii.cpp)
target_include_directories(hub_ps2_online_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_ps2_online_test PRIVATE hublogic hubcommon hubminiz bcrypt winhttp xinput setupapi)

# Game info (the game page's About tab): WinHTTP + fixture layer, the fixture recorder (live network, never run by tests) and the offline test.
add_library(hubgameinfo_net STATIC gameinfo_net.cpp)
target_include_directories(hubgameinfo_net PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hubgameinfo_net PUBLIC hubcommon winhttp)
target_link_libraries(hubgameinfo_net PUBLIC hubversion)
add_executable(gameinfo_record gameinfo_record.cpp)
target_link_libraries(gameinfo_record PRIVATE hubgameinfo_net)
# Headless cover-art + description coverage tool (live network, NOT a ctest): hub_metadata_prefetch <userdata copy> [--limit N]
add_executable(hub_metadata_prefetch hub_metadata_prefetch.cpp art.cpp art_match.cpp cases_audit.cpp gamepack.cpp)
target_include_directories(hub_metadata_prefetch PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common ${CMAKE_CURRENT_SOURCE_DIR}/../net)
target_link_libraries(hub_metadata_prefetch PRIVATE hubgameinfo_net hubcommon SDL2::SDL2 winhttp)
target_compile_definitions(hub_metadata_prefetch PRIVATE TOOL_DATA_DIR="${CMAKE_SOURCE_DIR}/data/")
add_custom_command(TARGET hub_metadata_prefetch POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL2::SDL2> $<TARGET_FILE_DIR:hub_metadata_prefetch>)
add_executable(hub_gameinfo_test test_gameinfo.cpp)
target_link_libraries(hub_gameinfo_test PRIVATE hubgameinfo_net)
target_compile_definitions(hub_gameinfo_test PRIVATE GAMEINFO_FIXTURES="${CMAKE_SOURCE_DIR}/src/hub/testdata/gameinfo" GAMEINFO_DB="${CMAKE_SOURCE_DIR}/data/gameinfo.tsv")
# The shared game-detail info rows: pure assembly (unknown rows hidden, age rating folded into Released, order kept).
add_executable(hub_gameinfo_rows_test test_gameinfo_rows.cpp gameinfo_rows.cpp)
add_executable(hub_boot_anim_test test_boot_anim.cpp)
target_link_libraries(hub_boot_anim_test PRIVATE hublogic)
# Startup sounds: original procedural synth (docs/BOOT_SOUNDS.md). Test renders to memory + qa/out/boot_sounds/*.wav (never played).
add_executable(hub_uisound_test test_ui_sound.cpp boot_synth.cpp)
target_include_directories(hub_uisound_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_uisound_test PRIVATE hubcommon)
add_executable(hub_bootsound_test test_boot_sound.cpp boot_synth.cpp)
target_include_directories(hub_bootsound_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_bootsound_test PRIVATE hubcommon)
target_compile_definitions(hub_bootsound_test PRIVATE BOOT_SOUND_OUT_DIR="${CMAKE_SOURCE_DIR}/qa/out/boot_sounds")
target_include_directories(RetroHub PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)   # boot_anim.h includes "common/library.h"

# Wave 3 X3 Pal Park: pure logic (palpark_logic.h)
add_executable(hub_palpark_test test_palpark.cpp)
target_include_directories(hub_palpark_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hub_palpark_test PRIVATE hubcommon hubbase)

if(WIN32)   # rh-helper runs the bundled PowerShell UI Automation scripts: Windows only (macOS drives emulators through plat::proc)
# ---- rh-helper.exe: the only thing that starts the bundled UI Automation scripts (data/helpers/*.ps1). RetroHub.exe holds no script
# text and no script-interpreter command line; it launches `rh-helper.exe run <script> <args>` (src/helper). Console exe, no new deps.
add_executable(rh-helper ../helper/main.cpp ../helper/rh_helper.rc)
add_dependencies(rh-helper hubversion)   # generates version_gen/hub_version_rc.h
target_include_directories(rh-helper PRIVATE ${HUB_VERSION_GEN} ${CMAKE_CURRENT_SOURCE_DIR}/../helper)
target_compile_features(rh-helper PRIVATE cxx_std_17)
target_compile_definitions(rh-helper PRIVATE UNICODE _UNICODE)
set_source_files_properties(../helper/rh_helper.rc PROPERTIES OBJECT_DEPENDS "${HUB_VERSION_GEN}/hub_version_rc.h")
if(MSVC)
    target_link_options(rh-helper PRIVATE /ENTRY:wmainCRTStartup)
endif()
add_custom_command(TARGET rh-helper POST_BUILD   # scripts sit in <exe dir>\data\helpers\ in the build tree, like in the package
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:rh-helper>/data/helpers
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/data/helpers $<TARGET_FILE_DIR:rh-helper>/data/helpers)
foreach(t RetroHub hub_gc_speed hub_gcnp_live hub_n3ds_live)
    add_dependencies(${t} rh-helper)
endforeach()
add_executable(rh_helper_test ../helper/test_helper.cpp)
target_include_directories(rh_helper_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../helper)
target_compile_features(rh_helper_test PRIVATE cxx_std_17)
endif()

add_executable(hub_hookshot_saves_qa test_hookshot_saves.cpp hookshot.cpp emulators.cpp lichii.cpp)
target_include_directories(hub_hookshot_saves_qa PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_link_libraries(hub_hookshot_saves_qa PRIVATE hublogic hubcommon hubminiz bcrypt winhttp xinput setupapi mfplat mfuuid ole32)
