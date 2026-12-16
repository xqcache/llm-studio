#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
root=$(cd .. && pwd -P)
cmake --preset macos
cmake --build --preset macos --parallel 6
ctest --preset macos
app='LLM Studio.app'
stage=$(mktemp -d "$root/build/.cmake/package.XXXXXX")
/usr/bin/ditto "$root/build/release/$app" "$stage/$app"
sh ./scripts/smoke.sh "$stage/$app" "$stage/smoke"
mkdir -p "$root/bin"
if [ -e "$root/bin/$app" ]; then
    mv "$root/bin/$app" "$stage/Previous.app"
fi
if ! mv "$stage/$app" "$root/bin/"; then
    if [ -e "$stage/Previous.app" ]; then mv "$stage/Previous.app" "$root/bin/$app"; fi
    exit 1
fi
echo "$root/bin/$app"
