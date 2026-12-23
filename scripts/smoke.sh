#!/bin/sh
# Verify the staged distribution without touching the user's registry, models or service.
set -eu
bundle=$(cd "$1/Contents" && pwd -P)
fixture=$2
mkdir -p "$fixture/shots"
/usr/bin/codesign --verify --deep --strict "$bundle/.."
find "$bundle/Resources/qml" -name '*.dylib' -exec /usr/bin/codesign --verify --strict {} +
export MODELISLE_HOME="$fixture/home" LLM_STUDIO_SHOTS="$fixture/shots"
export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software
for tool in modelisle modelisled; do
    if [ -x "$bundle/Helpers/$tool" ]; then "$bundle/Helpers/$tool" --version; fi
done
export QT_PLUGIN_PATH="$bundle/PlugIns" QML_IMPORT_PATH="$bundle/Resources/qml"
# A missing framework or incompatible architecture must fail before installation.
rc=0
"$bundle/MacOS/llm-energy" || rc=$?
test "$rc" -eq 2
"$bundle/MacOS/ModelIsle" > "$fixture/render.log" 2>&1 || { cat "$fixture/render.log"; exit 1; }
test -s "$MODELISLE_HOME/data/studio.db"
if grep -Ei 'Studio history:|QSQLITE driver not loaded|qrc:/qml/|QQmlApplicationEngine failed|Cannot load library|is not installed' "$fixture/render.log"; then
    exit 1
fi
for i in 0 1 2 3 4 5 6 7 8 9 10; do
    test -s "$fixture/shots/$i.png"
done
echo "Rendered all eleven pages with the bundled Qt runtime."
