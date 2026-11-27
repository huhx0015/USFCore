#!/bin/sh
# Builds the harness (usf_trial.c) for an Android phone (arm64) with the NDK, to run from a shell:
#   sh tools/build-android.sh [name] [extra clang flags]
#   adb push <out>/<name> /data/local/tmp/ ; adb shell /data/local/tmp/<name> <song> <seconds>
# "name" tells builds apart (usf_trial by default). -DUSE_SSE2NEON -D__ARM_NEON__=1 -include
# <the core>/src/rsp_neon.h gives the sound processor its vector code through NEON.
#   RSP          where the sound processor's sources are (by default the submodule)
#   OUT          the folder to build into (by default build/android here, or
#                build/usf-trial/android in RetroTunes)
#   ANDROID_NDK  where the NDK is (by default the newest in the Android SDK on Windows)
set -e
CORE="$(cd "$(dirname "$0")/.." && pwd)"
NAME="${1:-usf_trial}"
[ $# -gt 0 ] && shift
if [ -d "$CORE/third_party/rsp-cxd4" ]; then
    # A repository of its own.
    RSP="${RSP:-$CORE/third_party/rsp-cxd4}"
    OUT="${OUT:-$CORE/build/android}"
else
    # Inside RetroTunes: playback/usf-core.
    ROOT="$(cd "$CORE/../.." && pwd)"
    RSP="${RSP:-$ROOT/third_party/rsp-cxd4}"
    OUT="${OUT:-$ROOT/build/usf-trial/android}"
fi
NDK="${ANDROID_NDK:-${ANDROID_NDK_HOME:-$(ls -d "$LOCALAPPDATA"/Android/Sdk/ndk/*/ | tail -1)}}"
BIN="$(ls -d "$NDK"/toolchains/llvm/prebuilt/*/ | head -1)bin"
CLANG="$BIN/clang"
[ -f "$CLANG" ] || CLANG="$BIN/clang.exe"
SRC="$CORE/src"
mkdir -p "$OUT"
"$CLANG" --target=aarch64-linux-android24 -O3 -flto -fPIE -pie "$@" \
    -I "$RSP" -I "$SRC" -I "$CORE/include" \
    "$SRC/n64_cpu.c" "$SRC/n64_bus.c" "$SRC/usf_core.c" "$SRC/rsp_host.c" \
    "$RSP/su.c" "$RSP/vu/vu.c" "$RSP/vu/add.c" "$RSP/vu/divide.c" "$RSP/vu/logical.c" "$RSP/vu/multiply.c" "$RSP/vu/select.c" \
    "$CORE/tools/usf_trial.c" \
    -lm -o "$OUT/$NAME"
ls -l "$OUT/$NAME"
