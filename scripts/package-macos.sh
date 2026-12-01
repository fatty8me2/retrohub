#!/bin/bash
# Builds a self-contained RetroHub.app (Apple Silicon, macOS 14+) and RetroHub-macos-arm64.dmg (the asset name src/hub/updater.cpp expects).
# Usage: scripts/package-macos.sh [build-dir] [--skip-build] [--no-dmg]      (build-dir default: build-mac-pkg)
#   Output: <build-dir>/package/RetroHub.app and <build-dir>/package/RetroHub-macos-arm64.dmg
# Signing:
#   default                      ad-hoc ("codesign -s -"). Runs on this Mac and on others after "xattr -dr com.apple.quarantine", but is NOT
#                                Developer ID signed and NOT notarized: Gatekeeper warns on a downloaded copy.
#   DEVELOPER_ID_APP="Developer ID Application: Name (TEAMID)"
#                                hardened runtime + timestamp + scripts/macos/RetroHub.entitlements on every Mach-O, signed dmg.
#   NOTARY_PROFILE=<profile>     (needs DEVELOPER_ID_APP) a keychain profile made once with
#                                "xcrun notarytool store-credentials <profile>": the app and the dmg are submitted with
#                                "xcrun notarytool submit --wait" and stapled with "xcrun stapler staple".
# Layout (the Windows layout, exe-relative, so no path code differs): Contents/MacOS/{RetroHub,retrorun,n64run,streamrun,cores/,emu/,data/,
# controls/}, Contents/Frameworks/libSDL2-2.0.0.dylib (+ a Contents/MacOS symlink to it for the N64 plugins), Contents/Resources/{RetroHub.icns,licenses}. User data lives in
# ~/Library/Application Support/RetroHub/userdata/ (hub::data_dir); nothing writes into the bundle.
# bash 3.2 compatible.
set -euo pipefail

BUILD=build-mac-pkg; SKIP_BUILD=0; NO_DMG=0
for a in "$@"; do
    case "$a" in
        --skip-build) SKIP_BUILD=1 ;;
        --no-dmg) NO_DMG=1 ;;
        -h|--help) sed -n 2,17p "$0"; exit 0 ;;
        -*) echo "unknown option: $a" >&2; exit 2 ;;
        *) BUILD="$a" ;;
    esac
