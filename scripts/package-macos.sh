#!/bin/sh
# Called by CMake with the selected Qt kit and both build products.
set -eu
qml=$("$1" --query QT_INSTALL_QML)
plugins=$("$1" --query QT_INSTALL_PLUGINS)
deploy=$2
out=$5
app='ModelIsle.app'
mkdir -p "$out"
stage=$(mktemp -d "$out/.package.XXXXXX")
trap 'if [ ! -e "$stage/previous" ]; then rm -rf "$stage"; fi' EXIT
/usr/bin/ditto "$3" "$stage/$app"
cp "$4" "$stage/$app/Contents/MacOS/llm-energy"
# The UI imports the Basic style directly. Package only those modules and
# the native macOS plugins we actually use (SQLite only, no multimedia).
bundle="$stage/$app/Contents"
# An incremental build can still contain old helpers. Only clean the staging copy.
rm -f "$bundle/MacOS/llms" "$bundle/MacOS/llmsd" "$bundle/MacOS/llm-studio"
set -- "-executable=$bundle/MacOS/llm-energy"
for helper in modelisle modelisled; do
    if [ -x "$bundle/Helpers/$helper" ]; then set -- "$@" "-executable=$bundle/Helpers/$helper"; fi
done
for module in Qt/labs/folderlistmodel QML QtQml QtQml/Models QtQml/WorkerScript QtQuick QtQuick/Window \
              QtQuick/Dialogs QtQuick/Dialogs/quickimpl QtQuick/Layouts QtQuick/Templates QtQuick/Controls QtQuick/Controls/impl \
              QtQuick/Controls/Basic QtQuick/Controls/Basic/impl; do
    dest="$bundle/Resources/qml/$module"
    mkdir -p "$dest"
    cp "$qml/$module/qmldir" "$dest/"
    if [ -d "$qml/$module/qml" ]; then cp -R "$qml/$module/qml" "$dest/"; fi
    for file in "$qml/$module/"*.qml "$qml/$module/"*.dylib; do
        [ -f "$file" ] || continue
        cp "$file" "$dest/"
        case "$file" in *.dylib) set -- "$@" "-executable=$dest/${file##*/}" ;; esac
    done
done
for plugin in sqldrivers/libqsqlite platforms/libqcocoa platforms/libqoffscreen imageformats/libqsvg imageformats/libqjpeg imageformats/libqtiff imageformats/libqwebp \
              tls/libqsecuretransportbackend; do
    mkdir -p "$bundle/PlugIns/${plugin%/*}"
    cp "$plugins/$plugin.dylib" "$bundle/PlugIns/$plugin.dylib"
    set -- "$@" "-executable=$bundle/PlugIns/$plugin.dylib"
done
# Qt renamed the Apple network information backend between releases.
# Deploy the selected kit's optional plugins, independent of their names.
for plugin in "$plugins/networkinformation/"*.dylib; do
    [ -f "$plugin" ] || continue
    case "$plugin" in *_debug.dylib) continue ;; esac
    dest="$bundle/PlugIns/networkinformation"
    mkdir -p "$dest"
    cp "$plugin" "$dest/"
    set -- "$@" "-executable=$dest/${plugin##*/}"
done
# Qt 6.8 cannot disable its own ad-hoc signing. We re-sign after adding qt.conf.
if "$deploy" -help 2>&1 | grep -q -- '-no-codesign'; then
    set -- -no-codesign "$@"
fi
"$deploy" "$stage/$app" -no-plugins -always-overwrite "$@"
printf '[Paths]\nPrefix = .\nPlugins = PlugIns\nQmlImports = Resources/qml\n' > "$bundle/Resources/qt.conf"
# Resources/qml is sealed as data by codesign --deep, so sign its binaries first.
find "$bundle/Resources/qml" -name '*.dylib' -exec /usr/bin/codesign --force --sign - {} +
find "$bundle/Resources/qml" -name '*.dylib' -exec /usr/bin/codesign --verify --strict {} +
/usr/bin/codesign --force --sign - "$bundle/MacOS/llm-energy"
for helper in modelisle modelisled; do
    if [ -x "$bundle/Helpers/$helper" ]; then /usr/bin/codesign --force --sign - "$bundle/Helpers/$helper"; fi
done
/usr/bin/codesign --force --deep --sign - "$stage/$app"
/usr/bin/codesign --verify --deep --strict "$stage/$app"
if [ -e "$out/$app" ]; then
    mv "$out/$app" "$stage/previous"
fi
if ! mv "$stage/$app" "$out/$app"; then
    if [ -e "$stage/previous" ]; then mv "$stage/previous" "$out/$app"; fi
    exit 1
fi
if [ -e "$stage/previous" ]; then rm -rf "$stage/previous"; fi
echo "$out/$app"
