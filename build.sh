#!/bin/sh
# Build the driver for Android (arm64) and package it into dist/.
#
# usage: ./build.sh [path-to-android-ndk]
#   The NDK can also come from ANDROID_NDK_HOME or ANDROID_NDK_ROOT.
#   ANDROID_API selects the minimum Android API level (default: 34).
#   BUILD_DIR overrides build-android (API 34) or build-android-api<level>.
#   DIST_DIR overrides the ZIP output directory (default: dist).
# Requires: meson, ninja, python3 (mako, packaging), glslangValidator, and the NDK's llvm-strip.
set -eu

cd "$(dirname "$0")"

API="${ANDROID_API:-34}"
case "$API" in
   *[!0-9]*|0*) echo "error: invalid Android API level: $API" >&2; exit 1 ;;
esac

NDK="${1:-${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-}}}"
if [ -z "$NDK" ] || [ ! -d "$NDK" ]; then
   echo "error: pass the Android NDK path or set ANDROID_NDK_HOME" >&2
   exit 1
fi

case "$(uname -s)" in
   Linux*) HOST=linux-x86_64; EXE=; WRAP= ;;
   Darwin*) HOST=darwin-x86_64; EXE=; WRAP= ;;
   MINGW*|MSYS*|CYGWIN*) HOST=windows-x86_64; EXE=.exe; WRAP=.cmd ;;
   *) echo "error: unsupported host $(uname -s)" >&2; exit 1 ;;
esac

BIN="$NDK/toolchains/llvm/prebuilt/$HOST/bin"
if [ ! -f "$BIN/aarch64-linux-android${API}-clang$WRAP" ] ||
   [ ! -f "$BIN/aarch64-linux-android${API}-clang++$WRAP" ]; then
   echo "error: no API $API arm64 C/C++ compilers in $BIN" >&2
   exit 1
fi

if [ ! -f "$BIN/llvm-strip$EXE" ]; then
   echo "error: llvm-strip not found in $BIN" >&2
   exit 1
fi

PYTHON=python3
command -v "$PYTHON" >/dev/null 2>&1 || PYTHON=python
for tool in meson ninja "$PYTHON" glslangValidator; do
   if ! command -v "$tool" >/dev/null 2>&1; then
      echo "error: $tool not found in PATH" >&2
      exit 1
   fi
done

DEFAULT_BUILD=build-android
if [ "$API" != 34 ]; then
   DEFAULT_BUILD="build-android-api$API"
fi
BUILD="${BUILD_DIR:-$DEFAULT_BUILD}"
mkdir -p "$BUILD"

CROSS_CONFIG=$(cat <<EOF
[binaries]
c = '$BIN/aarch64-linux-android${API}-clang$WRAP'
cpp = '$BIN/aarch64-linux-android${API}-clang++$WRAP'
ar = '$BIN/llvm-ar$EXE'
strip = '$BIN/llvm-strip$EXE'

[properties]
cpp_link_args = ['-static-libstdc++']

[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'aarch64'
endian = 'little'
EOF
)

if [ -f "$BUILD/build.ninja" ] &&
   { [ ! -f "$BUILD/cross.ini" ] || [ "$(cat "$BUILD/cross.ini")" != "$CROSS_CONFIG" ]; }; then
   echo "error: $BUILD was configured with a different toolchain; choose a fresh BUILD_DIR" >&2
   exit 1
fi

# PGO: pgo/radv.profdata was trained on this exact source (Xclipse 920, probes and CTS subsets).
# Built with ThinLTO as it was measured. NO_PGO=1 builds without both.
FLAGS="'-march=armv8.2-a'"
LTO=
if [ -f pgo/radv.profdata ] && [ -z "${NO_PGO:-}" ]; then
   case "$HOST" in windows-*) PROF="$(pwd -W)/pgo/radv.profdata" ;; *) PROF="$(pwd)/pgo/radv.profdata" ;; esac
   FLAGS="$FLAGS, '-fprofile-use=$PROF', '-Wno-profile-instr-unprofiled', '-Wno-profile-instr-out-of-date', '-Wno-backend-plugin'"
   LTO="-Db_lto=true -Db_lto_mode=thin -Dallow-broken-lto=true"
fi

if [ ! -f "$BUILD/build.ninja" ]; then
   printf '%s\n' "$CROSS_CONFIG" > "$BUILD/cross.ini"
   meson setup "$BUILD" --cross-file "$BUILD/cross.ini" \
      -Dbuildtype=debugoptimized -Db_ndebug=true \
      -Dplatforms=android -Dplatform-sdk-version="$API" -Dandroid-stub=true -Dandroid-strict=false \
      -Dandroid-libbacktrace=disabled \
      -Dvulkan-drivers=amd -Dgallium-drivers= -Dvulkan-layers= -Dtools= \
      -Dllvm=disabled -Dzstd=disabled -Dlmsensors=disabled -Dperfetto=false \
      -Dglx=disabled -Dgbm=disabled -Degl=disabled -Dgles1=disabled -Dgles2=disabled \
      -Dallow-fallback-for=libdrm,perfetto --force-fallback-for=expat,libdrm,zlib \
      -Dlibdrm:default_library=static -Dexpat:default_library=static -Dzlib:default_library=static \
      $LTO "-Dc_args=[$FLAGS]" "-Dcpp_args=[$FLAGS]"
fi

ninja -C "$BUILD" src/amd/vulkan/libvulkan_radeon.so

"$BIN/llvm-strip$EXE" -o "$BUILD/vulkan.radeon.so" "$BUILD/src/amd/vulkan/libvulkan_radeon.so"
"$PYTHON" android/package.py "$BUILD/vulkan.radeon.so" "${DIST_DIR:-dist}" "$API"
