#include "device.h"
#include <QFileInfo>
#include <QJsonDocument>
#include <QtEndian>
#include <QCryptographicHash>
#include <QFile>
#include <QNetworkProxy>
#include <QProcess>
#include <QRegularExpression>
#include <QTcpServer>
#include <QThread>
#include <QTimer>

namespace hos {
QString Device::run(QStringList args) {
    QProcess hdc;
    hdc.setProcessChannelMode(QProcess::MergedChannels);
    hdc.start(opt.hdc, targetArgs + args);
    if (!hdc.waitForStarted(2000) || !hdc.waitForFinished(5000)) {
        hdc.kill();
        hdc.waitForFinished(1000);
        throw QString("无法运行 hdc 或命令超时");
    }
    auto msg = QString::fromUtf8(hdc.readAll()).trimmed();
    if (hdc.exitStatus() != QProcess::NormalExit || hdc.exitCode() ||
        msg.contains("[Fail]", Qt::CaseInsensitive) || msg.contains("[Error]", Qt::CaseInsensitive))
        throw QString("HDC %1 失败 %2").arg(args.first(), msg.left(150));
    return msg;
}

quint16 Device::forward(QString target) {
    QTcpServer probe;
    if (!probe.listen(QHostAddress::LocalHost)) throw QString("无法分配本地端口");
    const auto port = probe.serverPort();
    probe.close();
    QString local = QString("tcp:%1").arg(port);
    run({"fport", local, target});
    rules.push_back({"fport", "rm", local, target});
    return port;
}

void Device::prepare() {
    if (opt.ws || opt.grpc) return;
    if (opt.hdc.isEmpty()) throw QString("未找到 hdc，请配置 HarmonyOS SDK 工具路径");
    auto targets = run({"list", "targets"}).split(QRegularExpression("[\r\n]+"), Qt::SkipEmptyParts);
    targets.removeAll("[Empty]");
    if (targets.empty()) throw QString("请连接手机并允许 USB 调试");
    if (opt.serial.isEmpty() && targets.size() > 1) throw QString("检测到多台设备，请用 --serial 指定");
    const QString sn = opt.serial.isEmpty() ? targets.first() : opt.serial;
    if (!targets.contains(sn)) throw QString("指定设备未连接");
    original.serial = sn;
    targetArgs = {"-t", sn};
    auto version = run({"shell", "param get const.product.software.version"});
    auto match = QRegularExpression(R"((?:^|\D)(\d+)\.\d+\.\d+\.)").match(version);
    if (!match.hasMatch() || match.captured(1).toInt() < 7)
        throw QString("无法确认设备为 HarmonyOS 7+  %1").arg(version.left(50));

    // Only deploy explicitly supplied files. Never displace another test session.
    if (!opt.server.isEmpty()) {
        if (!QFileInfo(opt.server).isFile() || !QFileInfo(opt.agent).isFile())
            throw QString("找不到指定的设备端组件");
        const auto busy = run({"shell", "pidof uitest || true"});
        if (!busy.isEmpty()) throw QString("已有 uitest 会话，请关闭其他调试工具或使用连接模式");
        QStringList upload;
        for (auto [source, name] : {std::pair{opt.server, QString("libscreen_casting.z.so")},
                                   std::pair{opt.agent, QString("agent.so")}}) {
            const auto dest = "/data/local/tmp/" + name;
            auto hash = run({"shell", "if [ -e " + dest + " ]; then sha256sum " + dest + "; fi"});
            if (hash.isEmpty()) {
                upload << source << dest;
                continue;
            }
            QFile file(source);
            QCryptographicHash sha(QCryptographicHash::Sha256);
            if (!file.open(QIODevice::ReadOnly) || !sha.addData(&file) ||
                !hash.startsWith(QString::fromLatin1(sha.result().toHex())))
                throw QString("已有不同的设备组件 %1，取消写入").arg(name);
        }
        for (int i = 0; i < upload.size(); i += 2)
            run({"file", "send", upload[i], upload[i+1]});
        run({"shell", "uitest start-daemon singleness --extension-name libscreen_casting.z.so "
             "-scale 1 -frameRate 60 -bitRate 12582912 -p 5000 -screenId 0 -encodeType 0 "
             "-iFrameInterval 1 -repeatInterval 16 >/dev/null 2>&1 </dev/null &"});
        QThread::msleep(800);
    }
    opt.ws = forward("tcp:5000");
    try { opt.control = forward("tcp:8012"); }
    catch (const QString &error) { qWarning().noquote() << error; }
}

void Device::start() {
    ++generation;
    original = opt;
    status("正在连接");
    try { prepare(); }
    catch (const QString &error) { stop(); recover(error); return; }
    if (opt.control) {
        socket = new QTcpSocket(this);
        socket->setProxy(QNetworkProxy::NoProxy);
        connect(socket, &QTcpSocket::connected, this, [this] {
            handshake = ++nextId;
            socket->write(driverCall(handshake));
            if (active) status("已连接");
        });
        connect(socket, &QTcpSocket::disconnected, this, [this] {
            driver.clear();
            if (active) status("仅投屏");
        });
        connect(socket, &QTcpSocket::readyRead, this, &Device::readControl);
        socket->connectToHost(QHostAddress::LocalHost, opt.control);
    }
    begin(opt.ws ? Transport::WebSocket : Transport::Grpc);
}

void Device::begin(Transport mode) {
    status(mode == Transport::WebSocket ? "等待 WebSocket 首帧" : "等待 gRPC 首帧");
    auto sink = [this](QImage img) {
        if (!active) {
            active = true;
            retries = 0;
            status(socket && socket->state() == QAbstractSocket::ConnectedState ? "已连接" : "仅投屏");
        }
        frame(std::move(img));
    };
    stream = new Stream(mode, mode == Transport::WebSocket ? opt.ws : opt.grpc, sink,
        [this, mode](QString why) {
            QTimer::singleShot(0, this, [this, mode, why, session = generation] {
                if (session != generation) return;
                bool hadFrame = active;
                cleanup();
                if (!hadFrame && mode == Transport::WebSocket) {
                    try {
                        if (!opt.grpc && !targetArgs.empty())
                            opt.grpc = forward("localabstract:scrcpy_grpc_socket");
                        if (opt.grpc) { begin(Transport::Grpc); return; }
                    } catch (const QString &error) { qWarning().noquote() << error; }
                }
                stop();
                if (hadFrame) retries = 1;
                recover(why + " · 请检查设备投屏服务");
            });
        }, this);
}

void Device::recover(QString reason) {
    if (retries == 0 || retries > 3) {
        retries = 0;
        status(reason);
        return;
    }
    status("连接中断，正在重试");
    // Never upload files or switch to a different phone during recovery.
    opt.server.clear();
    opt.agent.clear();
    QTimer::singleShot(700 * retries++, this, [this, token = generation] {
        if (token == generation) start();
    });
}

void Device::touch(QString action, QPoint point) {
    if (!active || !socket || socket->state() != QAbstractSocket::ConnectedState) return;
    if (action == "touchDown") holding = true;
    if (!holding) return;
    if (action == "touchMove" && socket->bytesToWrite() > 4096) return;
    if (action == "touchUp") holding = false;
    last = point;
    socket->write(gesture(++nextId, action, point));
}

void Device::cleanup() {
    if (holding) touch("touchUp", last);
    holding = active = false;
    delete stream;
    stream = nullptr;
}

void Device::input(QString text) {
    if (active && socket && !driver.isEmpty() && !text.isEmpty() && text.size() <= 4096)
        socket->write(driverCall(++nextId, driver, text));
}

void Device::readControl() {
    const QByteArray head("_uitestkit_rpc_message_head_"), tail("_uitestkit_rpc_message_tail_");
    responses += socket->readAll();
    const auto offset = head.size() + 8;
    while (responses.size() >= offset) {
        auto id = qFromBigEndian<quint32>(responses.constData() + head.size());
        auto size = qFromBigEndian<quint32>(responses.constData() + head.size() + 4);
        if (!responses.startsWith(head) || size > 1024 * 1024) { socket->abort(); return; }
        if (responses.size() < offset + size + tail.size()) return;
        if (responses.mid(offset + size, tail.size()) != tail) { socket->abort(); return; }
        auto obj = QJsonDocument::fromJson(responses.mid(offset, size)).object();
        if (id == handshake) driver = obj.value("result").toString();
        if (obj.contains("exception")) qWarning("UiTest RPC error");
        responses.remove(0, offset + size + tail.size());
    }
}

void Device::stop() {
    ++generation;
    responses.clear();
    driver.clear();
    cleanup();
    if (socket) {
        socket->flush();
        delete socket;
        socket = nullptr;
    }
    for (auto rule : rules) {
        try { run(rule); } catch (const QString &err) { qWarning().noquote() << err; }
    }
    rules.clear();
    targetArgs.clear();
    opt = original;
}
}
