#!/bin/bash
# Make the same self-contained app and DMG here and on the GitHub runner.
set -euo pipefail
cd "$(dirname "$0")/.."
: "${QT_ROOT_DIR:?Set QT_ROOT_DIR to the Qt 6.8.3 macos directory}"
qt="$(cd "$QT_ROOT_DIR" && pwd)"
base="$PWD/build-mac"
build="$base/app"
prefix="$base/deps/ffmpeg"
mkdir -p "$base" dist
if [[ ! -f "$prefix/build.sha256" ]] || ! shasum -a 256 -c "$prefix/build.sha256"; then
    bash scripts/ffmpeg-macos.sh
    shasum -a 256 scripts/ffmpeg-macos.sh > "$prefix/build.sha256"
fi
cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    '-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64' -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 \
    -DCMAKE_PREFIX_PATH="$prefix;$qt" -DBUILD_TESTING=ON
cmake --build "$build" --parallel "${JOBS:-4}"
ctest --test-dir "$build" --output-on-failure

work="$(mktemp -d "$base/package.XXXXXX")"
stage="$work/disk"
app="$stage/HosMirror.app"
contents="$app/Contents"
bin="$contents/MacOS/HosMirror"
res="$contents/Resources"
mkdir -p "$stage"
ditto --noextattr --noqtn "$build/HosMirror.app" "$app"
version="$(/usr/libexec/PlistBuddy -c 'Print CFBundleShortVersionString' "$contents/Info.plist")"
plutil -lint "$contents/Info.plist"
# Import only QtQuick and its dependencies. Qt's recursive plugin scan would
# also package unrelated database drivers and optional controls.
"$qt/bin/macdeployqt" "$app" -libpath="$prefix/lib" -no-plugins -no-strip
mkdir -p "$res/licenses"
cp THIRD_PARTY_NOTICES.md "$prefix"/COPYING.* "$res/licenses/"
cat > "$res/qt.conf" <<'QTCONF'
[Paths]
Plugins = PlugIns
Imports = Resources/qml
QmlImports = Resources/qml
QTCONF
for plugin in platforms/libqcocoa platforms/libqoffscreen tls/libqsecuretransportbackend networkinformation/libqscnetworkreachability; do
    mkdir -p "$contents/PlugIns/${plugin%/*}"
    cp "$qt/plugins/$plugin.dylib" "$contents/PlugIns/$plugin.dylib"
done
for module in QML QtQml QtQml/Models QtQml/WorkerScript QtQuick; do
    mkdir -p "$res/qml/$module"
    cp "$qt/qml/$module/qmldir" "$res/qml/$module/"
    if [[ "$module" != QML ]]; then
        cp "$qt/qml/$module/"*.dylib "$res/qml/$module/"
    fi
done
for lib in avcodec avutil swscale; do
    soname="$(otool -arch arm64 -D "$prefix/lib/lib$lib.dylib" | tail -1)"
    test -f "$contents/Frameworks/${soname##*/}"
done
test -s "$res/HosMirror.icns"
test -s "$contents/PlugIns/platforms/libqcocoa.dylib"
# Check both slices, including plugins that a startup test might not load.
while IFS= read -r -d '' file; do
    if [[ "$(file -b "$file")" != Mach-O* ]]; then continue; fi
    lipo "$file" -verify_arch arm64 x86_64
    otool -arch all -L "$file" > "$work/links"
    while IFS= read -r lib; do
        case "$lib" in
            @rpath/*) test -e "$contents/Frameworks/${lib#@rpath/}" || { echo "Missing $lib"; exit 1; } ;;
            /System/Library/*|/usr/lib/*|@loader_path/*|@executable_path/*) ;;
            *) echo "External dependency in $file: $lib"; exit 1 ;;
        esac
    done < <(awk '/^\t/ {print $1}' "$work/links")
    if LC_ALL=C grep -aqF "$PWD/" "$file"; then
        echo "Local build path embedded in ${file#"$app"/}"; exit 1
    fi
done < <(find "$contents" -type f \( -perm -111 -o -name '*.dylib' \) -print0)
codesign --force --deep --timestamp=none --sign - "$app"
codesign --verify --deep --strict "$app"
smoke() {
    env -i HOME="$work" PATH=/usr/bin:/bin QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software \
        HOSMIRROR_CONFIG="$work/smoke.ini" "$1/Contents/MacOS/HosMirror" --smoke
}
smoke "$app"
ln -s /Applications "$stage/Applications"
name="HosMirror-$version-macos-universal.dmg"
hdiutil create -quiet -ov -volname HosMirror -format UDZO -fs HFS+ -srcfolder "$stage" "$PWD/dist/$name"
hdiutil verify -quiet "$PWD/dist/$name"
mkdir "$work/mounted"
hdiutil attach -quiet -readonly -nobrowse -mountpoint "$work/mounted" "$PWD/dist/$name"
trap 'hdiutil detach -quiet "$work/mounted"' EXIT
test "$(readlink "$work/mounted/Applications")" = /Applications
codesign --verify --deep --strict "$work/mounted/HosMirror.app"
smoke "$work/mounted/HosMirror.app"
hdiutil detach -quiet "$work/mounted"
trap - EXIT
(cd dist && shasum -a 256 "$name" > "$name.sha256" && shasum -a 256 -c "$name.sha256")
echo "$PWD/dist/$name"
