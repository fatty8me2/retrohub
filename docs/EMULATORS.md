# Nintendo 3DS (Azahar) and Wii U (Cemu)

Both systems run through an external emulator that RetroHub downloads on demand, configures once and
launches with the game path, like Dolphin for GameCube (`docs/DOLPHIN.md`). The code is in
`src/hub/emulators.{h,cpp}` (download, config, launch, save round trip), `src/common/emu_formats.{h,cpp}`
(header parsers), `src/common/emu_saves.{h,cpp}` (save-folder mapping, newest-wins tree copy) and the
identification in `src/common/library.cpp`. Test: `hub_emu_test` (offline; `--download <dir>` also downloads both
emulators into a scratch dir and never starts them).

System short names are `3ds` ("Nintendo 3DS", `Engine::Azahar`) and `wiiu` ("Wii U", `Engine::Cemu`).

## Library

| Format | Identification | Key | Serial (catalog match) |
|---|---|---|---|
| `.3ds` `.cci` (NCSD) | `NCSD` at 0x100, partition 0 NCCH, product code at NCCH+0x150 | `3ds:<title id, 16 hex>` | 4-char game code ("EKJA" from `CTR-P-EKJA`) |
| `.cxi` (NCCH) | same NCCH header | same | same |
| `.cia` | header 0x2020, TMD title id | same | 8 hex digits of the title id low word |
| `.3dsx` | `3DSX` magic only | `3ds:file-<name>` | none |
| `.zcci .zcia .zcxi .z3dsx` | Azahar's own compressed formats (`Z3DS` magic) | `3ds:file-<name>` | none |
| `.zip` holding one 3DS image | header read from the first 17 KB of the entry (nothing extracted) | as above | as above |
| `.wua` | ZArchive footer + root directory (`<titleid>_v<n>` folders); base game `00050000-...` wins over update/DLC | `wiiu:<title id, 16 hex>` | the 16-hex title id, upper case |
| `.rpx` (loadiine folder) | `<game>/meta/meta.xml` `<title_id>`; base games only; no meta.xml = not listed | `wiiu:<title id>` | same |
| `.wud` `.wux` | disc id text "WUP-P-ALZE" (wux: sector 0) | `wiiu:wup-p-<code>` | 4-char code |

Updates, DLC and system titles (`0004000E`, `0004008C`, ...) are not listed as games.

