#pragma once
/* macOS-only AVFoundation back end of clip::write_mp4 / probe_mp4 (clip_mac.mm). */
#include "clip.h"

namespace clip {
/* Encodes snap as H.264 MP4 to exactly part_path (no rename, no thumbnail: clip.cpp does those). */
bool mac_encode_mp4(const Snapshot& snap, const std::string& part_path, std::string* err);
bool mac_probe_mp4(const std::string& path, Info* out, std::string* err);
}  // namespace clip
