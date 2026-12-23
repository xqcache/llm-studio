#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
root=$(cd .. && pwd -P)
cmake --preset macos
cmake --build --preset macos --parallel 6
ctest --preset macos
sh ./scripts/smoke.sh "$root/build/release/ModelIsle.app" "$(mktemp -d "$root/build/.cmake/smoke.XXXXXX")"
cmake --install "$root/build/.cmake" --config Release
