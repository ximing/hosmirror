# HosMirror

Windows 与 macOS 上的 HarmonyOS 7+ 手机投屏与反控原型。目标是 USB 授权后直接操作手机。当前是开发版，尚未完成真机验收和应用打包。

## 构建

使用 C++20、CMake 3.22+、Qt 6.8.3（Quick、WebSockets）和 FFmpeg（avcodec、avutil、swscale）。无需 Java。Qt 与 FFmpeg 的架构须与目标机器一致。

macOS 示例（Qt 在线安装器和 Homebrew）

```sh
brew install cmake ffmpeg
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$HOME/Qt/6.8.3/macos;$(brew --prefix ffmpeg)"
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/hosmirror
```

Windows x64 示例（VS 2022、Qt MSVC 2022、vcpkg，PowerShell）

```powershell
$qt = 'C:\Qt\6.8.3\msvc2022_64'
$env:Path = "$qt\bin;$env:Path"
cmake -S . -B build -A x64 "-DCMAKE_PREFIX_PATH=$qt" "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
.\build\Release\hosmirror.exe
```

## 连接方式

- **默认连接**。打开 USB 调试并在手机上信任本机。将 hdc 放进 PATH 或传入 `--hdc <路径>`。程序寻找已运行的兼容投屏服务，通过 HDC 创建临时转发。多设备时用 `--serial <设备号>`。默认不上传文件。
- **显式部署**。仅在自有测试设备上使用可信且获准使用的匹配组件。运行 `hosmirror --server <视频扩展.so> --agent <输入代理.so>`。会写入手机的 `/data/local/tmp/libscreen_casting.z.so` 与 `/data/local/tmp/agent.so` 并启动 uitest。遇到其他会话或不同文件时停止。退出时尝试清理本应用创建的端口转发，设备端文件和服务保留。已有服务时请直接使用默认连接。关闭其他投屏工具，避免争用 uitest。
- **已有本地端口**。例如 `hosmirror --ws 15100 --grpc 15101 --control 15102`。只连 127.0.0.1，无需 HDC。视频端口至少给一个，省略控制端口即可只看画面。不要把未认证的调试服务暴露到外网。

目前仓库不携带 HDC、华为 JAR 或设备端 SO，普通裸机仅开启 USB 调试还不能直接投屏。分发前需核实各二进制的来源、版本和再分发许可。

## 实现与边界

- 一个设备会话。WebSocket 优先，首帧超时或握手失败后尝试 gRPC（Qt HTTP/2 直连，未压缩的 onStart 响应）。按实际画面判定连接成功。曾出画后失联会尝试恢复，可手动重连。
- 两种协议共享同一个 FFmpeg H.264 解码器实现。优先尝试 VideoToolbox 或 D3D11VA，设置 `HOSMIRROR_SOFTWARE=1` 可强制软解。当前硬解后回读到内存，QML 只展示最新帧。尚未实现 GPU 纹理直通。
- 鼠标左键映射到视频像素坐标，按下、拖动、释放走 UiTest RPC。点击输入框后可发送可打印字符和输入法提交文本。要求设备接受 Driver.create 和 Driver.inputText。仅按 1:1 采集设计，折叠、旋转、系统快捷键和多点手势尚需适配。
- 测试用本地 WebSocket 和 HTTP/2 服务验证拆包、异常长度、首帧、协议切换、真实 H.264 解码、触摸与中文文本消息。窗口测试使用离屏渲染，不需要连接手机。
- 真机验收应覆盖 Windows 和 Mac 的 USB 首连、转屏、静止画面首帧、拔插重连、长时间运行和输入延迟。记录机型、构建号、实际使用的传输协议及解码器。未验证前不承诺特定帧率或延迟。

协议参考 [hscrcpy](https://gitcode.com/pengxiaochuan/hscrcpy)、[hdckit UiDriver](https://github.com/liriliri/hdckit/blob/master/src/hdc/UiDriver.ts) 及 [HOScrcpy](https://gitcode.com/OpenHarmonyToolkitsPlaza/HOScrcpy)。这些设备端协议可能随系统版本变化。
