#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
EVOGINE_DIR="${EVOGINE_DIR:-$ROOT/../evogine}"
BUILD_DIR="${BUILD_DIR:-$ROOT/build-web}"
CONFIGURATION="${CONFIGURATION:-Release}"

if [ -z "${EMSDK:-}" ] && [ -f "$HOME/emsdk/emsdk_env.sh" ]; then
    source "$HOME/emsdk/emsdk_env.sh" >/dev/null 2>&1
fi

GENERATOR=()
command -v ninja >/dev/null 2>&1 && GENERATOR=(-G Ninja)

cmake -S "$ROOT" -B "$BUILD_DIR" "${GENERATOR[@]}" \
    --toolchain="$EVOGINE_DIR/src/platform/emscripten/toolchain/emscripten.cmake" \
    -DCMAKE_BUILD_TYPE="$CONFIGURATION" \
    -DEVOGINE_DIR="$EVOGINE_DIR"
cmake --build "$BUILD_DIR" -j"$(nproc)"
echo "Web build ready in $BUILD_DIR/web"
