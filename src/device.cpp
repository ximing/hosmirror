#include "device.h"
#include "clip.h"
#include "companion.h"
#include "keys.h"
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
Device::Device() {
    scrollIdle = new QTimer(this);
    scrollIdle->setSingleShot(true);
    scrollIdle->setInterval(120);
    connect(scrollIdle, &QTimer::timeout, this, &Device::releaseScroll);
    paste = new PasteboardClient(this);
    paste->onFetch = [this](quint64 token, bool ok, QString text) {
        if (clipFetched) clipFetched(token, ok, ok ? std::move(text) : QString());
    };
    paste->onStore = [this](quint64 token, bool ok) {
        if (clipStored) clipStored(token, ok);
    };
}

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
        msg.contains("Connect server failed") || msg.contains("[Fail]", Qt::CaseInsensitive) || msg.contains("[Error]", Qt::CaseInsensitive))
        throw QString("HDC %1 失败 %2").arg(args.first(), msg.left(150));
    return msg;
}

quint16 Device::forward(QString target) {
    QTcpServer probe;
    if (!probe.listen(QHostAddress::LocalHost)) throw QString("无法分配本地端口");
    const auto port = probe.serverPort();
    probe.close();
    QString local = QString("tcp:%1").arg(port);
    if (!run({"fport", local, target}).contains("result:OK", Qt::CaseInsensitive))
        throw QString("创建 USB 端口转发失败");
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

    if (opt.managed) {
        opt.lineControl = true;
        prepareManaged();
        return;
    }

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
             + videoTiming() + " >/dev/null 2>&1 </dev/null &"});
        QThread::msleep(800);
    }
    opt.ws = forward("tcp:5000");
    try { opt.control = forward("tcp:8012"); }
    catch (const QString &error) { qWarning().noquote() << error; }
}

void Device::tell(QString message) { if (note) note(std::move(message)); }

void Device::watch(quint32 id, QString label) {
    waiting.insert(id, label);
    QTimer::singleShot(2000, this, [this, id, label, token = generation] {
        if (token != generation || !waiting.remove(id)) return;
        tell(label + "未收到设备响应，不能确认是否生效");
    });
}

void Device::observe(QByteArrayView bytes) {
    QByteArray sps, pps;
    parameterSets(bytes, &sps, &pps);
    if (!sps.isEmpty()) cachedSps = std::move(sps);
    if (!pps.isEmpty()) cachedPps = std::move(pps);
    if (!recorder.active()) return;
    auto before = recorder.error();
    recorder.push(bytes);
    if (before.isEmpty() && !recorder.error().isEmpty()) finishRecording(true);
}

void Device::finishRecording(bool userStop) {
    if (!recorder.active()) return;
    auto path = recorder.path();
    QString err;
    bool ok = recorder.finish(&err);
    if (recording) recording(false);
    if (!ok) tell((userStop ? "录像未能保存：" : "连接已结束，录像未能完成：") + err);
    else if (!err.isEmpty()) tell((userStop ? QString() : "连接已结束，") + err);
    else tell((userStop ? "录像已保存：" : "连接已结束，录像已保存：") + path);
}

void Device::startRecording(QString directory) {
    if (!alive) { tell("尚未连接，无法录像"); return; }
    if (recorder.active()) { tell("已在录像"); return; }
    QString err;
    if (!recorder.start(directory, &err)) { tell(err); return; }
    if (!cachedSps.isEmpty()) recorder.prime(cachedSps, cachedPps);
    // With inter-frame encoding the next sync frame may be a long way
    // off on a static desktop. Ask for one only when an actual recording starts.
    if (stream && active) stream->requestKeyFrame();
    if (recording) recording(true);
    tell("正在录像，将从下一张关键帧写入：" + recorder.path());
}

void Device::stopRecording() {
    if (!recorder.active()) { tell("当前没有录像"); return; }
    finishRecording(true);
}

