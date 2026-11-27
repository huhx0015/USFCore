#!/bin/sh
# Builds the harness (usf_trial.c) with Emscripten, to run under Node:
#   sh tools/build-wasm.sh [extra emcc flags]
# then: node <out>/usf_trial.js <song> <seconds> [out.wav] [--states] [--beside]
# -msse2 -msimd128 -DARCH_MIN_SSE2 gives the sound processor its vector code (the same samples,
# up to twice as fast).
#   RSP   where the sound processor's sources are (by default the submodule)
#   OUT   the folder to build into (by default build/ here, or build/usf-trial in RetroTunes)
#   EMSDK where Emscripten is, if emcc is not on the PATH
set -e
CORE="$(cd "$(dirname "$0")/.." && pwd)"
if [ -d "$CORE/third_party/rsp-cxd4" ]; then
    # A repository of its own.
    RSP="${RSP:-$CORE/third_party/rsp-cxd4}"
    OUT="${OUT:-$CORE/build}"
else
    # Inside RetroTunes: playback/usf-core.
    ROOT="$(cd "$CORE/../.." && pwd)"
    RSP="${RSP:-$ROOT/third_party/rsp-cxd4}"
    OUT="${OUT:-$ROOT/build/usf-trial}"
fi
if command -v emcc >/dev/null 2>&1; then
    EMCC=emcc
else
    # An emsdk that is not switched on in this shell (Windows: %LOCALAPPDATA%\emsdk).
    EMSDK="${EMSDK:-$LOCALAPPDATA/emsdk}"
    export EMSDK
    EMSDK_PYTHON="$(ls -d "$EMSDK"/python/*/ | head -1)python.exe"
    export EMSDK_PYTHON
    EMSDK_NODE="$(ls -d "$EMSDK"/node/*/ | head -1)bin/node.exe"
    [ -f "$EMSDK_NODE" ] || EMSDK_NODE="$(ls -d "$EMSDK"/node/*/ | head -1)node.exe"
    export EMSDK_NODE
    EMCC="$EMSDK/upstream/emscripten/emcc"
fi
SRC="$CORE/src"
mkdir -p "$OUT"
"$EMCC" -O3 -flto "$@" \
    -I "$RSP" -I "$SRC" -I "$CORE/include" \
    "$SRC/n64_cpu.c" "$SRC/n64_bus.c" "$SRC/usf_core.c" "$SRC/rsp_host.c" \
    "$RSP/su.c" "$RSP/vu/vu.c" "$RSP/vu/add.c" "$RSP/vu/divide.c" "$RSP/vu/logical.c" "$RSP/vu/multiply.c" "$RSP/vu/select.c" \
    "$CORE/tools/usf_trial.c" \
    -sNODERAWFS=1 -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1MB \
    -o "$OUT/usf_trial.js"
ls -l "$OUT/usf_trial.wasm"
