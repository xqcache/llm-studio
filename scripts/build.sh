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
cmake --install "$root/build/llm-studio" --prefix "$stage"
# The UI imports the Basic style directly. Package only those modules and
# the native macOS plugins we actually use (SQLite only, no multimedia).
bundle="$stage/$app/Contents"
set -- "-executable=$bundle/MacOS/llm-energy"
for module in QML QtQml QtQml/Models QtQml/WorkerScript QtQuick QtQuick/Window \
              QtQuick/Dialogs QtQuick/Dialogs/quickimpl QtQuick/Layouts QtQuick/Templates QtQuick/Controls QtQuick/Controls/impl \
              QtQuick/Controls/Basic QtQuick/Controls/Basic/impl; do
    dest="$bundle/Resources/qml/$module"
    mkdir -p "$dest"
    cp "$qt/qml/$module/qmldir" "$dest/"
    if [ -d "$qt/qml/$module/qml" ]; then cp -R "$qt/qml/$module/qml" "$dest/"; fi
    for file in "$qt/qml/$module/"*.qml "$qt/qml/$module/"*.dylib; do
        [ -f "$file" ] || continue
        cp "$file" "$dest/"
        case "$file" in *.dylib) set -- "$@" "-executable=$dest/${file##*/}" ;; esac
    done
done
for plugin in sqldrivers/libqsqlite platforms/libqcocoa platforms/libqoffscreen imageformats/libqsvg \
              tls/libqsecuretransportbackend networkinformation/libqapplenetworkinformation; do
    mkdir -p "$bundle/PlugIns/${plugin%/*}"
    cp "$qt/plugins/$plugin.dylib" "$bundle/PlugIns/$plugin.dylib"
    set -- "$@" "-executable=$bundle/PlugIns/$plugin.dylib"
done
"$qt/bin/macdeployqt" "$stage/$app" -no-plugins -always-overwrite -no-codesign "$@"
printf '[Paths]\nPrefix = .\nPlugins = PlugIns\nQmlImports = Resources/qml\n' > "$bundle/Resources/qt.conf"
# Resources/qml is sealed as data by codesign --deep, so sign its binaries first.
find "$bundle/Resources/qml" -name '*.dylib' -exec /usr/bin/codesign --force --sign - {} +
find "$bundle/Resources/qml" -name '*.dylib' -exec /usr/bin/codesign --verify --strict {} +
/usr/bin/codesign --force --sign - "$bundle/MacOS/llm-energy"
/usr/bin/codesign --force --deep --sign - "$stage/$app"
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