done
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
case "$BUILD" in /*) ;; *) BUILD="$ROOT/$BUILD" ;; esac
BIN="$BUILD/bin"
PKG="$BUILD/package"
APP="$PKG/RetroHub.app"
C="$APP/Contents"
VER="$(head -n 1 "$ROOT/VERSION" | tr -d '[:space:]')"; VER="${VER#v}"
DMG="$PKG/RetroHub-macos-arm64.dmg"
ENT="$ROOT/scripts/macos/RetroHub.entitlements"
SIGN_ID="${DEVELOPER_ID_APP:-}"
NOTARY="${NOTARY_PROFILE:-}"
[ -n "$NOTARY" ] && [ -z "$SIGN_ID" ] && { echo "NOTARY_PROFILE needs DEVELOPER_ID_APP" >&2; exit 2; }
step() { echo; echo "== $*"; }

# ---- 1. build the hub, the runners and the from-source cores -------------------------------------------------------------------
if [ "$SKIP_BUILD" = 0 ]; then
    step "Build"
    [ -f "$BUILD/CMakeCache.txt" ] || cmake -S "$ROOT" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0
    cmake --build "$BUILD" --target RetroHub retrorun n64run streamrun mupen64plus_core mgba_link_libretro sameboy_rb_libretro beetle_psx_libretro
    step "Fetch cores (libretro buildbot, SHA-256 pinned)"
    "$ROOT/scripts/fetch-cores.sh" "$BUILD"
    step "N64 plugins"
    if [ ! -f "$BIN/emu/mupen64plus-video-GLideN64.dylib" ] || [ ! -f "$BIN/emu/mupen64plus-audio-sdl.dylib" ] || [ ! -f "$BIN/emu/mupen64plus-rsp-hle.dylib" ]; then
        "$ROOT/scripts/build-n64-plugins-mac.sh" "$BUILD"
    fi
fi
for f in RetroHub retrorun n64run streamrun libSDL2-2.0.0.dylib emu/libmupen64plus.dylib emu/mupen64plus-video-GLideN64.dylib \
         emu/mupen64plus-audio-sdl.dylib emu/mupen64plus-rsp-hle.dylib; do
    [ -e "$BIN/$f" ] || { echo "ERROR: $BIN/$f is missing (run without --skip-build)" >&2; exit 1; }
done

# ---- 2. assemble ----------------------------------------------------------------------------------------------------------------
step "Assemble $APP"
rm -rf "$APP"
# codesign seals only Mach-O files inside Contents/MacOS ("code object is not signed at all ... In subcomponent: MacOS/data/x.json"
# otherwise), so every non-code file lives in Contents/Resources/rh and Contents/MacOS gets symlinks to it: the exe-relative lookups
# (<exe dir>/data, /controls, /cores/info, /emu/*.ini, /VERSION) keep working unchanged.
R="$C/Resources/rh"
mkdir -p "$C/MacOS/cores" "$C/MacOS/emu" "$C/Frameworks" "$R/data" "$R/controls" "$R/cores-info" "$R/emu" "$C/Resources/licenses"
for x in RetroHub retrorun n64run streamrun; do cp "$BIN/$x" "$C/MacOS/$x"; done
cp "$BIN/libSDL2-2.0.0.dylib" "$C/Frameworks/"
# cores: only the macOS .dylib files (the build dir may hold Windows .dll leftovers from a shared tree)
n=0
for f in "$BIN"/cores/*_libretro.dylib; do [ -f "$f" ] && { cp "$f" "$C/MacOS/cores/"; n=$((n+1)); }; done
[ "$n" -ge 8 ] || { echo "ERROR: only $n cores in $BIN/cores (expected fetch-cores.sh + the three from-source cores)" >&2; exit 1; }
for f in "$BIN"/cores/info/*.info; do [ -f "$f" ] && cp "$f" "$R/cores-info/"; done
ln -s ../../Resources/rh/cores-info "$C/MacOS/cores/info"
# N64: core + plugins (code, in MacOS/emu) + ini/cheats/font/custom ini (n64run's find_emu_dir default: <exe dir>/emu)
for f in "$BIN"/emu/*; do
    [ -f "$f" ] || continue
    case "$f" in
        *.dylib) cp "$f" "$C/MacOS/emu/" ;;
        *) cp "$f" "$R/emu/"; ln -s "../../Resources/rh/emu/$(basename "$f")" "$C/MacOS/emu/$(basename "$f")" ;;
    esac
done
# data/: everything the Windows package ships (data/* minus the Windows-only PowerShell helper scripts)
for f in "$ROOT"/data/*; do
    [ "$(basename "$f")" = helpers ] && continue
    cp -R "$f" "$R/data/"
done
ln -s ../Resources/rh/data "$C/MacOS/data"
cp "$ROOT/assets/controls/gamecontrollerdb.txt" "$R/controls/"
ln -s ../Resources/rh/controls "$C/MacOS/controls"
echo "$VER" > "$R/VERSION"
ln -s ../Resources/rh/VERSION "$C/MacOS/VERSION"
cp "$ROOT/LICENSE" "$C/Resources/licenses/RetroHub-LICENSE.txt"
[ -f "$ROOT/THIRD_PARTY.md" ] && cp "$ROOT/THIRD_PARTY.md" "$C/Resources/licenses/"
sed "s/@VERSION@/$VER/g" "$ROOT/scripts/macos/Info.plist.in" > "$C/Info.plist"
printf 'APPL????' > "$C/PkgInfo"

# icon: assets/brand/png holds the sizes the .ico is built from; sips + iconutil make the .icns
ICONSET="$BUILD/RetroHub.iconset"; rm -rf "$ICONSET"; mkdir -p "$ICONSET"
P="$ROOT/assets/brand/png"
cp "$P/retrohub-16.png"   "$ICONSET/icon_16x16.png";     cp "$P/retrohub-32.png"   "$ICONSET/icon_16x16@2x.png"
cp "$P/retrohub-32.png"   "$ICONSET/icon_32x32.png";     cp "$P/retrohub-64.png"   "$ICONSET/icon_32x32@2x.png"
cp "$P/retrohub-128.png"  "$ICONSET/icon_128x128.png";   cp "$P/retrohub-256.png"  "$ICONSET/icon_128x128@2x.png"
cp "$P/retrohub-256.png"  "$ICONSET/icon_256x256.png";   cp "$P/retrohub-512.png"  "$ICONSET/icon_256x256@2x.png"
cp "$P/retrohub-512.png"  "$ICONSET/icon_512x512.png";   cp "$P/retrohub-1024.png" "$ICONSET/icon_512x512@2x.png"
iconutil -c icns "$ICONSET" -o "$C/Resources/RetroHub.icns"

# ---- 3. install names and rpaths ------------------------------------------------------------------------------------------------
step "Fix install names / rpaths"
is_macho() { file -b "$1" | grep -q 'Mach-O'; }
fix_rpaths() {   # $1 file, $2 the rpath it needs (empty: none). Drops every rpath that points into the build tree.
    local f="$1" want="$2" rp
    while IFS= read -r rp; do
        case "$rp" in /usr/lib/*|@*) ;; "") ;; *) install_name_tool -delete_rpath "$rp" "$f" ;; esac
    done < <(otool -l "$f" | awk '$1=="cmd" && $2=="LC_RPATH"{g=1} g && $1=="path"{print $2; g=0}')
    if [ -n "$want" ] && ! otool -l "$f" | grep -q "path $want "; then install_name_tool -add_rpath "$want" "$f"; fi
}
for x in RetroHub retrorun n64run streamrun; do fix_rpaths "$C/MacOS/$x" "@executable_path/../Frameworks"; done
install_name_tool -id "@rpath/libSDL2-2.0.0.dylib" "$C/Frameworks/libSDL2-2.0.0.dylib"
# emu/*.dylib (core + plugins) carry rpath @loader_path/.. (= Contents/MacOS) and have no header room for a second rpath, so SDL2 is
# reachable from there through a relative symlink to the one real copy in Contents/Frameworks (dyld loads it once: same real path).
ln -s ../Frameworks/libSDL2-2.0.0.dylib "$C/MacOS/libSDL2-2.0.0.dylib"
for f in "$C"/MacOS/emu/*.dylib; do fix_rpaths "$f" ""; done
for f in "$C"/MacOS/cores/*.dylib; do   # the buildbot cores carry relative / absolute build-machine install names
    fix_rpaths "$f" ""
    install_name_tool -id "@rpath/$(basename "$f")" "$f"
done

# ---- 4. sign (inside out) ---------------------------------------------------------------------------------------------------------
step "Sign"
if [ -n "$SIGN_ID" ]; then
    echo "Developer ID signing: $SIGN_ID (hardened runtime, entitlements $ENT)"
    SIGN_ARGS=(--force --timestamp --options runtime --sign "$SIGN_ID")
else
    echo "NOTE: ad-hoc signing only (DEVELOPER_ID_APP not set): not Developer ID signed, not notarized."
    SIGN_ARGS=(--force --sign -)
fi
for f in "$C"/Frameworks/*.dylib "$C"/MacOS/emu/*.dylib "$C"/MacOS/cores/*.dylib; do codesign "${SIGN_ARGS[@]}" "$f"; done
for x in retrorun n64run streamrun; do
    if [ -n "$SIGN_ID" ]; then codesign "${SIGN_ARGS[@]}" --entitlements "$ENT" "$C/MacOS/$x"; else codesign "${SIGN_ARGS[@]}" "$C/MacOS/$x"; fi
done
if [ -n "$SIGN_ID" ]; then codesign "${SIGN_ARGS[@]}" --entitlements "$ENT" "$APP"; else codesign "${SIGN_ARGS[@]}" "$APP"; fi
codesign --verify --deep --strict "$APP" && echo "codesign --verify --deep --strict: OK"

# ---- 5. checks --------------------------------------------------------------------------------------------------------------------
step "Check Mach-O dependencies"
bad=0
while IFS= read -r -d '' f; do
    is_macho "$f" || continue
    id="$(otool -D "$f" 2>/dev/null | sed -n 2p)"
    while IFS= read -r dep; do
        [ "$dep" = "$id" ] && continue
        case "$dep" in /usr/lib/*|/System/*|@rpath/*|@executable_path/*|@loader_path/*) ;; *) echo "BAD dependency in ${f#$APP/}: $dep"; bad=1 ;; esac
    done < <(otool -L "$f" | tail -n +2 | awk '{print $1}')
    while IFS= read -r rp; do
        case "$rp" in /usr/lib/*|@*) ;; *) echo "BAD rpath in ${f#$APP/}: $rp"; bad=1 ;; esac
    done < <(otool -l "$f" | awk '$1=="cmd" && $2=="LC_RPATH"{g=1} g && $1=="path"{print $2; g=0}')
done < <(find "$APP" -type f -print0)
[ "$bad" = 0 ] || { echo "ERROR: the bundle depends on files outside itself" >&2; exit 1; }
echo "OK: only /usr/lib, /System and @rpath/@executable_path/@loader_path references"

# ---- 6. notarize the app (Developer ID only) ----------------------------------------------------------------------------------------
notarize() {   # $1 file to submit (zip or dmg)
    xcrun notarytool submit "$1" --keychain-profile "$NOTARY" --wait
}
if [ -n "$NOTARY" ]; then
    step "Notarize the app"
    ditto -c -k --keepParent "$APP" "$PKG/RetroHub-notarize.zip"
    notarize "$PKG/RetroHub-notarize.zip"
    rm -f "$PKG/RetroHub-notarize.zip"
    xcrun stapler staple "$APP"
fi

# ---- 7. dmg -----------------------------------------------------------------------------------------------------------------------
if [ "$NO_DMG" = 0 ]; then
    step "Create $DMG"
    STAGE="$PKG/dmg-stage"; rm -rf "$STAGE" "$DMG"; mkdir -p "$STAGE"
    cp -R "$APP" "$STAGE/RetroHub.app"      # cp -R keeps symlinks and the signature
    ln -s /Applications "$STAGE/Applications"
    hdiutil create -volname RetroHub -srcfolder "$STAGE" -format UDZO -ov "$DMG"
    rm -rf "$STAGE"
    if [ -n "$SIGN_ID" ]; then codesign --force --timestamp --sign "$SIGN_ID" "$DMG"; fi
    if [ -n "$NOTARY" ]; then step "Notarize the dmg"; notarize "$DMG"; xcrun stapler staple "$DMG"; fi
    shasum -a 256 "$DMG"
fi
step "Done: $APP"
[ -z "$SIGN_ID" ] && echo "(ad-hoc signed; not Developer ID signed, not notarized)"
exit 0
