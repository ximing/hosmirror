<p align="center">
  <img width="128" height="128" src="assets/HosMirror.png" alt="HosMirror 彩色折带图标">
</p>
<h1 align="center">HosMirror</h1>
<p align="center">用 USB 把鸿蒙手机投到 Mac，在电脑上点击、滑动、输入和录屏。</p>
<p align="center">
  <a href="https://github.com/ximing/hosmirror/releases/latest"><strong>下载 macOS 安装包</strong></a> ·
  <a href="https://ximing.ren/works/hosmirror/">离线界面演示</a> ·
  <a href="#第一次连接">第一次连接</a> ·
  <a href="#常见问题">常见问题</a> ·
  <a href="#从源码构建">从源码构建</a>
</p>
<p align="center">
  <a href="https://github.com/ximing/hosmirror/actions/workflows/build.yml"><img src="https://github.com/ximing/hosmirror/actions/workflows/build.yml/badge.svg?branch=main" alt="构建状态"></a>
  <img src="https://img.shields.io/badge/macOS-13%2B-263444" alt="macOS 13 或以上">
  <img src="https://img.shields.io/badge/HarmonyOS-7%2B-245bd9" alt="HarmonyOS 7 或以上">
</p>

还没接手机时，可以先看演示里的快捷键和工具栏。实际投屏需要 macOS 13 或更高版本、HarmonyOS 7 或更高版本的手机，以及一根支持数据传输的 USB 线。

HosMirror 是独立开发的桌面应用，首发支持 **macOS 13 及以上**，同一份 DMG 包含 Apple 芯片和 Intel 两种架构。应用使用本地 USB 调试连接，无需登录。首次使用要准备华为的 **hdc** 和 **投屏组件**，两者均不随安装包分发。

## 安装

