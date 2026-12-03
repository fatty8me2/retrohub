#pragma once
/* Xbox Series games (interface only: RetroHub has no Xbox emulator). A game from the shared pack is a repack with its own Windows installer.
 *   downloaded, launcher not there yet -> the main button reads "Continue with installer" and runs the repack's setup.exe
 *   installer window open               -> "Installing..." (disabled)
 *   launcher found                      -> the normal "Play", which starts the game's launcher
 * Helpers that touch only files are in gamepack.h (xbox_*). */
#include "library.h"

#include <string>

bool is_xbox(const hub::GameEntry& e);
/* The label for the entry's main button: "Continue with installer" | "Installing..." | "Play". Cheap (the launcher lookup is cached ~2 s). */
std::string xbox_play_label(const hub::GameEntry& e);
/* The main button is usable (false while the installer window is open). */
bool xbox_can_press(const hub::GameEntry& e);
/* The button was pressed: run the installer, or start the launcher. */
void xbox_play(const hub::GameEntry& e);
/* Each frame: notices when the installer window closed and re-checks for the launcher. */
void xbox_tick();