void Device::command(QString action) {
    QString label, err;
    auto bytes = controlCall(0, driver, action, &label, &err);
    if (bytes.isEmpty()) { tell(err); return; }
    if (!active || !socket || socket->state() != QAbstractSocket::ConnectedState || driver.isEmpty()) {
        tell("控制通道未连接，" + label + " 未发送");
        return;
    }
    auto id = ++nextId;
    sendControl(controlCall(id, driver, action, &label, &err));
    watch(id, label);
    tell("正在发送" + label);
}

void Device::pullClipboard(quint64 token) {
    if (targetArgs.isEmpty() || !paste) {
        if (clipFetched) clipFetched(token, false, {});
        return;
    }
    paste->fetch(token);
}

void Device::pushClipboard(QString text, quint64 token) {
    if (text.size() > clipSyncMax) return;
    if (targetArgs.isEmpty() || !paste) {
        if (clipStored) clipStored(token, false);
        return;
    }
    paste->store(text, token);
}

void Device::stopClipboard() {
    if (paste) paste->stop();
}

void Device::inputClipboard(QString text) {
    auto ready = active && socket && socket->state() == QAbstractSocket::ConnectedState && !driver.isEmpty();
    auto decision = decideClipSend(ready, text.size());
    if (decision != ClipSend::Ok) { tell(clipSendNote(decision)); return; }
    if (!textAtSet) { tell("先在画面上点一下输入框"); return; }
    auto id = ++nextId;
    sendControl(driverCall(id, driver, text, textAt));
    watch(id, "文本输入");
    tell(clipSendNote(ClipSend::Ok));
}

void Device::start() {
    ++generation;
    original = opt;
    status("正在连接");
    try { prepare(); }
    catch (const QString &error) { stop(); recover(error); return; }
    if (paste) paste->setProgram(targetArgs.isEmpty() ? QString() : opt.hdc, targetArgs);
    alive = true;
    if (clipCapable) clipCapable(!targetArgs.isEmpty());
    if (opt.control) {
        socket = new QTcpSocket(this);
        socket->setProxy(QNetworkProxy::NoProxy);
        connect(socket, &QTcpSocket::connected, this, [this] {
            socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
            handshake = ++nextId;
            sendControl(driverCall(handshake));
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
    auto first = [this] {
        if (!active) {
            active = true;
            retries = 0;
            status(!driver.isEmpty() ? "已连接" : "仅投屏");
        }
    };
    auto sink = [this, first](QImage img) { first(); frame(std::move(img)); };
    SurfaceSink native;
    if (surface) native = [this, first](SurfaceFrame img) { first(); surface(std::move(img)); };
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
                if (hadFrame || (opt.managed && retries == 0)) retries = 1;
                recover(why + " · 请检查设备投屏服务");
            });
        }, [this](QByteArrayView data) { observe(data); }, this, std::move(native), opt.managed);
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
    if (scrolling.tracking()) releaseScroll();
    if (action == "touchDown") {
        holding = true;
        pressAt = point;
        pressMoved = false;
    }
    if (!holding) return;
    // A drag is not a text box. Keep the previous tap so a later key still
    // lands in the field instead of on the chat list.
    if (action == "touchMove" && (point - pressAt).manhattanLength() > 24) pressMoved = true;
    if (action == "touchMove" && socket->bytesToWrite() > 4096) return;
    if (action == "touchUp") {
        holding = false;
        if (!pressMoved) {
            textAt = point;
            textAtSet = true;
        }
    }
    last = point;
    sendControl(gesture(++nextId, action, point), action == "touchMove");
}

void Device::scroll(QPoint at, QPoint delta, QSize screen) {
    if (!active || !socket || socket->state() != QAbstractSocket::ConnectedState || holding || delta.isNull())
        return;
    QList<ScrollStep> steps;
    scrolling.feed(at, delta, screen, &steps);
    for (const auto &step : steps) sendScroll(step);
    if (scrolling.tracking()) scrollIdle->start();
}