1. 在 [Releases](https://github.com/ximing/hosmirror/releases/latest) 下载文件名以 `macos-universal.dmg` 结尾的安装包。还可以下载同名的 `.sha256` 文件，在下载目录运行 `shasum -a 256 -c HosMirror-*.dmg.sha256` 核对完整性。
2. 打开 DMG，把 **HosMirror** 拖到 **Applications（应用程序）**，推出磁盘映像。
3. 打开「应用程序」中的 HosMirror。当前版本使用 ad hoc 签名，尚未经过 Apple Developer ID 签名和公证。如果 macOS 拦截了启动，请先确认下载来源、校验结果与本机管理策略，再参阅 [Apple 关于打开应用的说明](https://support.apple.com/zh-cn/102445)。

## 第一次连接

1. **准备 hdc。** 从[华为开发者下载页](https://developer.huawei.com/consumer/cn/download/)安装 DevEco Studio 或 Command Line Tools。HosMirror 会查找常见 SDK 目录和 `PATH`。找不到时，点击「选择 hdc」，定位到 SDK 下的 `sdk/default/openharmony/toolchains/hdc`。也可以在「设备」菜单里更换路径。
2. **连接手机。** 在自己的 HarmonyOS 7 或更新版本手机上开启开发者选项和 USB 调试，使用支持数据传输的 USB 线连接 Mac。解锁并在手机上允许这台电脑调试。初次使用建议只连接一台手机，关闭其他正在使用 UiTest 的工具。
3. **准备投屏组件。** 阅读[华为 Hypium 使用说明](https://developer.huawei.com/consumer/cn/doc/doccenter-testing/hypium-python-guidelines/)，确认可以使用相应组件后点「下载并连接」。也可以自行下载[华为云镜像上的原版 xdevice-devicetest 26.0.0.500](https://mirrors.huaweicloud.com/repository/pypi/xdevice-devicetest/26.0.0.500/xdevice_devicetest-26.0.0.500-py3-none-any.whl)，选择「从本地导入 .whl」。应用校验安装包和两个组件的 SHA-256，只提取所需文件，无需安装 Python、Java 或手机端 APK。
4. **开始操作。** 出现「已连接」就能用鼠标点击、按住拖动。若显示「仅投屏」，请看下方排查步骤。以后打开应用会使用本机保存的工具路径和已校验组件。

## 画面和操作

| 目的 | 操作 |
| --- | --- |
| 看清小字 | 默认按屏幕实际像素匹配手机画面。按 **⌘1** 恢复原始大小，超出桌面时自动适配 |
| 手机导航 | 点击工具栏「返回」「主页」，或用 **⌘⌥←**、**⌘⌥H** |
| 输入文字 | 点击手机输入框，直接打字，或在「剪贴板」中点「输入到焦点」 |
| 截图 | 点「截图」或按 **⌘S**，保存原始视频尺寸的 PNG |
| 录像 | 点「录像」开始，再按「停止」。从下一张关键帧起写入无声 MP4 |
| 修改保存位置 | 「保存 → 选择保存文件夹」，默认在 `~/Movies/HosMirror` |
| 修改快捷键 | 点「按键」再选「修改」。支持返回、主页、最近任务、电源、音量、回车和退格，Esc 取消 |
| 重连 | 点「重连」或按 **⌘R** |

画面用 H.264 传输，优先使用 VideoToolbox 解码。从 v0.2.1 起，手机端按 1,000 毫秒设置关键帧间隔，连续画面可以复用上一帧的细节。开始录像时应用会请求新的关键帧。原始尺寸直接显示硬件解码帧。缩小窗口时，在可用的 GPU 上用 Lanczos 缩放并轻微锐化亮度，保留文字笔画。窗口显示只保留最新待显示帧，录像独立保存收到的视频流。实际帧率受手机、系统版本、画面变化和 USB 链路影响。

## 数据和设备边界

- 视频和控制通过本机 HDC 转发。应用没有账号、遥测或云端投屏服务。只有主动下载组件时才向华为云镜像请求文件，离线可手动导入。不要把调试端口暴露到公网。
- 应用在本机用户数据目录保存校验后的投屏组件。首次连接会把缺失的 `agent.so` 和 `libscreen_casting.z.so` 发到手机的 `/data/local/tmp/`。遇到同名但内容不同的文件、其他正在运行的 UiTest 会话时会停止。正常退出会尝试移除本次创建的转发和服务，两个文件保留以便复用。
- 截图与录像只在手动触发时写入本机。快捷键和保存目录保存在应用配置目录的 `hosmirror.ini`。停止投屏后可按需关闭手机 USB 调试。
- 双向剪贴板同步默认关闭，仅本次 HDC 会话有效。启用后用 `hdc shell testhelper` 同步后续纯文本变化，单次最多 30,000 字符。处理密码等敏感内容前请关闭同步。「输入到焦点」只发送一次文本，限 4,096 字符，不改写手机剪贴板。

## 常见问题

| 现象 | 处理方式 |
| --- | --- |
| 找不到手机 | 检查数据线、解锁和授权。在终端运行 `hdc list targets` 确认连接 |
| 多台设备 | 暂时断开其他设备，或用 `/Applications/HosMirror.app/Contents/MacOS/HosMirror --serial <设备号>` |
| 组件校验失败 | 重新获取上述固定版本的原始 wheel。修改过、重打包或其他版本的文件会被拒绝 |
| 已有 UiTest 会话或同名组件 | 先退出其他投屏或自动化工具，检查原工具的清理方式。请勿直接删除来源不明的文件 |
| 仅投屏、黑屏或首帧超时 | 解锁并让手机停留在普通系统页面，确认没有其他测试工具，再按 ⌘R。部分系统版本或受保护内容可能不支持投屏 |
| 小字偏糊 | 先更新到 v0.2.1 或更高版本，退出旧版并重新连接，再按 ⌘1，收起按键或剪贴板面板。屏幕物理像素不足时可换用更大显示器，或用原始尺寸截图查看细节 |

已在 Apple 芯片 Mac 与 HarmonyOS 7.0 真机上验证 USB 投屏和基础反控。Intel 切片经过构建检查，尚未在 Intel 设备上完成真机验证。不同机型、折叠屏切换、长时间连接及后续系统版本仍需更多测试。

## 从源码构建

需要 Xcode 命令行工具、CMake 3.22+、Ninja 和 Qt 6.8.3 通用版，包含 Qt Quick、Widgets、WebSockets 和 Shader Tools。

```sh
git clone https://github.com/ximing/hosmirror.git
cd hosmirror
export QT_ROOT_DIR="$HOME/Qt/6.8.3/macos"
bash scripts/package-macos.sh
```

脚本校验 FFmpeg 8.1.4 源码、构建两种架构的动态库，运行引擎和窗口测试，部署 Qt，检查依赖和架构，签名并挂载 DMG 再做一次离屏启动测试。产物在 `dist/` 中。测试无需连接手机。第三方组件说明及对应源码见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

[GitHub Actions](.github/workflows/build.yml) 在推送到 `main`、提交拉取请求和手动运行时提供 `HosMirror-macOS-universal` 构建产物。推送与 CMake 版本一致的 `vX.Y.Z` 标签会在通过校验后创建 GitHub Release，附上 DMG、SHA-256 和 FFmpeg 对应源码。Windows 保留源码兼容性检查，当前只分发 macOS 安装包。

<details>
<summary>开发与排障选项</summary>

- 使用 `--hdc <文件>` 或 `HOSMIRROR_HDC` 指定 hdc。已在界面选择的有效路径优先于环境变量。设置 `HOSMIRROR_CONFIG` 可指定单独的配置文件。
- `--import-components <wheel>` 校验并导入官方组件后退出。`--attach` 尝试附加到兼容的现有服务。旧版 `--server <视频扩展> --agent <输入代理>` 仅供已有兼容组件的开发者使用。
- `--ws <端口>` 或 `--grpc <端口>` 连接本机的现有视频转发，`--control <端口>` 可指定兼容的带帧头控制协议。该模式无 HDC 剪贴板同步。
- `HOSMIRROR_DIAGNOSTICS=1` 输出连接状态、帧数和分辨率。排查图形问题时可用 `HOSMIRROR_CPU_RENDER=1` 或 `HOSMIRROR_SOFTWARE=1` 分别测试软件显示和解码。公开日志前请移除设备号、本机路径及其他个人信息。
- 设备协议参考 [hscrcpy](https://gitcode.com/pengxiaochuan/hscrcpy)、[hdckit UiDriver](https://github.com/liriliri/hdckit/blob/master/src/hdc/UiDriver.ts) 和 [HOScrcpy](https://gitcode.com/OpenHarmonyToolkitsPlaza/HOScrcpy)。

</details>