`GameEntry::issue` flags what the player must know, and the hub shows it as a card badge and in the details dialog:
- `extract`: the 3DS image is inside a `.zip`. **Azahar cannot open zip files** (it reads `.3ds .cci .cia .cxi .3dsx` and
  its own `.zcci .zcia .zcxi .z3dsx`; source: `citra_qt.cpp` file filters). Pressing Play asks first, then unpacks the one
  image into `<data>\rom-cache\3ds\<key>\` with a progress bar (needs the free disk space; the zip is untouched).
  Nothing is ever unpacked silently. Unpacking the zip yourself into a ROM folder works too.
- `encrypted`: NCCH "NoCrypto" flag (flags[7] bit 2) is not set. Azahar then needs the user's own AES keys (`aes_keys.txt`
  in its `user\sysdata`). RetroHub does not supply keys.
- `keys`: `.wud` / `.wux` discs need the disc key in Cemu's `keys.txt`. **`.wua` archives need no keys** (already decrypted);
  loadiine `.rpx` folders are decrypted too.

A local library check (read-only, 2026-10-22): all nine 3DS zips under the game library folder (X, Y, Omega Ruby, Alpha
Sapphire, Sun x2 identical copies, Moon, Ultra Sun, Ultra Moon) hold a single `.3ds` NCSD image, **all decrypted**
(NCCH flags `0000000001030004`, NoCrypto set), so Azahar needs no keys; they are zipped, so each needs the one-time unpack.
Twilight Princess HD is a `.wua` with the base game `000500001019e500_v81` and update `0005000e1019e500_v81`.

## Emulators

| | Azahar (3DS) | Cemu (Wii U) |
|---|---|---|
| Source | github.com/azahar-emu/azahar (official Citra successor, GPL-3.0) | github.com/cemu-project/Cemu (MPL-2.0) |
| Pinned release | 2126.2 (2026-10-08), `azahar-windows-msvc-2126.2.zip`, 43,941,048 bytes | v2.6, `cemu-2.6-windows-x64.zip`, 26,374,093 bytes |
| SHA-256 | `4412eac8...9db0` (GitHub's published asset digest) | `a6bcc2bc...0896` (GitHub lists none; computed from the official asset, trust on first use) |
| Install dir | `<data>\emulators\azahar\` | existing install if found, else `<data>\emulators\cemu\` |
| Portable data | `azahar\user\` (a `user` folder beside the exe is Azahar's portable mode: `common/file_util.cpp`) | `cemu\portable\` (Cemu's portable folder: `gui/wxgui/CemuApp.cpp`) |
| Launch | `azahar.exe -f "<game>"` (`-w` windowed; the path must be last) | `Cemu.exe -g "<game>" -f` |

Download: WinHTTP to `<data>\emulators\_downloads\`, size and SHA-256 checked before anything is unpacked, then RetroHub's own unzip (miniz;
every entry name is checked for `..`, drive letters and absolute paths, and any entry that cannot be written fails the install). The folder holding
the exe is moved into place and `retrohub-install.txt` is written last: only an install with that marker counts as installed. Any failure of a first
install deletes the half-installed folder; a failed in-place upgrade (Lichii / Fritchii) puts the old build back instead and leaves it working (its `user\` folder
is never touched either way). A mismatch deletes the download and shows the error.

Download robustness: WinHTTP timeouts (a stalled network ends with a message instead of a hang); a free-space check before the download (about 2.5 times the
pinned size plus 100 MB); a partial `.part` file is resumed with an HTTP Range request when the server answers 206 with the matching Content-Range (a server that
ignores Range, answers 416 or sends another range makes it restart from zero), and a dropped connection resumes up to three times. The size and SHA-256 check still
decides: a file that fails it is deleted and never resumed. Disk-full, file-in-use and access-denied errors are shown in plain English; the Windows code goes to
`<data>\emulators\install-log.txt`. A rename that antivirus holds up is retried (3 tries, 300 ms apart), a failed 7z unpack says what tar reported, and a startup pass
(`cleanup_leftovers`) removes `_downloads\*` older than a day and abandoned `_old` / `_extract` folders that have no upgrade journal (never a `user` folder or a link,
and never while an install job runs).

Verified by `hub_emu_test --download` into a scratch dir: Azahar
`azahar.exe` (35,499,008 bytes) and Cemu `Cemu.exe` (24,490,496 bytes) were found after extraction (including Cemu's RTL-mark file name), and
neither was started.

**Sessions.** The emulator runs inside a Windows job object; the save copy-back and the vault sync wait until every process in it has exited, so
a hand-off or relaunch cannot end the session early. A launch is refused while an `azahar.exe` / `Cemu.exe` is already running (it would hand the game to
that instance). Save-copy failures are shown as a toast and never overwrite anything.

### Finding Cemu
1. The path chosen in Settings (`cemu_exe` in `hub.json`).
2. `Cemu.exe` in the game file's folder or up to three folders above (the user's `Cemu_2.6\game\x.wua` finds `Cemu_2.6\Cemu.exe`).
3. Usual places (Desktop, Documents, Downloads, `C:\Cemu`, `C:\Games`, `C:\Emulators`, Program Files, two levels deep, names containing "cemu").
4. RetroHub's own download.

An existing install is used as it is: RetroHub never writes to its settings, controller profiles or mlc folder.

## Pre-written config (RetroHub-managed installs only)

**Azahar** (`user\config\qt-config.ini`, written once; marker `retrohub-pad.txt`, delete it to write again):
no first-run state (`firstStart`, `confirmClose`, discord presence, update check off) and the controller mapped by position
to "any SDL game controller" (`engine:sdl,api:controller,maptype:all`, so the first XInput pad without needing its GUID):
Xbox B -> 3DS A, A -> B, Y -> X, X -> Y, d-pad, LB/RB -> L/R, triggers -> ZL/ZR, Start/Back -> Start/Select, left stick -> circle pad,
right stick -> C-stick. Audio is on (Azahar's default). Fullscreen comes from the launch flag.

**Cemu** (`portable\settings.xml`, `portable\controllerProfiles\controller0.xml`, each written only if missing): `settings.xml`
existing is what suppresses the Getting Started dialog; update checks off. Controller 0 = "Wii U GamePad" for port-order player 1 and controller1-3 = Pro Controllers for players 2-4 (Pro button ids differ from the GamePad's after Minus: Home sits at 11). Player 1 is a Pro Controller too when the game's "Player 1 controller" setting (`wiiu.p1_controller`) says so; its default, Automatic, does that for Twilight Princess HD (US/EU/JP, `hubemu::cemu_prefers_pro`), whose item and map screens otherwise sit on the GamePad's touch screen. The same applies to a user's own Cemu while "Let RetroHub manage Wii U controls" is on. An XInput pad is addressed by its real XInput slot (its SDL player index), any other pad as an `SDLController` (`<index>_<guid>`); with no stored port order every connected pad is used, in SDL order. Test: `hub_ext_pads_test`.

## Saves in the vault

Vault layout is the usual `<vault>\<system>\<key>\battery\`. The emulator's per-title save folders are mirrored under it with the
same relative paths, so the vault tree can be copied back verbatim on another PC:

| System | Emulator folder | Mirrored as |
|---|---|---|
| 3DS | `user\sdmc\Nintendo 3DS\<id0>\<id1>\title\00040000\<id low>\data` (+ `extdata\00000000\<id low>` when it exists) | `battery\title\...`, `battery\extdata\...` |
| Wii U | `<mlc>\usr\save\00050000\<id low>` | `battery\usr\save\00050000\<id low>` |

- **Before launch** (vault -> emulator) and **after exit** (emulator -> vault), per file: missing = copied; same bytes = skipped (no backup);
  different = the side that changed since the last agreed state wins (`<vault>\.sync\emu-*.json` holds the agreed content hashes, so a skewed clock cannot
  make an old copy win); with no history the newer modification time wins and the older file is kept in `<vault>\_conflicts\<system>\<key>\battery\<rel>.local.<time>`
  (the same `_conflicts` area the sync uses; the newest 10 per file are kept). Nothing is deleted. The vault sync is queued while the
  game runs and starts after the copy-back (`poll_process`).
- **RetroHub-managed Azahar/Cemu:** both directions as above.
- **The user's existing Cemu:** the newest save wins like everywhere else, but a file of theirs is only replaced after a copy of it sits in
  `%LOCALAPPDATA%\RetroHub\save-backups\<game>\<stamp>-before-cemu-launch` (never pruned; no snapshot, no overwrite). The Wii U data dir follows Cemu's rules (`portable` folder, legacy
  `settings.xml` beside the exe, else `%APPDATA%\Cemu`; `mlc_path` from `settings.xml` if set); after the session its folder is backed up into the vault (newer wins).
  Their `%APPDATA%\Cemu\mlc01\usr\save\00050000\1019e500` for Twilight Princess HD is the folder involved on this PC.
- **No vault folder:** `begin_session` maps nothing when the vault battery path is not absolute (`hubemu::vault_battery_ok`: empty, relative,
  `\vault` or drive-relative `C:foo`; `C:/...` and UNC paths are fine). The session stays inactive with an error, the emulator keeps its own save,
  and the error shows after the game. Its pending-session journal (Cemu: only the settings to put back) is finished at exit, never kept for a replay.
  Hookshot / Longshot refuse to start in that case. Before saves-F4 the Wii U remote-play host passed an empty path, and the save went to
  `<install>\usr\save\...` and `<install>\.sync\emu--.json` beside RetroHub.exe instead of the vault.
- **`.wud`/`.wux`:** the title id is not readable without decrypting, so the save folder is learned from what changed in
  `usr\save\00050000` during a session (exactly one changed folder) and remembered in the vault for next time.
- Azahar keeps a title's save data (cartridge and digital alike) in `title\00040000\<id low>\data` as the folder `00000001\` plus
  `00000001.metadata` (`file_sys/archive_source_sd_savedata.cpp`); the whole `data` folder is mirrored. Extdata is best effort (its id is
  not always the title's unique id). `.3dsx` homebrew and anything without a title id has no mapping.

## Verified headlessly (hidden desktop, muted, loopback) and what still needs eyes

Run through RetroHub's real Play path (`RETROHUB_AUTOTEST=play`, `qa\ext_play.ps1`); the leave combo is simulated by `RETROHUB_AUTOTEST_COMBO_AFTER=<s>`
(it feeds the real `ExitCombo` timer in `pad_exit_watch`, so `request_game_close` -> WM_CLOSE runs as for a held View+Start).
- **3DS (Azahar 2126.2, Pokemon X):** boots; `qt-config.ini` keeps `button_*`/`circle_pad` (`engine:sdl,api:controller,...`) after Azahar exited and
  rewrote it, `confirmClose=false`; the combo closes Azahar gracefully; `title\00040000\00055d00\data` lands in the vault `battery\`.
- **Wii U (scratch Cemu 2.6 with a `portable` folder, Twilight Princess HD .wua):** boots; `controller0.xml` written and `controllerProfiles.retrohub-backup`
  created; combo closes Cemu; the save folder `usr\save\00050000\1019e500` is in the vault. Restore (`cemu_restore_controls`) is covered by `hub_emu_test`.
  A hand-written SDL profile survives a Cemu run (`qa\cemu_sdl_readback.ps1`; that only proves Cemu keeps the file, not that it maps pads).
- **Host leaves mid-game** (`qa\ds3ds_n3ds_room.ps1 -KillHostAfter`, `qa\gc_room_online.ps1 -KillHostAfter`; local worker): the 3DS guest logs "host left",
  Azahar closes gracefully, `end_session` syncs, "The host left - game ended" notice. The GC guest's Dolphin ignores WM_CLOSE while NetPlay has lost the host, so
  RetroHub now asks first and terminates after 20 s (it used to kill at once); the guest card is disposable. Kanto Together guest: code review only
  (`A.run.room` -> `pad_exit_fn` -> `Session::stop` WM_CLOSE on mGBA); not run, its package is a network download.
- **Still needs a person:** real pad feel, sound, fullscreen, and a game writing its own save with a physical pad.

## Sources

- Azahar: `src/citra_qt/citra_qt.cpp` (command line, file filters), `src/common/file_util.cpp` (`user` folder), `src/citra_qt/configuration/config.cpp`
  (qt-config.ini keys), `src/input_common/sdl/sdl_impl.cpp` (`maptype:all`, `api:controller`), `src/common/settings.h` (button/analog names).
- Cemu: `src/gui/wxgui/CemuApp.cpp` (portable folder, first start = no `settings.xml`), `src/config/LaunchSettings.cpp` (`-g -f -m`),
  `src/config/CemuConfig.cpp`, `src/gui/wxgui/wxCemuConfig.cpp`, `src/input/InputManager.cpp` + `src/input/emulated/*.cpp` (controller profile
  format and default XInput mapping), `src/input/api/ControllerState.h` (mapping ids).
- ZArchive footer/tree layout: github.com/Exzap/ZArchive; NCSD/NCCH/CIA: 3dbrew.org.

## Per-game settings (`src/common/game_settings.h`)
Stored in the vault at `<vault>\_settings\game_settings.json`. Layers: option default, system defaults, per-game override (`Store::resolve`). Each option is Visual (local only), Sync (host's value goes in the launch JSON as `"gs":{...}` via `sync_fragment`; guests use `extract_sync` + `online_effective`) or Locked (forced to default online: GLideN64 framebuffer-emulation options). Runner wiring: `n64run --gfx Key=i|b|s:value` (GLideN64 config, locked keys ignored online), `retrorun --filter/--integer-scale/--opt`, and `hubemu::apply_game_settings` (Dolphin GFX.ini, Azahar qt-config.ini, Cemu graphic packs).

## Wii U offline details (user-style Cemu, `%APPDATA%\Cemu`)

- **Own install, reversible.** Before each launch RetroHub changes only these things in the user's Cemu data folder (portable\, beside
  `settings.xml`, or `%APPDATA%\Cemu`) and puts them back when the session ends (or at the next launch after a crash):
  `<fullscreen>` (made to agree with `-f`: `-f` is passed only when the game's Fullscreen setting is on, otherwise the tag is set to false),
  and the `<GraphicPack>` list when the game's "Graphic packs" setting is off (the list is parked in `retrohub-cemu-state.txt`). `settings.xml` is
  copied once to `settings.xml.retrohub-backup`; nothing is written if that copy fails or Cemu has not run yet (no `settings.xml`). Changes the
  user makes inside the session (toggled fullscreen, newly enabled packs) win. RetroHub's own portable download follows the same settings without the revert.
- **Per-game profile.** The "CPU mode" game setting writes `[CPU] cpuMode` into `gameProfiles\<title id>.ini` (the user layer Cemu applies over its
  shipped `gameProfiles\default\`), keeping the previous file as `.retrohub-orig` (or a `.retrohub-new` marker) and restoring it afterwards. The
  details page shows what the shipped/user profile says (CPU mode, accurate shader multiplication, stream-out cache).
- **Names.** `.wua` files are read as ZArchive (zstd blocks): `<title>/meta/meta.xml` gives the title id, English long name and product code. A loadiine folder
  uses its `meta.xml` the same way. `.wud`/`.wux` are encrypted: title from the file name, and the key check below applies.
- **Archives.** A `.7z`/`.zip` holding one `.wua` (a readme next to it is ignored) is listed by its entry name, key `wiiu:file-<name>`, and unpacked on first Play
  (with the usual progress dialog) to `rom-cache\wiiu\<key>\disc.wua`. The real title id is read from the unpacked file, so the save mapping is the same as for a plain `.wua`.
- **Updates and DLC** (details page): installed ones from `mlc01\usr\title\0005000e` / `0005000c` (version from `code\app.xml`) and ones bundled inside a `.wua`.
- **Keys.** For `.wud`/`.wux` the details page and the launch notice say whether `keys.txt` exists (`<user data>\keys.txt` or beside Cemu.exe) and whether it has
  32-digit key lines; they never print key material.
- **Saves.** Synced folders per game: `usr/save/00050000/<id low>` and `usr/save/0005000e/<id low>`; every account (`user/<persistentId>`, `user/common`) is inside them. Vault
  layout: `<vault>\wiiu\<game key>\battery\usr\save\...`. Unknown-title discs pick up changed folders under both ids. The shader cache is not vaulted.
- **Player 1 controller** (`wiiu.p1_controller`, Controls): Automatic / Wii U GamePad / Wii U Pro Controller. Automatic = a Pro Controller for
  Twilight Princess HD (its items and map are touch menus on the GamePad; as a Pro Controller the game shows them on the TV), the GamePad for the rest.
  TP HD is recognised by its title id (key or `.wua`), its disc serial `AZAE`/`AZAP`/`AZAJ` (a `.wud`/`.wux` key holds the product code, not the id)
  or the catalog id `tphd` (`hubemu::cemu_prefers_pro`). Written into `controller0.xml` only when RetroHub manages Cemu's controls (its own download, or a
  user's own Cemu with "Let RetroHub manage Wii U controls" on); the marker changes with it, so switching games rewrites the file. The launch and the
  game page's line both decide through `cemu_player1_for` (`hubemu::cemu_player1`); a Pro Controller chosen for another game makes no claim about its menus.
  Not done: `controller0.xml` stays RetroHub's after the session (the user's own is in `controllerProfiles.retrohub-backup`).
- **GamePad screen.** Cemu 2.6's default hotkey "toggle pad screen" is Ctrl+Tab (its first-run assistant lists it). RetroHub sends it when View (Back) + right bumper are held alone (not with Start, Y or a trigger) for a quarter of a second,
  and from Game menu > "Swap GamePad / TV screen". The keys are injected into the focused Cemu window, so the hidden-desktop QA only logs it.
- **Cover art.** libretro-thumbnails "Nintendo - Wii U": the repository's file list (one GitHub API request, cached) is matched by title with the article moved
  ("Legend of Zelda, The - ..."), USA release first. Fallback: GameTDB front cover by the product code (`art.gametdb.com/wiiu/cover/<US|EN|JA>/<id>01.jpg`), one image per game, fetched on demand and cached.
  GameTDB states no explicit usage terms for covers; credit: covers by GameTDB. Info rows come from the existing Wikidata path (platform Wii U, Q56942).
- QA: `qa\wiiu_offline_play.ps1` (user-style scratch Cemu, scratch APPDATA, hidden desktop, PrintWindow capture via `qa\wiiu_capture.ps1`), `hub_wiiu_test`.

# PlayStation 1 (Beetle PSX via retrorun)

System short name `ps1` ("PlayStation", `System::PS1`). It runs through `retrorun.exe --system ps1` with `beetle_psx_libretro.dll` (docs/CORES.md). Code: `src/common/ps1.{h,cpp}` (probing, catalog, BIOS), `src/hub/ps1_ui.cpp` (launch, BIOS picker, settings), `src/beetle_psx/` (core build, serial database generator). Tests: `ps1_test` (synthetic discs in a scratch dir), plus `qa/make_ps1_testdisc.py` for a headless boot disc.

## Library

| Format | Identification | Key |
|---|---|---|
| `.cue` + `.bin` | the first FILE of the cue is read (MODE1/2048, MODE1/2352, MODE2/2352 all detected); ISO 9660 root -> `SYSTEM.CNF` -> `BOOT = cdrom:\SLUS_006.94;1` | `ps1:slus-00694` |
| `.chd` | read with the shared `hub::disc` reader (libchdr, `src/common/disc_id.*`); same SYSTEM.CNF walk | same |
| `.iso` `.img` `.bin` | PVD at sector 16 (2048 or 2352 layout); GameCube `.iso` is tried first | same |
| `.pbp` | `DISC_ID` in the embedded PARAM.SFO | same |
| `.m3u` | the first disc is probed; the other discs listed in the m3u are hidden. Launched as the m3u (disc swap in the core) | disc 1's key |
| `.zip` `.7z` | by Redump file name (title -> serial); unpacked on Play like GameCube (asks first) into `rom-cache\ps1\<key>\` | same |

- **PS1 vs PS2** is decided by the disc: `BOOT =` is PS1, `BOOT2 =` is PS2 (PS1 is probed first, a miss falls to the PS2 reader). Homebrew with `BOOT = cdrom:\PSX.EXE` is a PS1 game with key `ps1:file-<name>`.
- **Serial -> title** from a bundled Redump catalog (11,260 rows): `database/psx_games.inc` of the pinned Beetle tree, turned into `ps1_db_data.cpp` at CMake configure time (`src/beetle_psx/gen_ps1_db.cmake`). Titles are shown without region tags ("Crash Bash"); a single disc keeps "(Disc N)". Cover art uses the Redump name (`Sony - PlayStation` thumbnails).
- Files a `.cue` (its bins) or `.m3u` (its discs) refers to are not listed as games of their own. A damaged/unreadable header falls back to a file name that exactly matches a Redump title.
- Folders: any folder named `GamesPS1`, `Games*`, `PS1`, `PSX` or `PlayStation` below Desktop/Documents/Downloads is suggested ("Find my games" also finds `Desktop\Everything\GamesPS1` through its parent). Add games copies a cue with its bins (and an m3u with its discs) into `PlayStation\<name>\`.

## BIOS

PS1 needs a BIOS dump; RetroHub does not ship one. Searched (first hit wins per region): the file chosen in Settings, `<data>\system\ps1`, each game folder and its `BIOS` / `System` subfolders, a `BIOS` folder next to a game folder (up to two levels up, so `Desktop\Everything\BIOS` beside `Desktop\Everything\GamesPS1` works), `Documents\RetroHub Games\BIOS`, `<exe>\system`, `<exe>\bios`, `%APPDATA%\RetroArch\system`. Files must be 512 KB (or the 1 MB SCPH-5903) named `scph*.bin`. Known MD5s: scph5500 `8dd7d529...`, scph5501 `490f666e...`, scph5502 `32736f17...` (from the libretro `.info`), scph1001 `924e392e...`, scph7001 `1e68c231...`, scph7003 `8abc1b54...`. An unrecognised checksum is still used (with a toast).

The best BIOS per region is copied to `<data>\system\ps1\scph5501.bin` / `scph5502.bin` / `scph5500.bin` (the names the core looks for; a region without its own BIOS borrows another: any retail BIOS runs any region's discs) and passed as `--system-dir`. With none found, Play shows "PS1 needs a BIOS file (scph5501.bin)" with **Choose BIOS file...**, **Use built-in OpenBIOS** and Cancel; Settings > Playing shows the BIOS in use and has the same picker.

## Controls

Controllers page, tab **PlayStation** (profile system `ps1`). Same libretro pad ids as the `retro` profile, PlayStation names: Xbox A = Cross, B = Circle, X = Square, Y = Triangle, LB/RB = L1/R1, LT/RT = L2/R2, Back = Select, Start, L3/R3 = stick clicks, D-pad = D-pad; the two sticks are **analog** (DualShock, deadzone 0.08), they do not press the D-pad. Keyboard: arrows, Z/X/A/S, Q/W, Enter, Right Shift (D-pad and buttons only). retrorun sets every port to DualShock (`0x205`), so rumble works and games can switch analog mode. Four players: **Multitap** setting (Automatic = on with 3+ controllers).

## Saves, video, settings

- Memory card 1 (128 KB) is the core's save RAM, saved as `<stem>.srm` in the game's vault battery folder (`saves\ps1\<key>`), so it syncs with the vault like any other save. Per game, not shared; an `.m3u` set shares one card. No `--resume`: states are 16 MB and a stale auto state must not overwrite a synced card.
- Fullscreen (global default / per game) and the common scaling options work; PS1 uses smooth, non-integer scaling at the core's aspect ratio. Per-game settings: Internal resolution (1x-8x, software), Widescreen hack, Multitap.
- **Online** (2-4 players; catalog `online = true` for the games with 2+ DualShock players): the host's room launch starts `retrorun --system ps1` on every PC with `--rollback --rb-pred 6` (lockstep when the core is not the RetroHub build). Inputs are buttons + both analog sticks per port; 3-4 players turn the emulated multitap on automatically (`hub::ps1::ports_need_multitap`, `beetle_psx_enable_multitap_port1`, port i = i-th member's pad). **Every PC needs the same BIOS** (the same scph file, or all on OpenBIOS): retrorun exchanges a setup fingerprint (core build, console options, BIOS files) before frame 0 and every PC refuses to start on a mismatch (exit 7). The host's memory card is the session save (`--share-host-save`, docs/SAVES.md); online play never writes a vault. Resolution, widescreen and PGXP are pinned for the room (docs/CORES.md, PS1 determinism).
- Memory card 2 (`ps1.memcard2`, `<game>.1.mcr` in the vault battery folder) and disc swap (the `ps1_ui` disc-swap channel into `retrorun --disc-ctl`) are shipped. Card 2 is offline only: the setting is locked off for online rooms. Online disc swaps need rollback netplay and travel as input events. Not done here: card management UI, online for Buzz! quiz controllers.

# PlayStation Portable (PPSSPP)

PSP games run through PPSSPP, RetroHub's own portable download (`Kind::Ppsspp`), like PCSX2 for PS2. Code: `src/common/psp.{h,cpp}` (identification),
`src/hub/ppsspp.{h,cpp}` (config, arguments, state keys), `src/hub/emulators.cpp` (pin, install, save session). Test: `hub_psp_test`
(synthetic images only; `--download <dir>` also downloads and unpacks the pinned PPSSPP, never starts it). System short name `psp`, display "PSP",
key `psp:<disc id lower case>` (for example `psp:ulus10041`), or `psp:file-<name>` when the image carries no disc id (homebrew).

## Emulator pin

| | |
|---|---|
| Source | ppsspp.org (official), GPL-2.0+ |
| Pinned release | 1.20.4, `https://www.ppsspp.org/files/1_20_4/ppsspp_win.zip`, 27,658,759 bytes |
| SHA-256 | `a60f04ebdb0b5f1655422bd7f88349a46999b17ad5115d6ddb290c3934bd5163` (ppsspp.org publishes no digest: computed from the official file on 2026-11-01, trust on first use, like Cemu) |
| Install dir | `<data>\emulators\ppsspp\` (`PPSSPPWindows64.exe` at its root); a user's own PPSSPP is never used or touched |
| Portable data | no `installed.txt` beside the exe = PPSSPP keeps everything in `<dir>\memstick` (`PSP\SYSTEM\ppsspp.ini`, `controls.ini`, `PSP\SAVEDATA`, `PSP\PPSSPP_STATE`) |
| Launch | `PPSSPPWindows64.exe --fullscreen "<game>"` (`--windowed` when Fullscreen is off) |

Download, size and SHA-256 check, unpack and the `retrohub-install.txt` marker are the same Installer as the other emulators. No BIOS is needed.

## Library

PARAM.SFO supplies the disc id (`DISC_ID`), title (`TITLE`) and `CATEGORY`. The PSP claim runs BEFORE the PS1 / PS2 / GC claims on `.pbp .iso .cso .chd`.

| Format | Identification |
|---|---|
| `.iso` | ISO9660: `PSP_GAME\PARAM.SFO` (a PS1/PS2/GC/data disc has none and falls through to its own claim) |
| `.cso` | CISO v1 read block by block, then as an ISO (CSO v2 / ZSO is not read) |
| `.chd` | libchdr (DVD or CD units), then as an ISO |
| `.pbp` | PARAM.SFO from the PBP header. **A PS1 "PSone Classic" eboot stays PlayStation 1**: category `ME`, or a DATA.PSAR starting `PSISOIMG` / `PSTITLEIMG` |
| `.zip .7z .rar` | the one ISO / CSO / PBP member is streamed (first 8 MB) and read; listed with `issue = extract`, unpacked on Play into `rom-cache\psp\<key>` after asking, like the other discs. A CHD inside an archive is not read (left to the PS1/PS2 claims) |

Covers: libretro-thumbnails `Sony_-_PlayStation_Portable` (redump DAT matched by the disc id). Game info: Wikidata platform Q170325.
Homebrew PBP/ISO without a `DISC_ID` is listed under `psp:file-<name>`; it has no save mapping (its SAVEDATA folder cannot be told from other games').

## Saves

`<install>\memstick\PSP\SAVEDATA\<ID>*` folders (the folder name starts with the 9-character disc id: `ULUS10041DATA00`, `ULUS10041_SYSTEM`) are synced
with `<vault>\psp\<key>\battery\SAVEDATA\<folder>` around each session by `begin_session` / `end_session` (`sync_tree_newest`, newest wins, conflicts kept in
`_conflicts`). Folders the game creates during a session are picked up at the end. Save states (`PPSSPP_STATE`) stay local.

## Controls and in-game

- Profile system `psp` (Xbox A/B/X/Y = Cross/Circle/Square/Triangle, LB/RB = L/R, Back/Start = Select/Start, D-pad, left stick = analog stick). `controls.ini` is rewritten on every launch from the
  profile for the first XInput pad (device `20 + slot`), keeps PPSSPP's own keyboard keys, and leaves every hotkey (pause, fast-forward, rewind, screenshot ...) EMPTY, because PPSSPP erases its defaults for
  every name once the section exists. Save State / Load State stay unmapped on purpose so PPSSPP keeps its built-in F2 / F4 accelerators. Non-XInput pads are not mapped (PPSSPP reads them through DirectInput).
- Back + Start held closes the game (`pad_exit_watch`, a normal window close). Screenshot and volume use the generic external-emulator paths (window capture, per-app audio session).
- Quick save / load state: `ppsspp_send_state(save)` (launch.cpp) raises the game and sends F2 / F4 with `run_key_chord`, only while the game is foreground. Speed is not supported (the quick menu says so).
- Settings: fullscreen (default on) and internal resolution (`psp.res`, ppsspp.ini `InternalResolution`).

## Online

None. PSP is offline only (`system_has_online_launch` is false for PSP, so the library shows "Offline only").

# Nintendo Switch / Switch 2 (Lichii)

## Two consoles in the UI, one system underneath

The player sees **Nintendo Switch** and **Nintendo Switch 2** as two consoles. Underneath a Switch 2 game is still `System::Switch` with `GameEntry::nx2 == true`, so the emulator family
(Lichii / Fritchii / Hookshot / Longshot), the keys and firmware, the game key `switch:<16 hex>`, the save vault layout and every storage path are shared and unchanged (existing saves,
play history, favourites and per-game settings keep working). Everything the player sees or chooses per console uses a **console id** (`library.h`: `console_id(e)`,
`console_system(id)`, `console_name(id | e)`, `console_ids()`; `"switch2"` sits right after `"switch"`):
- names, badges and colours (Switch 2 has its own charcoal / Nintendo red colours and the badge `SWITCH 2`), library console chips and their counts, group-by / sort-by console,
  Cases tabs, Home console shelves, smart-shelf console rules, Wrapped / play-history console rows, the Saves page and Library health / online-picker / match chips;
- Add games puts new Switch 2 files in a `Switch 2` folder (existing files never move);
- Settings > Video & Games > Game defaults lists "Nintendo Switch 2" right after "Nintendo Switch". Its defaults are their own entry (`systems.switch2` in `game_settings.json`,
  stamp `s:switch2`, same sync / tombstone rules) layered ON TOP of the Switch defaults: option default, then Switch defaults, then Switch 2 defaults, then the game's own overrides
  (`Store::resolve_console` / `resolve_game`). A Switch 2 game inherits what was set for Switch until it is set for Switch 2 itself (the UI shows "from Switch");
- Controllers page has a "Switch 2" tab after "Switch". Its `switch2` profile falls back to the `switch` profile (also a Switch game's older per-game override), then to a built-in
  default that maps exactly like Switch (`hubctl::console_key(e)`);
- the emulator setup (keys, firmware, Lichii / Fritchii install and update, Settings > Playing "Switch and Switch 2 games play with") stays ONE shared section.
Emulator, launch, save, key, path, art-lookup and dump / NUP logic keeps using `System` and never a console id. `gamepack.cpp` keeps Switch packs as `"switch"`.

## Library

Identification is header-only (`src/common/nx.h`, `nx.cpp`): no keys, no decryption. Key `switch:<title id, 16 lowercase hex>` (no id: `switch:file-<name>`); serial = the title id in upper case. Update and DLC packages (title id low 12 bits not zero) are not listed.

| Format | Identification |
|---|---|
| `.nsp .nsz` | PFS0 container; title id from the `<rights id>.tik` entry name (first 16 hex), else the `[0100XXXXXXXXXXXX]` tag in the file name |
| `.xci .xcz` | `HEAD` magic at 0x100 (or 0x1100 with a key area); title id only from the file-name tag |
| `.nro` | `NRO0` magic; title from the ASET/NACP when present, else the file name |
| loose dump | `exefs\main` + `exefs\main.npdm` (how Switch 2 games are dumped). The game file is `exefs\main`; title = the dump's top folder name; title id = the NPDM ACI0 program id. Only a file called `main` inside a folder called `exefs` is considered, so scans stay fast |
| `.nup` | Lichii's own "NX Package" (build 88 `src/core/file_sys/nup_container.cpp`): unencrypted ExeFS/RomFS trees for a base game, its updates and add-ons in one file. `NUP\x01` superblock, then the TOC's 0x40-byte package records (title id, kind 0 base / 1 update / 2 add-on, ExeFS dir), then each package's meta TLVs (1 NPDM, 5 title, 9 localized titles). Only those records and the chosen package's meta are read, never the file tree. The game is picked like Lichii's loader: a base package with an ExeFS, else the newest update with one (dumps holding only a standalone update are playable). Title id = that package's id with the low 12 bits cleared; title = the meta title (else an English localized one, else the file name); Switch 2 = the meta NPDM's ACID layout, else a `04xx` title id. A package with only add-ons is not listed |

Switch 2 (`GameEntry::nx2`, cached with the scan) = the NPDM ACID magic sits at +0x300 (Switch 2 signature area) instead of +0x200. Files inside `.zip / .7z / .rar` are not read (Lichii cannot open archives); they stay unlisted with a skip reason.

### Nintendo Switch / Switch 2 (Lichii)

| | |
|---|---|
| Source | github.com/zortos293/Lichii (an Eden / yuzu fork) |
| Pinned release | Lichii build 177 (branch nx2 @ 87d84d5, a full release published 2026-11-13 14:31 UTC by github-actions[bot]): `github.com/zortos293/Lichii/releases/download/build-177/lichii-windows-x86_64.zip` (the standard zip, not the `-pgo` one), 90740206 bytes, SHA-256 `e6ac8c09ddd00cb64e539f2a85f9f9f32d579c772b3619aed0d4d3910a93e833`. Vetted before pinning: the zip is byte-identical to the CI artifact of Lichii's own run 43436256809, the source diff from build 130 (3dae119..87d84d5) was audited (clean, with notes), and so was the build chain (clean, with notes). The zip has 38 files (build 130 had 42): `lichii.exe` and `eden-cli.exe` at the root, `lichii-updater.exe`, `vc_redist.x64.exe`, `nx2_switches.txt`, `qt.conf`, the Qt6 Core / Gui / Network / Svg / Widgets DLLs, `d3dcompiler_47.dll`, `dxcompiler.dll`, `dxil.dll`, `opengl32sw.dll` and the Qt plugin folders. There is no `nxformat.dll` any more: nxformat 1.0.3 is linked statically into `lichii.exe` (Lichii commit 4d884cbb5). An upgrade moves every old program file aside, so a build 130 `nxformat.dll` is not left behind (`qa\lichii_upgrade_real.ps1` checks it). Over build 130 it brings: Donkey Kong Bananza is faster and no longer crashes when it is booted after another game without restarting Lichii; Ocarina of Time loses the "boiling" noise and the white flashes; no silent exit near the Windows commit limit; a forced stop no longer hangs at "Closing software...". The shader cache format is unchanged since build 130 (`user\cache\shader\<title>\lichii-cache.v2.bin` plus `.driver.bin` are reused as is and nothing is deleted); the first start after the update re-lowers the cached programs, so it is slower once. New: a `lichii-cache.v2.bin.booting` marker. A boot whose cache load never finished makes the next boot build nothing from the cache and compile as the game draws. A crash now writes `eden_crash.dmp` beside `eden_log.txt`. The zip still holds `lichii-updater.exe`, Lichii's own updater, which RetroHub deletes (with `vc_redist.x64.exe`): RetroHub is the only updater, and `[UI] check_for_updates=false` is also written before every launch (`lichii_ini_launch`). RetroHub also writes `[UI] show_whats_new=false` and `whats_new_version=1` before every Lichii launch (not Fritchii): build 150 and later open a modal "What's New" window shortly after start, which would appear over the game. Lichii's own low-RAM warning is left alone. Since build 125 and 130: asynchronous GPU read-back and back-thread macro reads, HostTiming threads that sleep instead of spinning, all-zero guest pages released (about 6 GB less RAM), `.nx` archive support, and mesh shaders that output points or lines (Lichii PR #515). The zip has no .pdb files (RetroHub tolerates their absence). Since build 130 Lichii does more work at exit (its cache writer drains for about 3 s, a queued log compaction of a big cache file can run on, a driver-blob store may drain for up to 60 s), so the exit-hang watch (`lichii_hang_watch`, `launch.cpp`) only ends a Lichii that has used neither CPU nor disk I/O for 10 s. build 130 (tag `build-130`, nx2 @ 3dae119) was pinned from v1.40.9 until build 177; v1.40.1 to v1.40.8 pinned build 125 (tag `build-125`, nx2 @ cbb512e, a pre-release); v1.37.1 to v1.40.0 pinned build 95 (release tag `build-94`); v1.37.0 and earlier pinned build-88 |
| Upgrading an install | A managed install whose `retrohub-install.txt` sha256 differs from the pin is "outdated" (`Install::outdated`). It keeps working, and the next Play (dialog "Update", or "Not now" to play with the old build) or Settings > Emulators > "Update Lichii" upgrades it in place, with the same job and progress dialog as the first install ("Updating Lichii..."). The download's size and SHA-256 are checked and the zip is unpacked into `lichii\_extract` first. Nothing is replaced while `lichii.exe` runs from that folder: the update is refused (a note, tried again later) and never forced. The swap parks the old program files in `lichii\_old`, moves the new ones in, drops the debug symbols / VC++ installer / Lichii's own `lichii-updater.exe`, and writes the new marker last. `lichii\user\` (keys, firmware, saves, config, shader caches, RetroHub's own files) is never moved, replaced or deleted, even if an archive shipped a `user` folder. Any failure moves the old build back: it stays installed and playable, a toast says so, no modal. A crash mid-swap is healed by `recover_interrupted` (at start and before the next install job) from the journal `retrohub-upgrade.txt`: a finished swap just loses its scratch folders, otherwise the parked old build is restored. The leftover cleanup of a failed first install also keeps `user\`. Code: `install_core`, `swap_in_new_build`, `recover_interrupted` in `emulators.cpp`; tests in `test_emulators.cpp` |
| Install dir | `<data>\emulators\lichii\` (`lichii.exe` at its root); a player's own Eden / yuzu / Ryujinx is never written to |
| Portable data | a `user` folder beside `lichii.exe` is Lichii's portable mode; everything below lives in `<install>\user` |
| Launch | `lichii.exe [-f] -u 0 -g "<game>"` (`-f` only when Fullscreen is on) |

**Keys and firmware.** RetroHub never downloads them. The player copies their own `prod.keys` (must contain a `header_key = ...` line, else the import is
refused with a message) and optionally `title.keys` into `user\keys`, and their firmware `.nca` files into `user\nand\system\Contents\registered` (Lichii's
"Install Firmware" replaces that folder too). Sources are only read: a folder, a firmware `.zip` (own miniz unzip, entry names checked for `..`, drives and
absolute paths), or an Eden / yuzu / Citron / Suyu / Sudachi / Ryujinx install found in `%APPDATA%` (Ryujinx stores each NCA as a folder `x.nca` holding a
file `00`; that file is copied as `x.nca`). An empty result is rejected and leaves the installed firmware alone. NSP / NSZ / XCI / XCZ need `prod.keys`;
a loose `exefs\main` dump, `.nup` and `.nro` do not. Firmware is recommended for every game.

**Config written** (`user\config\qt-config.ini`, SimpleIni: every value has its `key\default=false` twin; the file is merged, never replaced, so the
player's other keys stay):
- Once (marker `user\config\retrohub-defaults.txt`; delete it to write them again): `[UI]` firstStart=false, check_for_updates=false, confirmStop=2,
  showConsole=false, pauseWhenInBackground=false, select_user_on_boot=false, enable_discord_presence=false, singleWindowMode=true; `[Renderer]` fullscreen_mode=0.
- Every launch: `[Renderer]` resolution_setup (`switch.res`), frame_gen / frame_gen_type=1 (FSR3) / frame_gen_multiplier (`switch.framegen`), use_vsync
  (`switch.vsync`: fifo 2, mailbox 1, off 0), use_asynchronous_shaders (`switch.async_shaders`: on (default) / off / `lichii` = untouched),
  gpu_accuracy (`switch.gpu_accuracy`: low 0 (default) / high 1 / `lichii` = untouched; Lichii's own default is High. Measured on Ocarina of Time
  (Switch 2, i9-14900K + RTX 3090 Ti, Kokiri Forest): High ~30 fps, Low ~40 fps; CPU accuracy Unsafe, CPU clock Boost, fence Immediate, reactive
  flushing off, DMA Unsafe and docked mode changed nothing on top of Low; the limit is then Lichii's GPU / GPUBack threads), frame_pacing_mode
  (`switch.pacing`: `auto` 0 / `30` 1 / `60` 2 / `smooth60` = 2 plus frame_gen 2x, overriding `switch.framegen` / `lichii` = untouched; the
  swapchain presents at that steady rate, so a game running between 30 and 60 fps no longer alternates 3 and 4 refreshes per frame on a
  60 / 120 Hz screen, which reads as micro-stutter. The target counts presented frames including generated ones: measured on Ocarina of
  Time, Target_30 + frame generation ran the game at 15 fps with long stalls, Target_60 + frame generation at a steady 30 real fps
  (frame-time spread about 3 ms) shown as 60; uncapped it ran 60 in light areas and about 40 in Kokiri Forest); `[UI]` fullscreen; `[System]` current_user=0; `[Controls]` player 1 from the RetroHub `switch` profile on
  one SDL pad (SDL GameController names become SDL button / axis indices; triggers `axis:4|5,threshold:0.5`), connected as a Pro Controller, players 2-8
  disconnected. Values are quoted as Qt writes them; the screenshot button is left alone.
  Lichii runs SDL3 (RAWINPUT off, HIDAPI Xbox off) and clears the name-CRC bytes of every joystick guid, so RetroHub does too. An Xbox / XInput pad is
  written as Lichii sees it: guid `03000000<vid><pid>0000<ver>` + `78 <subtype>` (read with XInputGetCapabilitiesEx) and XInput numbering (buttons A B X Y LB RB Back Start
  L3 R3 Guide = 0..10, d-pad hat 0, axes LX LY LT RX RY RT = 0..5), NOT the RAWINPUT guid / numbers RetroHub's own SDL2 reports; `enable_raw_input=false` is forced then.
  Any other pad keeps SDL2's raw numbers (crc cleared). With no pad connected an old Microsoft RAWINPUT mapping is converted to the XInput guid.
- `profiles.dat` gets one fixed user ("Player", a hardcoded uuid) only when the file is missing or empty; an existing user list is never touched.

**Saves.** `<install>\user\nand\user\save\0000000000000000\<uuid>\<TITLE ID>` (and `nand\user\save\account\<uuid>\<TITLE ID>` when it already exists, which
Lichii prefers) is synced by `begin_session` / `end_session` with `<vault>\switch\<key>\battery\save\<TITLE ID>` (`save-account\<TITLE ID>` for the second).
The vault side never contains the user uuid (`SaveSession::vault_rels`), so any PC restores into its own profile folder. Games without a title id
(`switch:file-...`) are not synced. Lichii has no save states.

**Shaders at start (`switch.preload_shaders`, default `recent` since 1.40.4; `auto` before).** Lichii builds only the cached shader pipelines that recent sessions used when a game starts (at most 3000 when it has no used-list); the rest are built in the background or when first needed, which shows as stutter. `all` makes RetroHub write the ini key `[Renderer] build_all_cached_shaders=true` into `user\config\qt-config.ini` before every Lichii launch (`lichii_ini_launch` in `lichii.cpp`; the decision is the pure helper `lichii_preload_all`, shared with the headless trace and the tests), so Lichii builds every cached pipeline at load: a longer start and about 0.45 MB of driver memory per pipeline (a full 21k cache is about 9.5 GB), for fewer hitches. Lichii itself caps it at a quarter of RAM. `auto` does the same on PCs with at least 60 GiB of physical RAM (a PC sold as 64 GB reports about 63.7 GiB) and nothing below that; `recent` writes `build_all_cached_shaders=false`. The key is written on EVERY launch, true or false, because Lichii keeps it: "recent" has to reset a stale true. It is written for Lichii only: Fritchii v5.8.4 predates the key and prepares its shaders itself, so Fritchii never gets it (the ini writer is told which one it writes for by `skip_keys`, which only the Fritchii launch passes). The old way was the environment variable `EDEN_NX2_PRELOAD_ALL_PIPELINES=1`; Lichii removed it in build 160, so RetroHub no longer sets it (`lichii_env` keeps only `EDEN_NX2_NO_REACTIVE`). Until 1.40.3 the `auto` line was 30 GiB: with a 43,127-pipeline cache that is about 19 GB of driver memory, and after a Lichii update every pipeline is compiled again before the game draws, so a 32 GB PC (RTX 3090 Ti) waited 27 minutes for the first frame on build 125's first start. Build 95 unloaded pipelines unused for 9000 frames, so a preloaded shader could be dropped before it was ever used; build 125 includes Lichii PR #550 ("don't evict disk-cache pipelines that were never used"), so it no longer drops those. Its cache files since build 130 are `lichii-cache.v2.bin` + `.driver.bin` per title, unchanged in build 177. The headless launch trace prints `lichii: build_all_cached_shaders true/false, EDEN_NX2_NO_REACTIVE set/not set` (for Fritchii: `build_all_cached_shaders not written`).

**Faster GPU reads (`switch.fast_reads`, default `on`, global and per game).** In some places Ocarina of Time (Switch 2) fell from about 60 to about 17 fps on Lichii build 125: the guest CPU reads GPU-written memory 45-105 times a second and Lichii makes every read wait for the whole GPU (upstream Lichii issues #944 and #416). When this is not `off`, RetroHub starts Lichii (and Fritchii, same program family; the variable is harmless if a build ignores it) with `EDEN_NX2_NO_REACTIVE=1`, which build 125 to build 177 use (`RasterizerMarkRegionCached` in `src/core/memory.cpp`) to drop its read traps on Switch 2 programs. Trade-off: without the traps a CPU read of GPU-written memory can see stale data, so a rare small glitch is possible; turn it off if something looks wrong. Help text: "Lichii skips waiting for the GPU when a game reads back graphics memory. Much faster in parts of Ocarina of Time. Rarely a small glitch: turn it off if something looks wrong." One helper, `hubemu::lichii_fast_reads` (`lichii.cpp`), is used by `lichii_env` and `nx_env`, so every Lichii-family launch (offline, room and online) gets the same variable via `spawn` in `launch.cpp`; Hookshot (native) is unaffected. RetroHub never touches Lichii's own `use_reactive_flushing` setting (turning it off would arm a second trap path). A missing value counts as on. The headless launch trace prints `fast GPU reads yes/no`.

**Frames ahead (`switch.frames_ahead`, default `auto`, choices auto / 0 / 1 / 2, global and per game).** Sets `EDEN_NX2_FRAMES_AHEAD` for the launch (Lichii and Fritchii; `hubemu::lichii_frames_ahead`). Lichii's own per-title default is 0 for Donkey Kong Bananza (about 30 fps) and 1 for Ocarina of Time; Lichii issue #1419 measured 1 taking Bananza to about 60 fps with the GPU fence on Default (RetroHub never writes a fence key). `auto` sends 1 for Bananza (`040074A01BF12000`) only; for every other game `auto` leaves the variable unset so Lichii keeps its per-title default. 0, 1 and 2 are sent as chosen. Label: "Frames ahead (smoother on some games)". The title id is read from the game key's 16 hex digits after `switch:`, so a second copy (`-x` / `_x` suffix) gets the same default (`nx_title_id_of_key`). Online and room launches use each player's own setting. It only changes how far the CPU runs ahead of the GPU (pacing), not game input or game logic, so it cannot desync a room.

**Damaged-file repair (`switch.repair_damaged`, default `on`, global and per game; `src/common/nup_repair.*`).** Some shared copies of Ocarina of Time (Switch 2, `0400486024DEC000`, v1.1.1) packed as a `.nup` have a few `.zs` members whose first bytes are zeroed, so the game cannot load them and whole rooms are invisible (but solid): the Water Temple, the fairy fountain caves and a Ganon's Castle light bake (Lichii issues #420, #453, #487). Before a `.nup` game starts in Lichii or Fritchii, RetroHub reads the file (never writes it), finds each such member (a `.zs` stored zstd-compressed whose first 4 decompressed bytes are not the zstd magic) and picks a stand-in from the same directory of the merged RomFS by the rule of Lichii PR #267 (same last `_` token, longest common name prefix, then the closest size, and it must start with the zstd magic). It writes the stand-in's bytes as a LayeredFS mod in the emulator's portable user folder: `<emulator folder>\user\load\<TITLE ID>\RetroHub damaged-texture fix\romfs\<path>`, plus a manifest `retrohub-repair.txt` beside it. Lichii serves those files instead of the damaged members, so the rooms show up. After the first start a launch only checks the manifest and the written files (a few milliseconds); a changed game file or a missing or altered written file triggers a rescan (a few seconds). RetroHub only ever deletes files its manifest lists, so other mods and the player's own files are never touched. Off removes what RetroHub wrote. The game file is never changed, nothing is shown while the game starts, and the game page's About tab says so when a copy needed repair. Only a fresh dump of your own copy restores the files exactly. This does from outside what Lichii PR #267 (still open) does inside the emulator. Help text: "RetroHub fills in the files of a damaged copy with a matching intact file from the same copy, for example the Water Temple walls in some Ocarina of Time copies. Off: the game gets its files as they are."

### Fritchii (Ocarina of Time's own build of Lichii)

Fritchii is Frizti's Ocarina-of-Time fork of Lichii. RetroHub downloads it itself (one pinned build, `fritchii_pin` in `src/hub/emulators.cpp`: version, path, size, SHA-256)
into `<data>\emulators\fritchii`, with its own `user\` folder, and runs it through the same code as Lichii (keys, firmware, controls, saves, hang watch).

- **Version.** The pin is **v5.8.4** (`retrohub-fritchii-v5.8.4` on `fatty8me2/Fritchii`, commit a44f3bd on `retrohub/msvc`): RetroHub's own build of Frizti's tagged source plus build-only commits
  (MSVC warning flags; Windows only; no `-DLICHII_BUILD_TAG`), so the binary is named and versioned like Frizti's release, "Fritchii v5.8.4". v5.7 and later were built LOCALLY on the owner's PC
  (VS 2026 / MSVC 14.50, Qt 6.8.3; branch `retrohub/msvc`) because GitHub paused Actions on the fork; there is no workflow run for them. v5.6 was skipped. v5.8.4 is Frizti's tag `fritchii-v5.8.4` (published upstream 2026-11-11) plus the same three build-only commits; RetroHub's build and this pin date from 2026-11-12 (built with the staged script `fb\next-version.ps1`).
  The third build-only commit exists because the first v5.7 build crashed in `BlitConstantsPass` while preparing shaders: MSVC 14.50 indexed a jump table with a 64-bit load of a 32-bit
  `IR::Value` immediate. It stores narrow immediates through the 64-bit union member (upstream has not touched `value.cpp`, so it still applies).
  The "Convert to NX" tool is not in this build (the prebuilt nxformat zip no longer matched the SHA-256 pinned in Fritchii's `CMakeModules/NxFormat.cmake`, so configure skipped it);
  loading `.nx` games is unaffected. The zip carries the Visual C++ 14.50 runtime DLLs app-local (MSVC 14.50 is newer than the runtime many PCs have) and no `.pdb` files or `vc_redist.x64.exe`. Builds before v5.5 passed
  `-DLICHII_BUILD_TAG=build-N`, which names the binary "Lichii build-N" (`CMakeModules/GenerateSCMRev.cmake`) and turns off every `FritchiiUi::Enabled()` path,
  the Preparing shaders screen included: v5's preparation then ran on idle threads beside the game, which cost about 15 fps in Ocarina of Time until it finished.
  A pin whose size and SHA-256 are zero (`release_is_placeholder()`) downloads nothing; Ocarina of Time then keeps playing with Lichii unless Fritchii is already installed.
- **Upgrading (from v4.1, v5, v5.5 or v5.7).** Like Lichii's in-place upgrade: `install_core` replaces the program files and keeps `user\` (keys, saves, settings, shader cache).
  The first start after an update to v5.8.4 shows the full Preparing shaders screen once: since v5.8 the "prepared" stamp holds a hash of the shader and pipeline sources (`Nx2ShaderStamp.cmake`) instead of the release version, so a 5.7 stamp never matches; later releases that change no shader source skip it. v5.8.4 keeps shader cache v54 (same file names, same `user\cache\shader` folder) and the
  recipe format; its tuned-settings revision is 12 (RetroHub's revision pin 999 in `user\config\qt-config.ini` and `frizti.ini` still holds it off); its new built-in switches (`EDEN_NX2_JIT_WARM`, `EDEN_NX2_TC_CEILING_MIB`,
  `EDEN_NX2_READ_THROTTLE`, async GPU read-back) do not conflict with what RetroHub sets.
- **v5.8 profile folder (portable only).** v5.8 moved the non-portable profile from `%APPDATA%\eden` to `%APPDATA%\fritchii` and opens a modal "copy your old data" dialog on a first non-portable launch.
  RetroHub never meets either: the install always has its own `user\` folder (`prepare_lichii` creates it before every launch), and with a `user\` folder beside `lichii.exe` Fritchii runs portable
  (`IsPortableMode()`), which never imports, never asks, never touches `%APPDATA%\fritchii` and shows "Copy Data" as an information box only. Do not move the Fritchii data out of `user\`. The only %APPDATA% reads left are
  the optional `nx2_switches.txt` files (RetroHub never writes one). The Saves window's `nand\user\save-backups` and `save-import` folders sit beside `nand\user\save`, outside every folder the save sync maps (`nx_save_map`); `hub_nx_runner_test` creates both folders and checks that a sync of the mapped folders never copies from them.
- **What's new.** Fritchii opens a one-time What's new window (after the game stops) while `[UI] fritchii_whats_new_seen` differs from its build version; RetroHub writes
  the pinned build's version (`kFritchiiWhatsNewSeen` in `lichii.h`, "v5.8.4") on every launch. Change it with every pin.
- **Default for Ocarina of Time.** Ocarina of Time (Switch 2, `0400486024DEC000`) plays with Fritchii by default. The rule is one pure function, `hubemu::nx_emulator_for` (`nx_runner.cpp`):
  no `switch.runner` choice for the game or for Switch as a whole (`Store::source` is 0) means Fritchii for that title only; any explicit choice (even `lichii`) wins. Other Switch games stay on
  Lichii. Online and room launches always use Lichii. If Fritchii is not installed, Play shows the usual download prompt. Hookshot and Longshot are still opt-in and are decided first.
- **Shader preparation.** On its first start Fritchii prepares all shaders once: the "Preparing shaders" screen holds the game paused and prepares at full speed (about 15 minutes on
  an 8-core CPU, once per version); "Play now" lets the game run and the rest continue on idle threads (slower, and the game runs worse until it is done). RetroHub pins
  `[Renderer] dyna_state=2` (EDS2) and `vertex_input_dynamic_state=true` in `fritchii_ini_pin`: the recipe is recorded with them, other values make the preparation skip
  almost every pipeline, and Fritchii's own one-time repair of them (tuned-settings revision 5) is held off by RetroHub's revision pin. RetroHub does nothing to skip or shorten it: it never sets
  `EDEN_NX2_PRELOAD_ALL_PIPELINES` for Fritchii and never writes Lichii's `build_all_cached_shaders` or What's New keys into its ini (not even for "Shaders at start = All": v5 builds without keeping pipelines, preloading would double the work and memory), never `FRITCHII_CLASSIC_UI` or `EDEN_NX2_PRECOMPILE=0`, keeps `EDEN_UPDATE_URL=http://127.0.0.1:9/x` and `EDEN_NX2_NO_REACTIVE=1`, and copies Lichii's v54 and v53 caches in as before (v5 merges them into its own cache and never writes Lichii's files). It runs on its own at `-g` launches when a recipe is found (`recipes*.nx2recipe` beside the exe, so the install keeps that folder).
- **NVIDIA.** Since v5.5 Fritchii sets `__GL_SHADER_DISK_CACHE_SIZE` (10 GiB) and `__GL_SHADER_DISK_CACHE_SKIP_CLEANUP=1` in its own process environment (only if not set
  already; nothing is written to the driver or the registry), so the prepared shaders stay in the driver's cache; RetroHub never sets a smaller value. On older drivers the
  NVIDIA Control Panel's Shader Cache Size (Manage 3D settings) can still be set to Unlimited.
- **Ocarina of Time options (`switch.oot_high_refresh`, `switch.oot_refresh_cap`, `switch.oot_aa`; per game, Settings > Switch).** They map to Fritchii v5.8.4's `[Renderer]` keys (same keys and enum values as v5.7)
  `oot_high_refresh` (bool: the experimental "High refresh rate" patch that keeps the game at normal speed above 60 fps; off in Fritchii), `oot_high_refresh_cap` (enum `OotRefreshCap`
  Display 0, 90 1, 120 2, 144 3, 165 4; never faster than the screen) and `oot_anti_aliasing` (enum `OotAntiAliasing` Game 0, No sharpening 1, FSR 3.1 2, FSR 4 3; FSR 4 is shown as "AMD FSR 4 (AMD GPUs only, otherwise FSR 3.1)" because it needs AMD's runtime and
  falls back to 3.1). Every one defaults to `default` = "Fritchii's setting": nothing is written for a key that is not in the ini, so a player who never touches them gets exactly the ini RetroHub wrote before. Other values are
  written by `hubemu::fritchii_oot_keys` through `lichii_ini_launch` (Fritchii launches only, the ones that pass a skip list; Lichii never gets them) as the usual `key\default=false` + `key=value`
  pair, idempotently, before every launch. None of the three is in Fritchii's tuned list (`frizti_settings.cpp`), so its settings migration (held off by `frizti_settings_revision=999`) neither
  resets them nor writes them to `frizti.ini`; `frizti_ini_pin` keeps only `game.` lines. A per-game Fritchii config (`user\config\custom\<title>.ini`) is not touched, so an override
  made inside Fritchii for the game would still win. Switching back to "Fritchii's setting" flips `key\default=true` for a key an earlier launch wrote (Fritchii's `config.cpp` then uses its own default and ignores the `key=` line, which is kept); a key that is not in the ini is still not written. The rows show only for
  Ocarina of Time when it plays with Fritchii (`settings_games_ui.cpp`). Not launched by RetroHub's tests: the keys follow Fritchii's source (`src/common/settings.h`, `settings_enums.h`).
- **Frame generation.** A build named Fritchii never runs frame generation (`Settings::FrameGenActive`), so RetroHub's frame-generation and "smooth60" pacing settings have no
  frame generation under Fritchii ("smooth60" still sets Target_60 pacing).

### Hookshot (native Ocarina of Time)

Ocarina of Time (Switch 2, title id `0400486024DEC000`) is played with Fritchii by default (Lichii if it is not obtainable); the player can opt in to a native Windows build, Hookshot, instead (`src/hub/hookshot.*`; the build
itself is `docs/HOOKSHOT.md`). Hookshot is made on the player's PC from their own game file and never leaves it.

- **When it is used.** `hookshot::decide` is the one decision (`use_for` is its Hookshot-Native wrapper). Play starts a native build when the game is that one title,
  `switch.runner` is exactly `hookshot` or `longshot`, and that flavor is built (`hookshot.exe`, `hookshot_vk.dll`, `SDL2.dll`, `romfs\` and a build stamp naming
  the pinned source commit, under `<data>\emulators\hookshot` or `<data>\emulators\longshot`). The check comes before any Lichii step, so a built Hookshot plays even when Lichii
  is not installed or has no keys. When the choice is `lichii`, `fritchii`, unset or the old `auto`, the emulator plays as before.
- **Chosen but not built.** Play never starts an emulator quietly. It shows a prompt: open the game's page (to build it), play with Lichii this time, or cancel. The
  setting is not changed. Choosing Hookshot while only Longshot is built asks about Hookshot.
- **Longshot.** A second native flavor (git.magicbean.dev/MagicBeanDev/Longshot, the active continuation of Hookshot maintained by Team MagicBean), `switch.runner` = `longshot`, own folder `<data>\emulators\longshot`, same save
  mapping and vault folder (`<vault>\switch\<key>\battery\save\0400486024DEC000`), own manifest `-longshot`. RetroHub downloads the official self-contained Windows release archive over HTTPS (pinned by size and SHA-256): `https://git.magicbean.dev/MagicBeanDev/Longshot/releases/download/v4.1.0/longshot-builder-v4.1.0-windows-x64-recomplauncher.zip`, 163,837,278 bytes, SHA-256 `4668233de6d78efa6c56aa981c702abc1e258c66ee4f7bedc8539e77aa2efa8d`. The archive holds windowed `Longshot.exe` (a self-contained Rust builder carrying llvm-mingw, FFmpeg 9.0.2 + dav1d 1.5.4, Vulkan/SPIR-V/VMA headers, SDL3/SDL2, and Longshot v4.1.0 sources + prebuilt objects) and `recomplauncher.json`; it holds no game data, keys or game executables. Requirements: no Visual Studio C++ tools or Windows SDK (uses bundled llvm-mingw); no Microsoft AV1 Video Extension (uses bundled dav1d 1.5.4); a Vulkan 1.3 GPU (mesh shaders recommended, not required — Longshot 4.1 includes a compute mesh fallback); 12 GB RAM minimum (16 GB recommended), 10 GB free disk space; the game file is a `.nup` or loose dump (`exefs/` + `romfs/`), build `e0f3ccfa` (update v131072). Longshot 4.1 reads the `.nup` in place, so the player must keep it where it is. Layout: `<data>\emulators\longshot\Longshot.exe` (what Play starts: `Longshot.exe play --profile <dir>\profile --output text`), `builds\default\longshot-game.exe` and `longshot_build.json`, `profile\` (`profile.json`, `settings/`, `mods/`, `saves/save/5a3c9e1f0b7d24680000000000000001/`) and the stamp `retrohub_hookshot.json` (RetroHub stamp, commit `73526462ec8e38f7a9a5abdb7300331e9cf8d5dc`). Built into `<data>\emulators\hookshot-kit\longshot-builder\Longshot.exe` and cached via `LONGSHOT_CACHE` at `<data>\emulators\hookshot-kit\longshot-cache\`. Runtime: built with `--compile-shaders` most `--output json` (no optional NVIDIA DLSS / AMD FSR 4 / Intel XeSS downloads requested); launch sets `LONGSHOT_CACHE`, `HOS_SYSTEM_MODS_OFF=discord` (disables Discord presence), `LONGSHOT_NO_AV1_NOTICE=1`, and `HOS_FULLSCREEN=1` when fullscreen is enabled. Longshot's builder has no self-updater and the game does not check for updates. Existing Longshot v1.0.0 builds (commit `5c1f00dd444e735bf27b73b2f91c0617f930ddac`) remain accepted and playable as an older audited build; the card offers Rebuild to v4.1.0, and rebuilding migrates existing `user/save/` saves into `profile/saves/save/`. Notes in `docs/HOOKSHOT.md`.
- **Setting.** `switch.runner` (Visual): `lichii` = Lichii (default), `fritchii` = Fritchii, `hookshot` = Hookshot, `longshot` = Longshot (a native choice that is not built gets the prompt above, never a silent emulator). The v1.37.0 value `auto` is
  no longer a choice: settings load / merge / resolve drop it, so it means Lichii everywhere (launch, Settings, game page, synced settings). The card on the game page has a
  one-click "Play with Hookshot / Lichii instead" button (`gs_set_game_value`, the same store write as the Settings row). It appears under the game's Settings only for this
  game, never in the per-system defaults, and online / sync code ignores it. "Play with Lichii this time" (AV1 prompt and the not-built prompt) skips the native build for one launch.
- **Saves.** Hookshot keeps the game's own save files in `<build>\user\save\5a3c9e1f0b7d24680000000000000001`. They are synced with the SAME vault folder
  Lichii uses, `<vault>\switch\<key>\battery\save\0400486024DEC000`, newest wins, with the usual `_conflicts` backups, so Lichii and Hookshot are
  interchangeable and every PC stays in step. Hookshot has its own "last agreed" manifest (`.sync\emu-switch-<game>-hookshot.json`); Lichii's is never touched.
  The build's `user\` folder is kept by a rebuild.
- **AV1 check.** Hookshot's movies need Microsoft's free AV1 Video Extension; without it Hookshot opens a top-most message box over the game. RetroHub
  asks Media Foundation (`MFTEnumEx`, AV1 video decoders) before every launch and, when missing, shows its own prompt: open the Store page, play with Lichii
  this time, or cancel. Nothing is started until the decoder is there.
- **Offline only.** Online, room and netplay launches always use Lichii. Hookshot has no runner control channel, so the quick menu offers only the generic
  items (named "Hookshot"); the Lichii exit-hang watch does not apply to it. Hookshot takes `HOS_FULLSCREEN=1` from the Fullscreen setting.

# When an emulator crashes

Every external emulator RetroHub starts (Azahar, Cemu, Dolphin, PCSX2, PPSSPP, Lichii, Fritchii) is watched for its exit code (`launch.cpp` `poll_process`). If the main process ends with a Windows fault code, RetroHub records it and shows a calm card the next time the hub window is in front (it never opens over a running game; same rule as the update prompt, `prompt_allowed()`): "<Emulator> stopped unexpectedly while running <game>."

- **What counts as a crash** (`src/hub/crash_note.cpp`, tested by `hub_crashnote_test`): any NTSTATUS error code `0xC0000000-0xCFFFFFFF` (access violation `0xC0000005`, fail-fast `0xC0000409`, stack overflow `0xC00000FD`, illegal instruction `0xC000001D`, heap corruption `0xC0000374` ...), plus `0x80000001-4` (breakpoint / abort), `0xE06D7363` and `0xE0434352`. Not a crash: exit code 0 and ordinary small codes, `0xC000013A` (Ctrl+C / console closed) and `0x40010004`. Exit code 0 is also what the Lichii exit-hang watch gives when RetroHub ends the emulator's job itself, so that case is never reported.
- **Startup failures:** `0xC0000135` (missing DLL), `0xC0000142` and `0xC000007B`, or any crash code when the session lasted under 10 seconds, read "<Emulator> could not start <game>." instead of "stopped unexpectedly". A `<exe>.<pid>.dmp` older than the session start is ignored (a recycled pid). The card is never submitted while a game runs or the hub is not in front: it hides and stays pending until the hub is in front again.
- **Buttons:** "Open crash file folder" (only when Windows wrote `%LOCALAPPDATA%\CrashDumps\<exe>.<pid>.dmp`, which needs Windows' LocalDumps setting; RetroHub creates nothing), "Open emulator log" (Lichii / Fritchii only: `<emulator folder>\user\log`), "Copy details" (emulator and pinned version, exit code, time, dump path) and "Dismiss". Folders open only when the button is clicked.
- **Limits:** the exit code is the one of the process RetroHub started (a crash in a child the emulator hands the game to is not seen). Hookshot, the built-in runners (retrorun / n64run) and the native Smash port are not covered. The note is kept in memory for the current RetroHub run only.

## Checking the pins
`qa\check_pins.ps1` is a read-only check that every emulator download pinned in `src\hub\emulators.cpp` still exists upstream with the pinned size. It parses
every `static const Release` declaration (with `fritchii_pin` resolved), refuses to report if it finds fewer pins than are declared, and then makes metadata
requests only: `gh api repos/<owner>/<repo>/releases/tags/<tag>` for GitHub hosts (asset size, and the digest when GitHub publishes one), and an HTTP HEAD
with User-Agent `pin-check` for the other hosts (Content-Length). It prints one line per pin (OK, SIZE MISMATCH, SHA MISMATCH, MISSING or SKIPPED(reason))
and exits 1 if any pin is not OK or SKIPPED. A HEAD cannot verify a SHA-256, so non-GitHub lines say the hash was not checked. Hookshot's toolchain
downloads (`hookshot_build.cpp`) are not covered. Run it after changing a pin, or whenever upstream may have moved a file.

# macOS (Apple Silicon)

The Windows pins are Windows builds and are never used on macOS. `release_mac()` in `src/hub/emulators.cpp` holds the macOS pins; every file was downloaded once, hashed and listed (never run). A managed install lives in `<data>/emulators/<name>/` as a `.app` bundle plus RetroHub's own folders beside it; **nothing is ever written inside a `.app`** (it would break the code signature).

| Kind | Version | Archive (host) | Arch | Signing | Executable inside | User folder RetroHub uses | Status of the folder rule |
|---|---|---|---|---|---|---|---|
| Dolphin | 2509 | `dolphin-2509-universal.dmg` (dl.dolphin-emu.org) | universal | notarized | `Dolphin.app/Contents/MacOS/Dolphin` | `<install>/User`, via env `DOLPHIN_EMU_USERPATH` | verified from Dolphin binary strings (the variable name); precedence over portable.txt is Dolphin's source |
| PPSSPP | 1.20.4 | `PPSSPP_macOS.dmg` (www.ppsspp.org) | universal | notarized | `PPSSPPSDL.app/Contents/MacOS/PPSSPPSDL` | `<install>/config/ppsspp` (memstick), via env `XDG_CONFIG_HOME=<install>/config` | **unverified**: no installed.txt / memstick option exists in the binary; XDG is PPSSPP's SDL rule, not confirmed for the macOS build |
| Cemu | 2.6 | `cemu-2.6-macos-12-x64.dmg` (github.com) | x86_64 only | unsigned | `Cemu.app/Contents/MacOS/Cemu` | `<install>/portable` | **unverified**: the binary has "portable" and `-m/--mlc` but no "Application Support" string |
| Azahar | 2126.2 | `azahar-macos-arm64-2126.2.zip` (github.com) | arm64 | see release | `azahar-macos-arm64-2126.2/Azahar.app/Contents/MacOS/azahar` | `<install>/user` (working directory = `<install>`) | partly verified: strings hold `user` and the `~/Library/Application Support/Azahar` fallback; the cwd-relative rule is Citra's, unverified |
| PCSX2 | 2.8.2 | `pcsx2-v2.8.2-macos-Qt.tar.xz` (github.com) | arm64 + x86_64 | see release | `PCSX2-v2.8.2.app/Contents/MacOS/PCSX2` | `<install>`, via `-datapath <install>` | verified from PCSX2 binary strings (`-datapath <path>` help text; default is `Library/Application Support/PCSX2`) |
| Lichii | build 177 | `lichii-macos-arm64.zip` (github.com) | arm64 | not notarized | `lichii.app/Contents/MacOS/lichii` (lower case) | `<install>/user` (working directory = `<install>`) | partly verified: strings hold `user` and an XDG fallback (no "Application Support"); which wins is unverified |
| Fritchii, LRPS2 core | | none yet | | | | | still placeholders: need a self-built / mirrored asset |

- Install pipeline (`install_core`): the download is verified (size + SHA-256) before anything is unpacked. `.zip` goes through miniz, `.tar.xz` through `/usr/bin/tar` (entry names checked; a symbolic link entry is accepted only if relative and inside the archive, hard links are refused), `.dmg` through `hdiutil attach -readonly -nobrowse -noautoopen -mountpoint <fresh dir>` + `/usr/bin/ditto <mount>/<X>.app <stage>/<X>.app` (keeps signatures and links) + `hdiutil detach -quiet` (retried with `-force`; also on every error path). Finder never sees the image. Nothing from an archive is executed. `com.apple.quarantine` is cleared with `xattr -dr` from the installed bundles.
- **Cemu needs Rosetta 2** on Apple Silicon (its macOS build is x86_64 only). `hubemu::cemu_rosetta_ok()` checks `/Library/Apple/usr/share/rosetta/rosetta`, then `arch -x86_64 /usr/bin/true`; the install is refused with a message that tells the player to run `softwareupdate --install-rosetta`. RetroHub never installs Rosetta itself. The launch path should call `cemu_rosetta_ok()` before starting Cemu.
- Launch hints for the folders above come from `hubemu::mac_launch_extra(kind, install_dir)` (working directory, extra arguments, environment); the launcher applies them when it starts the emulator.
- Tests: `hub_emu_test` builds a synthetic `.dmg` (hdiutil) and `.tar.xz` and installs them through the real code path, checks the six pins field by field, the Rosetta refusal and the launch helper.
