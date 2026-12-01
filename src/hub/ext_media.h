#pragma once
/* Quick-menu helpers for the external emulators (Dolphin, Cemu, Azahar, PCSX2), which have no runner_ctl channel:
 *  - capture_*: one picture of the emulator's window, saved as PNG (Windows Graphics Capture; PrintWindow as a fallback).
 *  - set_audio: scale / mute the emulator's Windows audio session(s) (per-app volume, like the Volume Mixer). */
#include <string>
#include <vector>

namespace extmedia {

/* Starts the capture on a worker thread. `hwnd` is the emulator's main window (HWND as void*; on macOS the token is the emulator's
 * process id cast to void*, there is no cross-process window handle). On macOS it returns false without Screen Recording permission. False if one is already running. */
bool capture_start(void* hwnd, const std::string& out_png_utf8);
/* 0 = nothing started, 1 = running, 2 = done (ok), 3 = failed; `msg` = error text when failed, the file path when done. Reading a
 * finished state resets it to 0. */
int capture_poll(std::string* msg);

/* Screen Recording permission (macOS: needed to capture another app's window; Windows: always true / no-op). `allowed` never prompts;
 * `request` shows the system prompt once (call it from a deliberate click, never from a test). */
bool screen_capture_allowed();
void request_screen_capture_access();

/* Sets the master volume (0..1) and mute of every audio session that belongs to one of `pids` on the default output device.
 * Returns how many sessions were changed (0 = the emulator has not opened its audio yet). */
int set_audio(const std::vector<unsigned long>& pids, float scalar, bool mute);

}  // namespace extmedia