void Device::releaseScroll() {
    scrollIdle->stop();
    QList<ScrollStep> steps;
    scrolling.finish(&steps);
    if (!active || !socket || socket->state() != QAbstractSocket::ConnectedState) return;
    for (const auto &step : steps) sendScroll(step);
}

void Device::sendScroll(const ScrollStep &step) {
    if (step.kind == ScrollStep::Move && socket->bytesToWrite() > 4096) return;
    const char *action = step.kind == ScrollStep::Down ? "touchDown"
        : step.kind == ScrollStep::Move ? "touchMove" : "touchUp";
    // Not touch(): that flag means a mouse button is held, and move coalescing
    // must not swallow a later touchUp. Consecutive moves still collapse.
    sendControl(gesture(++nextId, QString::fromLatin1(action), step.at), step.kind == ScrollStep::Move);
}

void Device::cleanup() {
    if (scrolling.tracking()) releaseScroll();
    if (holding) touch("touchUp", last);
    holding = active = false;
    delete stream;
    stream = nullptr;
    finishRecording(false);
    cachedSps.clear();
    cachedPps.clear();
}

void Device::input(QString text) {
    if (active && socket && !driver.isEmpty() && textAtSet && !text.isEmpty() && text.size() <= 4096)
        sendControl(driverCall(++nextId, driver, text, textAt));
}

void Device::sendControl(const QByteArray &packet, bool move) {
    if (!opt.lineControl) { socket->write(packet); return; }
    if (!lines.enqueue(packet, move)) { socket->abort(); return; }
    sendNext();
}

void Device::sendNext() {
    auto packet = lines.take();
    if (packet.isEmpty()) return;
    socket->write(packet);
    QTimer::singleShot(4000, socket, [this, id = lines.current()] {
        if (lines.current() == id) socket->abort();
    });
}

void Device::handleReply(quint32 id, const QJsonObject &obj) {
    if (id == handshake) {
        driver = obj.value("result").toString();
        if (active && !driver.isEmpty()) status("已连接");
    }
    if (auto label = waiting.take(id); !label.isEmpty()) {
        if (obj.contains("exception")) tell("设备拒绝了" + label);
        else if (!obj.contains("result")) tell(label + "的响应无法解析，不能确认是否生效");
        else if (label == "文本输入") tell(clipAcceptedNote());
        else tell("设备已接受" + label);
    }
}

void Device::readControl() {
    if (opt.lineControl) {
        auto id = lines.current();
        QJsonObject reply;
        if (!lines.feed(socket->readAll(), reply)) { socket->abort(); return; }
        if (lines.current()) return;
        handleReply(id, reply);
        sendNext();
        return;
    }
    const QByteArray head("_uitestkit_rpc_message_head_"), tail("_uitestkit_rpc_message_tail_");
    responses += socket->readAll();
    const auto offset = head.size() + 8;
    while (responses.size() >= offset) {
        auto id = qFromBigEndian<quint32>(responses.constData() + head.size());
        auto size = qFromBigEndian<quint32>(responses.constData() + head.size() + 4);
        if (!responses.startsWith(head) || size > 1024 * 1024) { socket->abort(); return; }
        if (responses.size() < offset + size + tail.size()) return;
        if (responses.mid(offset + size, tail.size()) != tail) { socket->abort(); return; }
        auto doc = QJsonDocument::fromJson(responses.mid(offset, size));
        handleReply(id, doc.object());
        responses.remove(0, offset + size + tail.size());
    }
}

void Device::stop() {
    if (!generation) return;
    ++generation;
    alive = false;
    if (paste) paste->stop();
    lines = {};
    responses.clear();
    waiting.clear();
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
    try { stopServices(); } catch (const QString &err) { qWarning().noquote() << err; }
    targetArgs.clear();
    if (paste) paste->setProgram({}, {});
    if (clipCapable) clipCapable(false);
    opt = original;
}
}
