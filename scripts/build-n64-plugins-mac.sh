#!/bin/bash
# Builds the mupen64plus plugins RetroHub's n64run loads on macOS (arm64) from pinned, SHA-256 checked source tarballs
# (docs/MACOS.md, "N64 on macOS"). Counterpart of scripts/fetch-emu.ps1 (Windows downloads the official 2.6.0 bundle + a GLideN64 CI build).
#
#   scripts/build-n64-plugins-mac.sh [build-dir]        (default: build-mac; must already contain bin/libSDL2-2.0.0.dylib and the
#                                                         sdl2 FetchContent tree, i.e. `cmake --build <dir> --target n64run mupen64plus_core`)
# Output into <build-dir>/bin/emu/:
#   mupen64plus-rsp-hle.dylib, mupen64plus-audio-sdl.dylib, mupen64plus-video-GLideN64.dylib, GLideN64.custom.ini
# The plugins link the SAME SDL2 dylib as n64run (<build-dir>/bin/libSDL2-2.0.0.dylib, rpath @loader_path/..), so the bundle is
# self-contained; everything else they use is a system library / framework.
# Downloaded sources are untrusted data: each goes into its own fresh directory under <build-dir>/n64-plugins/ and is only ever
# compiled, never executed, and only after the SHA-256 matches.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="${1:-$ROOT/build-mac}"
BUILD="$(cd "$BUILD" && pwd)"
EMU="$BUILD/bin/emu"
WORK="$BUILD/n64-plugins"
SDL_DYLIB="$BUILD/bin/libSDL2-2.0.0.dylib"
API="$BUILD/_deps/m64p_core-src/src/api"   # mupen64plus 2.6.0 API headers (FetchContent in CMakeLists.txt)
SDL_INC="$BUILD/_deps/sdl2-src/include"
SDL_CFG="$BUILD/_deps/sdl2-build/include-config-release"   # generated SDL_config.h (<SDL2/...> layout)
[ -f "$SDL_DYLIB" ] || { echo "missing $SDL_DYLIB: build n64run first" >&2; exit 1; }
[ -d "$SDL_INC" ] || { echo "missing $SDL_INC" >&2; exit 1; }
[ -d "$SDL_CFG" ] || SDL_CFG="$(ls -d "$BUILD"/_deps/sdl2-build/include-config-* | head -1)"
mkdir -p "$EMU" "$WORK"
JOBS="$(sysctl -n hw.ncpu)"

# name | url | sha256
RSP_URL=https://github.com/mupen64plus/mupen64plus-rsp-hle/archive/refs/tags/2.6.0.tar.gz
RSP_SHA=55099a5089b1dd841080d4dcb8be367c65559c1ce3d29bef34682a0a5d0f80e5
AUD_URL=https://github.com/mupen64plus/mupen64plus-audio-sdl/archive/refs/tags/2.6.0.tar.gz
AUD_SHA=0803b84870bf035e5352f91bd9bf2d3f0661b48ae5a17bc6363e931478daf137
GL_COMMIT=a04081a            # = a04081ad6a966a9413bea63a55f502e0dc98bb18, the same GLideN64 commit as the Windows build (scripts/fetch-emu.ps1); the short form names the tarball folder, so the pinned SHA-256 depends on it
GL_URL=https://github.com/gonetz/GLideN64/archive/$GL_COMMIT.tar.gz
GL_SHA=ef76a7d40edb7f170a5573d20b7fbbd495df3b1a49c4f5f8d02c9a8eb48079e6

fetch() {   # fetch <name> <url> <sha> -> $WORK/<name>/src (fresh)
  local name="$1" url="$2" sha="$3" d="$WORK/$1"
  rm -rf "$d"; mkdir -p "$d/src"
  curl -fsSL "$url" -o "$d/$name.tar.gz"
  local got; got="$(shasum -a 256 "$d/$name.tar.gz" | cut -d' ' -f1)"
  [ "$got" = "$sha" ] || { echo "SHA-256 mismatch for $name: $got (expected $sha)" >&2; exit 1; }
  tar xzf "$d/$name.tar.gz" -C "$d/src" --strip-components=1
}

# ---- rsp-hle (pure C)
fetch rsp-hle "$RSP_URL" "$RSP_SHA"
make -C "$WORK/rsp-hle/src/projects/unix" -j"$JOBS" all OS=OSX ARCH=arm64 CPU=ARM64 APIDIR="$API" 2>&1 | tail -3
cp "$WORK/rsp-hle/src/projects/unix/mupen64plus-rsp-hle.dylib" "$EMU/mupen64plus-rsp-hle.dylib"

# ---- audio-sdl (no speexdsp / libsamplerate: built-in resampler only, no pkg-config needed; SDL2; linked against the project's SDL2 dylib, not Homebrew)
fetch audio-sdl "$AUD_URL" "$AUD_SHA"
make -C "$WORK/audio-sdl/src/projects/unix" -j"$JOBS" all OS=OSX ARCH=arm64 CPU=ARM64 APIDIR="$API" \
  PKG_CONFIG=true NO_SPEEX=1 NO_SRC=1 \
  SDL_CFLAGS="-I$SDL_INC -I$SDL_INC/.. -I$SDL_CFG -I$SDL_CFG/.. -D_REENTRANT" \
  SDL_LDLIBS="$SDL_DYLIB -Wl,-rpath,@loader_path/.." 2>&1 | tail -3
cp "$WORK/audio-sdl/src/projects/unix/mupen64plus-audio-sdl.dylib" "$EMU/mupen64plus-audio-sdl.dylib"

# ---- GLideN64 (CMake). NOHQ: no hi-res texture pack support (needs libpng/zstd); NO_OSD: no FreeType text (RetroHub draws its own OSD);
# MUPENPLUSAPI_GLIDENUI off: no Qt config dialog (settings come from the core config / n64run --gfx).
fetch gliden64 "$GL_URL" "$GL_SHA"
GLS="$WORK/gliden64/src"
cmake -S "$GLS/src" -B "$WORK/gliden64/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DMUPENPLUSAPI=On -DNOHQ=On -DNO_OSD=On -DUSE_IPO=Off -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
  -DCMAKE_CXX_FLAGS="-DGL_SILENCE_DEPRECATION -Wno-everything -I$SDL_INC/.. -I$SDL_CFG/.." \
  -DCMAKE_SHARED_LINKER_FLAGS="-Wl,-undefined,dynamic_lookup -Wl,-rpath,@loader_path/.." \
  2>&1 | tail -3
cmake --build "$WORK/gliden64/build" -j"$JOBS" 2>&1 | tail -5
GLOUT="$(find "$WORK/gliden64/build" -name 'mupen64plus-video-GLideN64.*' \( -name '*.dylib' -o -name '*.so' \) | head -1)"
[ -n "$GLOUT" ] || { echo "GLideN64 build produced no plugin" >&2; exit 1; }
cp "$GLOUT" "$EMU/mupen64plus-video-GLideN64.dylib"
cp "$GLS/ini/GLideN64.custom.ini" "$EMU/GLideN64.custom.ini"

# plugins reference themselves by file name; make the install name match, and ad-hoc sign (arm64 requires a signature to load)
for p in rsp-hle audio-sdl video-GLideN64; do
  f="$EMU/mupen64plus-$p.dylib"
  install_name_tool -id "@rpath/mupen64plus-$p.dylib" "$f"
  codesign --force -s - "$f"
  echo "== $f"; otool -L "$f" | tail -n +2
done
