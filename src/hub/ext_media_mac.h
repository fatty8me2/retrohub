#pragma once
/* macOS-only back end of extmedia (ext_media_mac.mm). */
#include <cstdint>
#include <string>
#include <vector>

namespace extmedia {
/* One frame (BGRA, w*4 stride) of the biggest on-screen window of process `pid` via ScreenCaptureKit. Blocking; call from a worker thread.
 * False (err filled) without Screen Recording permission; never shows the permission prompt. */
bool mac_grab_window(unsigned long pid, std::vector<uint8_t>* bgra, int* w, int* h, std::string* err);
}  // namespace extmedia
