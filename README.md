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

## 画面、按键与剪贴板

窗口底部有保存目录和五个按钮：截图、录像、剪贴板、按键、重连。保存目录填写本机路径，写入文件时会创建缺失的目录。快捷键和保存目录记在配置里；剪贴板开关不记。未设置 `HOSMIRROR_CONFIG` 时，配置文件是应用配置目录下的 `hosmirror.ini`。

- **截图**把当前镜像帧存成 PNG。还没有画面时给出说明，不写空文件。
- **录像**把正在投屏的 H.264 封成可分段播放的 MP4，不重新编码，也不额外依赖 libavformat。从下一张关键帧开始写。再按一次按钮停止。连接中途断开时会收尾已经写下的片段；一段画面都没有则删掉文件并说明失败。磁盘写失败只停止录像，镜像继续。时间按本机收到数据的间隔估算，协议里没有画面时间戳。
- **按键**覆盖返回、主页、最近任务、电源、音量加、音量减、回车和退格。画面或按键层有焦点时，快捷键才会发出。正在编辑保存目录时不触发。点「修改」后按下新组合，Esc 取消；和其他动作冲突时拒绝修改，并指出对方的名称。可以恢复默认。默认组合用 Ctrl；在 macOS 上这是 Control，不是 Command。返回走 `Driver.pressBack`，其余走 `Driver.triggerKey`。最近任务的键值是 2210，手机拒绝时界面写明拒绝。两秒内没有响应只说明无法确认，不写成已经生效。
- **剪贴板**分两条路，Windows 与 macOS 相同。控制协议没有剪贴板读写，`Driver.inputText` 也只是焦点输入。HarmonyOS 7.0 及以上的系统自带 `hdc shell testhelper get-pastedata`、`set-pastedata` 和 `clear-pastedata`，在本应用已经建立的 USB 调试会话上读写手机纯文本，不需要另装应用，也不需要剪贴板权限。只有这时底部「剪贴板」面板才显示双向开关。开关默认关闭，不写入配置，断开 hdc 会话后关闭。开启时先把两边现有内容当作起点，不互相覆盖，之后的变更才传递；本机刚写入的内容不会再送回去。本机单次最多 30000 字。官方设备上限是 128 MB，Windows 创建进程时命令行大约只有 32767 个字符。没有 hdc 会话时（包括 WebSocket 或 gRPC 回环）不显示这个开关。无论哪种连接，都可以点「输入到焦点」：先让手机输入框获得焦点，再把本机纯文本交给 `Driver.inputText`。这不会写入手机剪贴板。空文本、超过 4096 字或控制通道未连接时不会发送。状态栏和日志不写剪贴板正文。
- **仅投屏**表示有画面、没有控制通道。此时截图和录像可用，按键和「输入到焦点」不会发送。若 USB 的 hdc 会话还在，剪贴板同步仍可用。

两端共用同一套快捷键文本、同一套封装和同一个软解回退。录像不使用硬件编码器。折叠、旋转和多点触控仍不支持，采集按 1:1 画面设计。

真机验收本次没有执行。建议在 Windows 和 Mac 上分别确认：USB 首次连接后剪贴板面板出现开关，且默认关闭；回环或未连接时不出现开关，说明和「输入到焦点」仍在；打开同步后，两边原有文本都还在，随后电脑复制的纯文本能出现在手机剪贴板，手机复制的纯文本能出现在电脑剪贴板；空文本会清空另一侧；含空格、引号和中文的文本在手机上没有多出一层引号；超过 30000 字不会发送；拔线或断开后开关消失且同步停止，配置里没有剪贴板开关。镜像有焦点、手机输入框没有焦点时试返回、主页和音量。手机输入框有焦点后使用「输入到焦点」，并确认这只是焦点输入，手机剪贴板没有因此被写入。截图 PNG 能打开；正常停止和拔线各留下可播放的 mp4；保存目录、快捷键冲突和恢复默认在下次启动仍在；日志里没有剪贴板正文。记录机型、构建号、传输方式和解码器。不承诺帧率或延迟。

后续真机前提：手机为 HarmonyOS 7.0.0 及以上，USB 调试就是本应用正在使用的那条 hdc，不另装 HAP，也不授予 `ohos.permission.READ_PASTEBOARD`。依据是华为公开的 [Testhelper 指南](https://developer.huawei.com/consumer/en/doc/HarmonyOS-Guides/testhelper-guidelines)：HarmonyOS 7.0.0 及以上自带该工具；`hdc shell testhelper get-pastedata` 的示例输出是 `Pasteboard text: hello world`；`set-pastedata <text>` 成功时输出 `Pasteboard text set successfully.`，文本上限 128 MB；`clear-pastedata` 成功时输出 `Pasteboard text cleared successfully.`。不支持或服务不可用时，输出以 `Error:` 开头。UiTest 的 `Driver.inputText`（含 API 20 的 paste 模式）和 `uitest uiInput keyEvent 2072 2038` 都只作用于焦点控件，不读写系统剪贴板。`@ohos.pasteboard` 与跨设备剪贴板需要设备端应用和受限权限，跨设备剪贴板还要求对端也是鸿蒙，不能当作这台 Windows 或 macOS 主机的通道。空剪贴板时 `get-pastedata` 的原文，以及单引号参数是否被手机原样保存，都还没有在真机上核对。

## 实现与边界

- 一个设备会话。WebSocket 优先，首帧超时或握手失败后尝试 gRPC（Qt HTTP/2 直连，未压缩的 onStart 响应）。按实际画面判定连接成功。曾出画后失联会尝试恢复，可手动重连。
- 两种协议共享同一个 FFmpeg H.264 解码器实现。优先尝试 VideoToolbox 或 D3D11VA，设置 `HOSMIRROR_SOFTWARE=1` 可强制软解。当前硬解后回读到内存，QML 只展示最新帧。尚未实现 GPU 纹理直通。录像只复用这条已解码前的码流。
- 鼠标左键映射到视频像素坐标，按下、拖动、释放走 UiTest RPC。点击输入框后可发送可打印字符和输入法提交文本。要求设备接受 Driver.create 和 Driver.inputText。按键请求沿同一条 `callHypiumApi` 通道发送。
- 测试用本地 WebSocket 和 HTTP/2 服务验证拆包、异常长度、首帧、协议切换、真实 H.264 解码、触摸与中文文本消息，并用同一段合成画面验证截图、分片 MP4 往返解码和快捷键冲突。剪贴板测试使用本地假 hdc 脚本核对 `testhelper` 参数、官方成功/失败原文和防回环；没有 hdc 会话时界面不显示同步开关。窗口测试使用离屏渲染，不连接手机，也不读取系统剪贴板来打开同步。
- 真机验收应覆盖 Windows 和 Mac 的 USB 首连、转屏、静止画面首帧、拔插重连、长时间运行、输入延迟，以及上一节的截图、录像、快捷键和剪贴板往返。记录机型、构建号、实际使用的传输协议及解码器。未验证前不承诺特定帧率或延迟。

协议参考 [hscrcpy](https://gitcode.com/pengxiaochuan/hscrcpy)、[hdckit UiDriver](https://github.com/liriliri/hdckit/blob/master/src/hdc/UiDriver.ts) 及 [HOScrcpy](https://gitcode.com/OpenHarmonyToolkitsPlaza/HOScrcpy)。这些设备端协议可能随系统版本变化。
