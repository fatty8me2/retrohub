# Hookshot source shipped with RetroHub

`hookshot-src-8ef8461.zip` is `git archive --format=zip` of https://github.com/NotRexed/Hookshot at commit
`8ef84611049f4fc31835a0b12793cf074ed49c3c` (release v2.1.0, 2026-11-10), unmodified.

- sha256 `05ab70bf02640f35ef22fd670200d3f3eb0187eef31efe1f84778a0a12d283d5` (the archive is reproducible: the same
  command gives the same bytes). RetroHub checks this hash before it unpacks the archive.
- License: GPL-3.0-or-later (`LICENSE` inside the archive). Parts under other GPL-compatible or permissive licenses keep their own
  notices in their folders (Opus, zstd/zbic, SDL, Sirit, VMA, a64-kit, Dear ImGui, AMD FidelityFX, Libertinus, Kenney).
- Audited by RetroHub on 2026-11-12 as a diff from the previously audited 137c423 (2026-11-07): verdict CLEAN WITH NOTES. No malware
  indicators; vendored Dear ImGui 1.92.9b, zstd 1.5.7, FidelityFX SDK 1.1.4 / API 2.4.0 and Libertinus 7.051 match upstream. Notes (see
  `docs/HOOKSHOT.md`): v2.1.0 adds a start-up update check with a top-most box, a Discord status and a microphone input; RetroHub turns the
  first two off (HOOKSHOT_NO_UPDATE_CHECK=1, HOS_DISCORD=0) and the NVIDIA DLSS / FSR downloads are never requested.
- The previously audited 137c423 stays accepted for a build a player already made (the card offers a rebuild, never forces one).

The archive holds no game data, keys or executables. RetroHub builds the game from it on the player's own PC, from the
player's own copy of the game, and never shares what it builds.

## Longshot (v4.1.0)

RetroHub no longer ships a Longshot source zip. `longshot-src-5c1f00d.zip` is removed; instead RetroHub downloads the official
self-contained Windows release archive over HTTPS from https://git.magicbean.dev/MagicBeanDev/Longshot (GPL-3.0-or-later), tag
**v4.1.0**, commit `73526462ec8e38f7a9a5abdb7300331e9cf8d5dc` (2026-12-08). Longshot is the active continuation of Hookshot, maintained
by Team MagicBean.

- File: `https://git.magicbean.dev/MagicBeanDev/Longshot/releases/download/v4.1.0/longshot-builder-v4.1.0-windows-x64-recomplauncher.zip`
  - Exact size: **163,837,278 bytes**
  - SHA-256: `4668233de6d78efa6c56aa981c702abc1e258c66ee4f7bedc8539e77aa2efa8d`
  RetroHub verifies size and SHA-256 before unpacking.
- The archive holds windowed `Longshot.exe` (a self-contained Rust builder carrying llvm-mingw, FFmpeg 9.0.2 + dav1d 1.5.4,
  Vulkan/SPIR-V/VMA headers, SDL3/SDL2, and Longshot v4.1.0 sources + prebuilt objects) and `recomplauncher.json`. It holds no game
  data, keys or game executables.
- Requirements for Longshot v4.1.0: no Visual Studio C++ tools or Windows SDK (uses bundled llvm-mingw); no Microsoft AV1 Video
  Extension (uses bundled dav1d 1.5.4); a Vulkan 1.3 GPU (mesh shaders recommended, not required — Longshot 4.1 includes a compute
  mesh fallback); 12 GB RAM minimum (16 GB recommended), 10 GB free disk space; the game file is a `.nup` or loose dump
  (`exefs/` + `romfs/`), build `e0f3ccfa` (update v131072). Longshot 4.1 reads the `.nup` in place, so the player must keep it where
  it is.
- Built into its own folders (`<data>\emulators\longshot`, `<data>\emulators\hookshot-kit\longshot-builder`,
  `<data>\emulators\hookshot-kit\longshot-cache`). See `docs/HOOKSHOT.md`, "Longshot".

The previously audited Longshot v1.0.0 builds (commit `5c1f00dd444e735bf27b73b2f91c0617f930ddac`) remain accepted and playable as an
older audited build; the card offers Rebuild to v4.1.0, and rebuilding migrates existing user/save/ saves into `profile/saves/save/`.

Same as above: nothing in the download holds game data, keys or executables.
