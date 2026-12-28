#!/bin/bash
# Build both slices from the same source. No Homebrew libraries or host CPU flags.
set -euo pipefail
cd "$(dirname "$0")/.."
version=8.1.4
sha=8155bdaf6640bfcec206d543a152832d1737a225eb64edf7d9e4f912f0f04bac
work="$PWD/build-mac/deps"
dest="$work/ffmpeg"
archive="ffmpeg-$version.tar.xz"
mkdir -p "$work" "$dest/lib"
cd "$work"
if ! test -f "$archive"; then
    curl --proto '=https' --retry 3 -fLsS "https://ffmpeg.org/releases/$archive" -o "$archive.part"
    mv "$archive.part" "$archive"
fi
echo "$sha  $archive" | shasum -a 256 -c -
if ! test -d "ffmpeg-$version"; then tar -xf "$archive"; fi
src="$work/ffmpeg-$version"
export MACOSX_DEPLOYMENT_TARGET=13.0
for arch in arm64 x86_64; do
    prefix="$work/$arch"
    mkdir -p "$work/obj-$arch"
    (
        cd "$work/obj-$arch"
        flags="-arch $arch -mmacosx-version-min=13.0"
        CFLAGS="-ffile-prefix-map=$work=." "$src/configure" --prefix=/usr --install-name-dir=@rpath \
            --cc=clang --arch="$arch" --target-os=darwin --enable-cross-compile \
            --extra-cflags="$flags" --extra-ldflags="$flags" \
            --disable-autodetect --disable-everything --disable-static --enable-shared \
            --disable-debug --disable-doc --disable-programs --disable-network --disable-x86asm \
            --disable-avfilter --disable-avformat --disable-avdevice --disable-swresample \
            --enable-avcodec --enable-avutil --enable-swscale --enable-decoder=h264 \
            --enable-parser=h264 --enable-videotoolbox --enable-hwaccel=h264_videotoolbox
        make -j "${JOBS:-4}" DESTDIR="$prefix" install
    )
done
cp -R arm64/usr/include "$dest/"
for name in avcodec avutil swscale; do
    lib="$(basename "$(readlink "arm64/usr/lib/lib$name.dylib")")"
    lipo -create "arm64/usr/lib/$lib" "x86_64/usr/lib/$lib" -output "$dest/lib/$lib"
    # The linker uses a major-version install name.
    soname=$(otool -arch arm64 -D "$dest/lib/$lib" | tail -1)
    if [[ "$soname" != @rpath/* ]]; then echo "Unexpected install name $soname" >&2; exit 1; fi
    if [[ "$lib" != "${soname##*/}" ]]; then ln -sfn "$lib" "$dest/lib/${soname##*/}"; fi
    ln -sfn "$lib" "$dest/lib/lib$name.dylib"
done
cp "$src/COPYING.LGPLv2.1" "$src/COPYING.LGPLv3" "$src/COPYING.GPLv3" "$dest/"
echo "Universal FFmpeg $version ready in $dest"
