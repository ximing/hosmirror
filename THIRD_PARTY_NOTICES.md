# Third-party components for the macOS build

HosMirror dynamically links the following libraries. Their respective copyright holders retain all rights in their work. You may replace the shared libraries and debug modifications to them under the applicable licenses. If the app is changed, you can sign your local copy again with an ad hoc signature.

## Qt 6.8.3

Copyright The Qt Company Ltd. and other contributors. The official Qt macOS binaries are used under the GNU Lesser General Public License version 3. The corresponding license texts are in `Contents/Resources/licenses/COPYING.LGPLv3` and `COPYING.GPLv3`. See the [Qt component notices](https://doc.qt.io/qt-6.8/licenses-used-in-qt.html) and [Qt 6.8.3 source tree](https://download.qt.io/archive/qt/6.8/6.8.3/submodules/).

- [qtbase](https://download.qt.io/archive/qt/6.8/6.8.3/submodules/qtbase-everywhere-src-6.8.3.tar.xz) supplies Core, Network, DBus, Gui, Widgets, OpenGL and platform plugins.
- [qtdeclarative](https://download.qt.io/archive/qt/6.8/6.8.3/submodules/qtdeclarative-everywhere-src-6.8.3.tar.xz) supplies QML and Quick.
- [qtwebsockets](https://download.qt.io/archive/qt/6.8/6.8.3/submodules/qtwebsockets-everywhere-src-6.8.3.tar.xz) supplies WebSockets.

## FFmpeg 8.1.4

This software uses libraries from the [FFmpeg project](https://ffmpeg.org/) under the GNU Lesser General Public License version 2.1 or later. Copyright the FFmpeg developers. The license is in `Contents/Resources/licenses/COPYING.LGPLv2.1`.

HosMirror links unmodified shared builds of libavcodec, libavutil and libswscale. Download the [corresponding source](https://ffmpeg.org/releases/ffmpeg-8.1.4.tar.xz) or the matching archive attached to the GitHub release. The checksum, configure flags and build steps are in [scripts/ffmpeg-macos.sh](https://github.com/ximing/hosmirror/blob/main/scripts/ffmpeg-macos.sh). The build does not enable GPL or nonfree components.

## Device tools

HDC and the Huawei xdevice-devicetest package are supplied separately under their providers’ terms. The disk image includes neither tool. HarmonyOS and DevEco are trademarks of their respective owners. This is an independent project.
