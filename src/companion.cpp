#include "companion.h"
#include "device.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThread>

namespace hos {
namespace {
constexpr auto wheelHash = "810b2d33bb86a6fe91c5f24fe9bc33cc3937e3af84ce1d760e3257bb648f9c06";
constexpr auto videoHash = "98bbc964fef1c4d17b446ec717102b855d09224b23fc1872bf70e1f928d010dd";
constexpr auto agentHash = "5dfbaca7e274a85bece8f225148ceb759b94d7319b956b9a7ea40d37944e4a9b";
constexpr auto agentCommand = "uitest start-daemon singleness";
constexpr auto videoCommand = "uitest start-daemon singleness --extension-name libscreen_casting.z.so "
    "-m 0 -screenId 0 -scale 1 -frameRate 60 -bitRate 12582912 -p 5000 -iFrameInterval 1 -repeatInterval 16";

bool matches(const QString &path, const char *expected) {
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return file.open(QIODevice::ReadOnly) && file.size() <= 8*1024*1024 &&
           hash.addData(&file) && hash.result().toHex() == expected;
}
}

QString findHdc() {
    QStringList candidates{qEnvironmentVariable("HOSMIRROR_HDC")};
    for (const auto &sdk : {qEnvironmentVariable("DEVECO_CLI_CLT_PATH"),
                            qEnvironmentVariable("HARMONY_CLI_26"),
                            QDir::homePath() + "/harmony-cli-26/command-line-tools",
                            QString("/Applications/DevEco-Studio.app/Contents")}) {
        if (!sdk.isEmpty()) candidates << sdk + "/sdk/default/openharmony/toolchains/hdc";
    }
    for (const auto &path : candidates)
        if (QFileInfo(path).isFile() && QFileInfo(path).isExecutable()) return path;
    return QStandardPaths::findExecutable("hdc");
}

QString componentDir() {
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) +
           "/Components/26.0.0.500";
}

QString componentFile(bool video) {
    return componentDir() + (video ? "/libscreen_casting.z.so" : "/agent.so");
}

bool componentsReady() {
    return matches(componentFile(false), agentHash) && matches(componentFile(true), videoHash);
}

void importComponents(const QString &wheel) {
    if (!matches(wheel, wheelHash)) throw QString("组件包校验失败，请选择原版 xdevice-devicetest 26.0.0.500。");
    if (!QDir().mkpath(componentDir())) throw QString("无法创建本机组件目录。");
    for (bool video : {false, true}) {
        const QString member = video
            ? "devicetest/res/recorder/libscrcpy_server_unix_6.6-20260418.z.so"
            : "devicetest/res/prototype/native/uitest_agent_v1.2.3.so";
        QProcess unpack;
        unpack.start("/usr/bin/unzip", {"-p", QFileInfo(wheel).absoluteFilePath(), member});
        if (!unpack.waitForFinished(5000) || unpack.exitStatus() != QProcess::NormalExit || unpack.exitCode())
            throw QString("读取官方组件包失败。");
        const auto bytes = unpack.readAllStandardOutput();
        if (QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() != (video ? videoHash : agentHash))
            throw QString("设备组件校验失败。");
        QSaveFile file(componentFile(video));
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
            throw QString("无法保存设备组件。");
    }
}

QHash<QString,QString> Device::services() {
    const auto ps = run({"shell", "ps -ef | grep '[u]itest start-daemon' | grep -v 'sh -c' || true"});
    const QRegularExpression pattern(R"(^shell\s+([1-9]\d*)\s+.*\s(?:/system/bin/)?(uitest start-daemon .+)$)");
    QHash<QString,QString> result;
    for (const auto &line : ps.split('\n')) {
        auto match = pattern.match(line.trimmed());
        if (match.hasMatch()) result.insert(match.captured(1), match.captured(2));
    }
    return result;
}

void Device::stopServices() {
    if (owned.isEmpty() || targetArgs.isEmpty() || targetArgs.last() != ownerSerial) return;
    const auto current = services();
    // Never terminate an unrelated test session, even if the OS reused its PID.
    for (const auto &pid : owned.keys()) {
        if (current.value(pid) == owned.value(pid))
            run({"shell", "kill -9 " + pid});
        owned.remove(pid);
    }
}

void Device::startService(const QString &command, const QString &endpoint) {
    const auto before = services();
    run({"shell", "/system/bin/" + command});
    for (int attempt = 0; attempt < 8; ++attempt) {
        QThread::msleep(250);
        auto current = services();
        auto pid = current.key(command);
        if (pid.isEmpty() || before.contains(pid)) continue;
        owned.insert(pid, command);
        if (run({"shell", "cat /proc/net/unix | grep -w " + endpoint + " || true"}).contains(endpoint)) return;
    }
    throw QString("手机未能启动%1服务，请检查系统版本和 USB 调试。")
        .arg(command == agentCommand ? "控制" : "视频");
}

void Device::prepareManaged() {
    if (!componentsReady()) throw QString("请先准备投屏组件。");
    stopServices();
    if (!run({"shell", "pidof uitest || true"}).isEmpty())
        throw QString("手机上有其他 UiTest 会话。请关闭其他投屏或测试工具后重试。");
    if (!owned.isEmpty()) throw QString("请先重新连接上次的手机，结束投屏会话。");
    ownerSerial = targetArgs.last();
    QList<bool> missing;
    for (bool video : {false, true}) {
        auto src = componentFile(video);
        auto dest = "/data/local/tmp/" + QFileInfo(src).fileName();
        const auto sha = run({"shell", "if [ -e " + dest + " ]; then sha256sum " + dest + "; else echo missing; fi"});
        if (sha == "missing") missing << video;
        else if (!sha.startsWith(video ? videoHash : agentHash))
            throw QString("手机已有另一版本的 %1，已保留原文件。").arg(QFileInfo(src).fileName());
    }
    if (retries && !missing.isEmpty()) throw QString("组件已失效，请手动重连。");
    for (bool video : missing) {
        const auto src = componentFile(video);
        const auto dest = "/data/local/tmp/" + QFileInfo(src).fileName();
        run({"file", "send", src, dest});
        if (!run({"shell", "sha256sum " + dest}).startsWith(video ? videoHash : agentHash))
            throw QString("传输后的组件校验失败。");
    }
    run({"shell", "power-shell wakeup"});
    startService(agentCommand, "uitest_socket");
    startService(videoCommand, "scrcpy_grpc_socket");
    opt.grpc = forward("localabstract:scrcpy_grpc_socket");
    opt.control = forward("localabstract:uitest_socket");
}
}
