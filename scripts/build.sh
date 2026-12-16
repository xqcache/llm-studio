#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
root=$(cd .. && pwd -P)
qt=${QT_ROOT:-/opt/Qt/6.12.0/macos}
cmake --preset macos -DCMAKE_PREFIX_PATH="$qt"
cmake --build --preset macos --parallel 6
ctest --preset macos
app='LLM Studio.app'
stage=$(mktemp -d "$root/build/package.XXXXXX")
/usr/bin/ditto "$root/build/llm-studio/dist/$app" "$stage/$app"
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
