#include "clip.h"
#include "companion.h"
#include "windowfit.h"
#include "device.h"
#include "keys.h"
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QEventLoop>
#include <QProcess>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTcpServer>
#include <QTimer>
#include <QWebSocket>
#include <QWebSocketServer>
#include <QtEndian>

#define CHECK(expr) do { if (!(expr)) qFatal("%d: %s", __LINE__, #expr); } while(false)

using namespace hos;
static QStringList clipLogs;
static void rememberClipLog(QtMsgType, const QMessageLogContext &, const QString &msg) { clipLogs << msg; }
static QByteArray packet(QByteArray data) {
    QByteArray prefix(4, 0);
    qToBigEndian(quint32(data.size()), prefix.data());
    return prefix + data;
}
static QByteArray field(int num, QByteArray data) {
    CHECK(data.size() < 128);
    return QByteArray(1, char(num * 8 + 2)) + char(data.size()) + data;
}
static void expectFrames(const QByteArray &annex, int exact) {
    Decoder decoder;
    int got = 0;
    auto on = [&](QImage image) {
        CHECK(image.size() == QSize(64, 64));
        CHECK(image.pixelColor(31, 31).blue() > 235);
        ++got;
    };
    for (int i = 0; i < annex.size(); i += 7)
        CHECK(decoder.push(QByteArrayView(annex).sliced(i).first(qMin(7, int(annex.size()) - i)), on));
    CHECK(decoder.finish(on));
    CHECK(got == exact);
}
static Movie loadMovie(const QString &path) {
    Movie movie;
    QString err;
    if (!readMovie(path, &movie, &err)) qFatal("readMovie %s", qPrintable(err));
    return movie;
}
static void probeMovie(const QString &path) {
    auto probe = QStandardPaths::findExecutable("ffprobe");
    if (probe.isEmpty()) {
        qInfo("ffprobe not installed, skipped container probe");
        return;
    }
    QProcess process;
    process.start(probe, {"-v", "error", "-show_entries", "stream=codec_name,width,height",
                          "-of", "csv=p=0", path});
    CHECK(process.waitForFinished(3000));
    if (process.exitCode() != 0)
        qFatal("ffprobe %d %s", process.exitCode(), process.readAllStandardError().constData());
    CHECK(process.readAllStandardOutput().contains("h264,64,64"));
}
static void replyRpc(QByteArray *buf, QTcpSocket *peer) {
    const QByteArray head = "_uitestkit_rpc_message_head_";
    const QByteArray tail = "_uitestkit_rpc_message_tail_";
    for (;;) {
        int at = buf->indexOf(head);
        if (at < 0) { buf->clear(); return; }
        if (at > 0) buf->remove(0, at);
        if (buf->size() < head.size() + 8) return;
        auto id = qFromBigEndian<quint32>(buf->constData() + head.size());
        auto size = qFromBigEndian<quint32>(buf->constData() + head.size() + 4);
        if (size > 1024 * 1024) return;
        const int total = head.size() + 8 + int(size) + tail.size();
        if (buf->size() < total) return;
        auto json = buf->mid(head.size() + 8, int(size));
        if (buf->mid(head.size() + 8 + int(size), tail.size()) != tail) {
            buf->remove(0, head.size());
            continue;
        }
        buf->remove(0, total);
        QByteArray body = json.contains("Driver.create")
            ? QByteArray(R"({"result":"Driver#1"})")
            : QByteArray(R"({"result":null})");
        QByteArray prefix(8, 0);
        qToBigEndian(id, prefix.data());
        qToBigEndian(quint32(body.size()), prefix.data() + 4);
        peer->write(head + prefix + body + tail);
        peer->flush();
    }
}
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    CHECK(mirrorSize({1320, 2848}, 2, {3008, 1626}, 78, 32) == QSize(660, 1502));
    auto small = mirrorSize({1320, 2848}, 2, {1440, 850}, 78, 32);
    CHECK(small.height() <= 850-32-24 && small.width() >= 356);
    CHECK(mirrorSize({2848, 1320}, 2, {3008, 1626}, 78, 32) == QSize(1424, 738));
    CHECK(videoTiming().contains("-iFrameInterval 1000 "));
    {
        const auto line = QString("shell          9780      1 0 16:05:45 ?     00:00:39 ") + videoDaemonCommand();
        auto own = parseDaemonList(line);
        CHECK(own.value("9780") == videoDaemonCommand());
        CHECK(classifyDaemonSession(own, {"9780"}) == DaemonSession::Own);
        CHECK(classifyDaemonSession({}, {}) == DaemonSession::Idle);
        CHECK(classifyDaemonSession({}, {"9780"}) == DaemonSession::Other);
        CHECK(classifyDaemonSession(own, {"9780", "3"}) == DaemonSession::Other);
        QHash<QString, QString> both = own;
        both.insert("12", agentDaemonCommand());
        CHECK(classifyDaemonSession(both, {"12", "9780"}) == DaemonSession::Own);
        QHash<QString, QString> foreign = own;
        foreign.insert("4", "uitest start-daemon singleness --extension-name other.so");
        CHECK(classifyDaemonSession(foreign, {"9780", "4"}) == DaemonSession::Other);
    }
    {
        QByteArray sps, pps;
        auto annex = QByteArray::fromHex("000000016764012300000168ab0000000165010200000301");
        parameterSets(annex, &sps, &pps);
        CHECK(sps.toHex() == "67640123" && pps.toHex() == "68ab");
        annex.fill('z');
        CHECK(sps.toHex() == "67640123" && pps.toHex() == "68ab");
        parameterSets(QByteArray::fromHex("00000141010203000001"), &sps, &pps);
        CHECK(sps.toHex() == "67640123" && pps.toHex() == "68ab");
    }
    // Four 64x64 blue frames generated with libx264, SEI removed.
    const auto sample = QByteArray::fromHex("000000016742c00ada109b011000000300100000030148f1226a0000000168ce0fc80000016588843a118a00023171c00043ca38000805c9c9c9d75d75d75d75d75d75e000000001419a2011a08c00000001419a4012a08c00000001419a6012a08c");
    for (auto mode : {Transport::WebSocket, Transport::Grpc}) {
        Packets parser;
        QByteArray output;
        auto sink = [&](QByteArrayView part) { output.append(part.data(), part.size()); };
        auto wire = mode == Transport::WebSocket
            ? packet({}) + packet(sample)
            : QByteArray(1, 0) + packet(field(3, field(2, field(5, sample))));
        for (char byte : wire) CHECK(parser.feed(mode, {&byte, 1}, sink));
        CHECK(output == sample);
        CHECK(parser.feed(mode, wire + wire, sink));
        CHECK(output == sample + sample + sample);
        CHECK(!parser.feed(mode, QByteArray::fromHex("ffffffffffff"), sink));
    }
    {
        LineControl control;
        QJsonObject reply;
        CHECK(!control.enqueue("not a framed message"));
        CHECK(!control.feed("{}\n", reply));
        CHECK(control.enqueue(gesture(1, "touchDown", {2, 3})));
        CHECK(control.take().contains("\"request_id\":\"1\""));
        CHECK(control.enqueue(gesture(2, "touchMove", {2, 10}), true));
        CHECK(control.enqueue(gesture(3, "touchMove", {2, 11}), true));
        CHECK(control.enqueue(gesture(4, "touchUp", {2, 11})));
        CHECK(control.take().isEmpty());
        CHECK(control.feed("{\"res", reply));
        CHECK(control.current() == 1 && control.take().isEmpty());
        CHECK(control.feed("ult\":true}\n", reply));
        CHECK(reply["result"].toBool() && !control.current());
        CHECK(control.take().contains("\"request_id\":\"3\""));
        CHECK(control.feed("{}\n", reply));
        CHECK(control.take().contains("touchUp") && control.current() == 4);
        CHECK(!control.feed("{}\n{}\n", reply));
        LineControl bounded;
        for (quint32 i = 1; i <= 128; ++i) CHECK(bounded.enqueue(driverCall(i)));
        CHECK(!bounded.enqueue(driverCall(129)));
        CHECK(!bounded.take().isEmpty());
        CHECK(!bounded.feed(QByteArray(1024*1024+1, 'x'), reply));
        auto space = driverCall(9, "Driver#1", " ", {120, 2200});
        CHECK(space.contains("\"x\":120") && space.contains("\"y\":2200"));
        CHECK(space.contains("\"addition\":true") && space.contains("\"paste\":true"));
        CHECK(!space.contains("\"x\":0"));
        auto chinese = driverCall(10, "Driver#1", "测试一下", {120, 2200});
        CHECK(chinese.contains("\"addition\":true") && !chinese.contains("\"paste\""));
        CHECK(driverCall(11).contains("Driver.create") && !driverCall(11).contains("inputText"));
    }
    {
        auto notch = wheelToDevice({}, {0, 120}, {1320, 2848}, {660, 1502});
        CHECK(qRound(notch.x()) == 0 && qRound(notch.y()) == 160);
        auto back = wheelToDevice({}, {0, -240}, {1320, 2848}, {660, 1502});
        CHECK(qRound(back.y()) == -320);
        auto pan = wheelToDevice({0, 10}, {}, {1000, 2000}, {500, 1000});
        CHECK(qRound(pan.x()) == 0 && qRound(pan.y()) == 20);
        CHECK(wheelToDevice({3, 4}, {}, {}, {}).isNull());
        CHECK(shiftScroll(QPointF(0, 15), true) == QPointF(15, 0));
        CHECK(shiftScroll(QPointF(30, 10), true) == QPointF(30, 10));
        CHECK(shiftScroll(QPointF(0, -15), false) == QPointF(0, -15));
        ScrollTrace trace;
        QList<ScrollStep> steps;
        const QSize screen(1080, 2400);
        trace.feed({500, 800}, {0, 10}, screen, &steps);
        trace.feed({500, 800}, {0, 10}, screen, &steps);
        CHECK(steps.isEmpty() && trace.tracking());
        trace.feed({500, 800}, {0, 10}, screen, &steps);
        CHECK(steps.size() == 2);
        CHECK(steps[0].kind == ScrollStep::Down && steps[0].at == QPoint(500, 800));
        CHECK(steps[1].kind == ScrollStep::Move && steps[1].at == QPoint(500, 830));
        steps.clear();
        trace.feed({500, 800}, {0, -8}, screen, &steps);
        CHECK(steps.size() == 1 && steps[0].kind == ScrollStep::Move && steps[0].at == QPoint(500, 822));
        steps.clear();
        trace.finish(&steps);
        CHECK(steps.size() == 1 && steps[0].kind == ScrollStep::Up && steps[0].at == QPoint(500, 822));
        CHECK(!trace.tracking());
        steps.clear();
        trace.feed({500, 2380}, {0, 100}, screen, &steps);
        CHECK(steps.size() == 5);
        CHECK(steps[0].kind == ScrollStep::Down && steps[0].at == QPoint(500, 2380));
        CHECK(steps[1].kind == ScrollStep::Move && steps[1].at == QPoint(500, 2399));
        CHECK(steps[2].kind == ScrollStep::Up && steps[2].at == QPoint(500, 2399));
        CHECK(steps[3].kind == ScrollStep::Down && steps[3].at == QPoint(500, 480));
        CHECK(steps[4].kind == ScrollStep::Move && steps[4].at == QPoint(500, 561));
        steps.clear();
        trace.finish(&steps);
        CHECK(steps.size() == 1 && steps[0].kind == ScrollStep::Up);
        steps.clear();
        trace.feed({500, 30}, {0, -100}, screen, &steps);
        CHECK(steps.size() == 5);
        CHECK(steps[0].at == QPoint(500, 30) && steps[1].at == QPoint(500, 0));
        CHECK(steps[3].kind == ScrollStep::Down && steps[3].at == QPoint(500, 1920));
        CHECK(steps[4].kind == ScrollStep::Move && steps[4].at == QPoint(500, 1850));
        LineControl scrollq;
        QJsonObject reply;
        CHECK(scrollq.enqueue(gesture(1, "touchDown", {5, 5})));
        CHECK(scrollq.enqueue(gesture(2, "touchMove", {5, 80}), true));
        CHECK(scrollq.enqueue(gesture(3, "touchMove", {5, 40}), true));
        CHECK(scrollq.enqueue(gesture(4, "touchUp", {5, 40})));
        CHECK(scrollq.take().contains("touchDown"));
        CHECK(scrollq.feed("{}\n", reply));
        auto moved = scrollq.take();
        CHECK(moved.contains("\"y\":40") && !moved.contains("\"y\":80"));
        CHECK(scrollq.feed("{}\n", reply));
        CHECK(scrollq.take().contains("touchUp"));
    }
    // The first still frame must display without waiting for another packet.
    {
        Decoder still;
        int count = 0;
        const auto idr = sample.indexOf(QByteArray::fromHex("00000165"));
        const auto next = sample.indexOf(QByteArray::fromHex("0000000141"));
        CHECK(idr > 0 && next > idr);
        auto consume = [&](QImage img) { CHECK(img.size() == QSize(64,64)); ++count; };
        CHECK(still.pushAccessUnit(QByteArrayView(sample).first(idr), consume));
        CHECK(!count);
        CHECK(still.pushAccessUnit(QByteArrayView(sample).sliced(idr, next-idr), consume));
        CHECK(count == 1);
        // Delta frames must decode against the preceding IDR, without waiting
        // for another sync frame or feeding the parser a synthetic boundary.
        const auto marker = QByteArray::fromHex("0000000141");
        for (auto pos = next; pos < sample.size();) {
            auto end = sample.indexOf(marker, pos + marker.size());
            if (end < 0) end = sample.size();
            CHECK(still.pushAccessUnit(QByteArrayView(sample).sliced(pos, end-pos), consume));
            pos = end;
        }
        CHECK(count == 4);
    }
    Packets malicious;
    CHECK(!malicious.feed(Transport::Grpc, QByteArray::fromHex("00000000021aff"), [](auto) {}));
    Decoder decoder;
    int frames = 0;
    auto decoded = [&](QImage image) {
        CHECK(image.size() == QSize(64, 64));
        CHECK(image.pixelColor(31, 31).blue() > 235);
        ++frames;
    };
    for (int i = 0; i < sample.size(); i += 7)
        CHECK(decoder.push(QByteArrayView(sample).sliced(i).first(qMin(7, int(sample.size())-i)), decoded));
    CHECK(decoder.finish(decoded));
    CHECK(frames == 4);

    QWebSocketServer ws("device", QWebSocketServer::NonSecureMode);
    QTcpServer touch;
    CHECK(ws.listen(QHostAddress::LocalHost));
    CHECK(touch.listen(QHostAddress::LocalHost));
    Device device;
    device.opt.ws = ws.serverPort();
    device.opt.control = touch.serverPort();
    device.status = [](QString msg) { qInfo().noquote() << msg; };
    bool touched = false;
    device.frame = [&](QImage img) {
        decoded(img);
        if (touched) return;
        touched = true;
        device.touch("touchDown", {15, 31});
        device.touch("touchMove", {16, 33});
        device.touch("touchUp", {16, 33});
    };
    QByteArray response;
    QObject::connect(&touch, &QTcpServer::newConnection, [&] {
        auto peer = touch.nextPendingConnection();
        QObject::connect(peer, &QTcpSocket::readyRead, &app, [&, peer] {
            response += peer->readAll();
            if (response.count("_uitestkit_rpc_message_tail_") == 4) {
                auto ack = rpc(1, "unused", {});
                auto json = QByteArray(R"({"result":"Driver#1"})");
                auto header = ack.left(QByteArray("_uitestkit_rpc_message_head_").size() + 4);
                peer->write(header + packet(json) + "_uitestkit_rpc_message_tail_");
                QTimer::singleShot(40, &device, [&device] { device.input("测试"); });
            }
            if (response.count("_uitestkit_rpc_message_tail_") == 5) app.quit();
        });
    });
    QObject::connect(&ws, &QWebSocketServer::newConnection, [&] {
        auto peer = ws.nextPendingConnection();
        QObject::connect(peer, &QWebSocket::textMessageReceived, &app, [&, peer](QString text) {
            CHECK(text == R"({"type":"start"})");
            auto bytes = packet(sample);
            peer->sendBinaryMessage(bytes.left(2));
            peer->sendTextMessage(R"({"type":"started"})");
            peer->sendBinaryMessage(bytes.mid(2));
        });
    });
    QTimer deadline;
    deadline.setSingleShot(true);
    QObject::connect(&deadline, &QTimer::timeout, &app, &QCoreApplication::quit);
    deadline.start(3000);
    device.start();
    app.exec();
    device.stop();
    CHECK(touched && frames >= 5);
    CHECK(response.contains("Driver.inputText") && response.contains("测试"));
    CHECK(response.contains("\"x\":16") && response.contains("\"y\":33") && response.contains("\"addition\":true"));
    CHECK(!response.contains("\"x\":0") && !response.contains("\"paste\""));
    CHECK(response.startsWith("_uitestkit_rpc_message_head_"));
    CHECK(response.contains("\"x\":15") && response.contains("\"y\":33"));
    CHECK(response.indexOf("touchDown") >= 0);
    CHECK(response.indexOf("touchDown") < response.indexOf("touchMove"));
    CHECK(response.indexOf("touchMove") < response.indexOf("touchUp"));
    // Fail WebSocket first, then answer the actual h2c request on stream 1.
    ws.close();
    QTcpServer h2;
    CHECK(h2.listen(QHostAddress::LocalHost));
    Device fallback;
    fallback.opt.ws = device.opt.ws;
    fallback.opt.grpc = h2.serverPort();
    fallback.status = device.status;
    bool recovered = false;
    fallback.frame = [&](QImage img) {
        decoded(img);
        recovered = true;
        app.quit();
    };
    QByteArray request;
    QObject::connect(&h2, &QTcpServer::newConnection, [&] {
        auto peer = h2.nextPendingConnection();
        QObject::connect(peer, &QTcpSocket::readyRead, &app, [&, peer] {
            request += peer->readAll();
            if (request.size() < 33 || peer->property("sent").toBool()) return;
            CHECK(request.startsWith("PRI * HTTP/2.0"));
            peer->setProperty("sent", true);
            auto body = QByteArray(1, 0) + packet(field(3, field(2, field(5, sample))));
            CHECK(body.size() < 256);
            // SETTINGS, HEADERS (:status 200), DATA; the stream stays open.
            peer->write(QByteArray::fromHex("00000004000000000000000101040000000188")
                        + QByteArray(2, 0) + char(body.size())
                        + QByteArray::fromHex("000000000001") + body);
        });
    });
    deadline.start(4000);
    fallback.start();
    app.exec();
    fallback.stop();
    CHECK(recovered);
    deadline.stop();

    const QString secret = "fiction-secret-value";
    auto defaults = KeyMap::defaults().list();
    CHECK(defaults.size() == 8);
    QSet<QString> ids, sequences;
    for (const auto &item : defaults) {
        CHECK(!item.id.isEmpty() && !item.label.isEmpty() && !item.sequence.isEmpty());
        CHECK(!ids.contains(item.id));
        CHECK(!sequences.contains(item.sequence));
        ids.insert(item.id);
        sequences.insert(item.sequence);
    }
    auto map = KeyMap::defaults();
    CHECK(map.actionFor(QKeySequence("Ctrl+Alt+Left", QKeySequence::PortableText)) == "back");
    CHECK(map.actionFor(QKeySequence("Ctrl+Alt+H", QKeySequence::PortableText)) == "home");
    CHECK(map.actionFor(QKeySequence("Ctrl+Alt+R", QKeySequence::PortableText)) == "recents");
    CHECK(map.actionFor(QKeySequence("Ctrl+Alt+P", QKeySequence::PortableText)) == "power");
    CHECK(map.actionFor(QKeySequence("Ctrl+Alt+Up", QKeySequence::PortableText)) == "volumeUp");
    CHECK(map.actionFor(QKeySequence("Ctrl+Alt+Down", QKeySequence::PortableText)) == "volumeDown");
    CHECK(map.actionFor(QKeySequence("Return", QKeySequence::PortableText)) == "enter");
    CHECK(map.actionFor(QKeySequence("Backspace", QKeySequence::PortableText)) == "del");
    QString conflict;
    CHECK(!map.rebind("power", "Ctrl+Alt+H", &conflict));
    CHECK(conflict.contains("主页"));
    for (const auto &item : map.list())
        if (item.id == "power") CHECK(item.sequence == "Ctrl+Alt+P");
    CHECK(!map.rebind("missing", "Ctrl+Alt+F", &conflict));
    CHECK(conflict == "未知动作");
    CHECK(map.rebind("power", "", &conflict));
    CHECK(conflict.isEmpty());
    CHECK(map.actionFor(QKeySequence("Ctrl+Alt+P", QKeySequence::PortableText)).isEmpty());
    map.reset();
    CHECK(map.actionFor(QKeySequence("Ctrl+Alt+P", QKeySequence::PortableText)) == "power");
    auto call = [](const char *action) {
        QString label, error;
        return controlCall(2, "Driver#1", action, &label, &error);
    };
    CHECK(call("back").contains("Driver.pressBack") && call("back").contains("\"args\":[]"));
    CHECK(call("home").contains("Driver.triggerKey") && call("home").contains("\"args\":[1]"));
    CHECK(call("volumeUp").contains("\"args\":[16]"));
    CHECK(call("volumeDown").contains("\"args\":[17]"));
    CHECK(call("power").contains("\"args\":[18]"));
    CHECK(call("enter").contains("\"args\":[2054]"));
    CHECK(call("del").contains("\"args\":[2055]"));
    CHECK(call("recents").contains("\"args\":[2210]"));
    QString label, error;
    CHECK(controlCall(1, "Driver#1", "nope", &label, &error).isEmpty());
    CHECK(error == "未知动作");

    QTemporaryDir conf;
    CHECK(conf.isValid());
    Settings settings;
    settings.keys = KeyMap::defaults();
    settings.saveDir = conf.filePath("shots");
    CHECK(settings.save(conf.filePath("hosmirror.ini"), &error));
    QFile savedIni(conf.filePath("hosmirror.ini"));
    CHECK(savedIni.open(QIODevice::ReadOnly));
    auto iniText = savedIni.readAll();
    savedIni.close();
    CHECK(iniText.contains("Ctrl+Alt+P"));
    CHECK(!iniText.contains(secret.toUtf8()));
    CHECK(!iniText.contains("clipboard"));
    QString warning;
    auto loaded = Settings::load(conf.filePath("hosmirror.ini"), &warning);
    CHECK(warning.isEmpty());
    CHECK(loaded.saveDir == settings.saveDir);
    CHECK(loaded.keys.actionFor(QKeySequence("Ctrl+Alt+P", QKeySequence::PortableText)) == "power");
    {
        QSettings ini(conf.filePath("partial.ini"), QSettings::IniFormat);
        ini.setValue("shortcuts/enter", "");
        ini.setValue("media/dir", conf.filePath("shots"));
        ini.sync();
        CHECK(ini.status() == QSettings::NoError);
    }
    warning.clear();
    auto partialKeys = Settings::load(conf.filePath("partial.ini"), &warning);
    CHECK(warning.isEmpty());
    for (const auto &item : partialKeys.keys.list()) {
        if (item.id == "enter") CHECK(item.sequence.isEmpty());
        if (item.id == "back") CHECK(item.sequence == "Ctrl+Alt+Left");
    }
    {
        QSettings ini(conf.filePath("clash.ini"), QSettings::IniFormat);
        ini.setValue("shortcuts/home", "Ctrl+Alt+P");
        ini.setValue("shortcuts/power", "Ctrl+Alt+P");
        ini.sync();
    }
    warning.clear();
    auto clash = Settings::load(conf.filePath("clash.ini"), &warning);
    CHECK(warning.contains("冲突") || warning.contains("无效"));
    for (const auto &item : clash.keys.list()) {
        if (item.id == "home") CHECK(item.sequence == "Ctrl+Alt+P");
        if (item.id == "power") CHECK(item.sequence.isEmpty());
        if (item.id == "back") CHECK(item.sequence == "Ctrl+Alt+Left");
    }
    warning.clear();
    auto absent = Settings::load(conf.filePath("absent.ini"), &warning);
    CHECK(warning.isEmpty());
    CHECK(absent.keys.list().size() == 8);
    CHECK(absent.saveDir.isEmpty());

    ClipGate gate;
    QString message;
    CHECK(!gate.enable(false, &message));
    CHECK(!gate.enabled());
    CHECK(message.contains("剪贴板") && message.contains("不能") && message.contains("hdc") && message.contains("testhelper"));
    CHECK(!message.contains("已同步") && !message.contains("已开启") && !message.contains("成功"));
    CHECK(!message.contains(secret));
    gate.echo.sent(secret);
    CHECK(gate.echo.holding());
    gate.disconnect();
    CHECK(!gate.enabled() && !gate.echo.holding());
    CHECK(!gate.ingestDevice(secret));
    EchoGuard echo;
    echo.sent(secret);
    CHECK(echo.isEcho(secret));
    CHECK(!echo.isEcho(secret));
    EchoGuard emptyEcho;
    emptyEcho.sent(QString());
    CHECK(emptyEcho.holding());
    CHECK(emptyEcho.isEcho(QString()));
    CHECK(!emptyEcho.holding());
    CHECK(gate.enable(true, &message));
    CHECK(gate.enabled() && gate.baselining());
    CHECK(message.contains("testhelper") && message.contains("不会覆盖"));
    CHECK(!message.contains("已同步") && !message.contains("已开启") && !message.contains("成功"));
    const auto baselineToken = gate.revision();
    CHECK(gate.finishBaseline("phone-base", "pc-base", false) == ClipPush::Ignore);
    CHECK(!gate.baselining() && gate.pullMatches(baselineToken));
    CHECK(!gate.ingestDevice("phone-base"));
    CHECK(gate.ingestLocal("pc-base") == ClipPush::Ignore);
    CHECK(gate.ingestDevice(secret));
    CHECK(gate.ingestLocal(secret) == ClipPush::Ignore);
    CHECK(gate.ingestLocal("next-local") == ClipPush::Set);
    CHECK(gate.revision() != baselineToken);
    CHECK(!gate.pullMatches(baselineToken));
    CHECK(!gate.ingestDevice("next-local"));
    CHECK(!gate.echo.holding());
    CHECK(gate.ingestLocal("kept") == ClipPush::Set);
    CHECK(!gate.ingestDevice("stale-once"));
    CHECK(gate.ingestDevice("stale-once"));
    CHECK(gate.ingestLocal(QString(clipSyncMax, QChar('n'))) == ClipPush::Set);
    CHECK(gate.ingestLocal(QString(clipSyncMax + 1, QChar('n'))) == ClipPush::TooLong);
    CHECK(gate.ingestLocal(QString()) == ClipPush::Clear);
    CHECK(gate.echo.holding());
    CHECK(!gate.ingestDevice(QString()));
    ClipGate during;
    CHECK(during.enable(true, &message));
    during.noteLocalChangeDuringBaseline();
    CHECK(during.finishBaseline("keep-phone", "from-pc", true) == ClipPush::Set);
    CHECK(!during.ingestDevice("from-pc"));
    ClipGate unchanged;
    CHECK(unchanged.enable(true, &message));
    CHECK(unchanged.finishBaseline("same-text", "same-text", true) == ClipPush::Ignore);
    auto parsed = parsePasteboardGet("Pasteboard text: " + secret);
    CHECK(parsed.ok && parsed.text == secret);
    auto spaced = parsePasteboardGet("Pasteboard text:  hello");
    CHECK(spaced.ok && spaced.text == " hello");
    auto lines = parsePasteboardGet("  Pasteboard text: a b\n第二行  \n");
    CHECK(lines.ok && lines.text == "a b\n第二行");
    auto bare = parsePasteboardGet("Pasteboard text:");
    CHECK(bare.ok && bare.text.isEmpty());
    auto rejected = parsePasteboardGet("Error: " + secret);
    CHECK(!rejected.ok && rejected.text.isEmpty());
    CHECK(!parsePasteboardGet("not a pasteboard").ok);
    CHECK(parsePasteboardSet("Pasteboard text set successfully.\n", 0));
    CHECK(!parsePasteboardSet("Error: " + secret, 0));
    CHECK(!parsePasteboardSet("Pasteboard text set successfully.", 1));
    CHECK(parsePasteboardClear("Pasteboard text cleared successfully.\n", 0));
    CHECK(!parsePasteboardClear("", 0));
    CHECK(!parsePasteboardClear("Error: unsupported", 0));
    CHECK(!parsePasteboardClear("", 1));
    CHECK(pasteboardQuote("a b'c\n中") == "'a b'\\''c\n中'");
    CHECK(pasteboardQuote("'") == "''\\'''");
    CHECK(pasteboardGetArgs() == QStringList({"shell", "testhelper", "get-pastedata"}));
    CHECK(pasteboardClearArgs() == QStringList({"shell", "testhelper", "clear-pastedata"}));
    CHECK(pasteboardSetArgs("a b'c") == QStringList({"shell", "testhelper", "set-pastedata", "'a b'\\''c'"}));
    for (const auto &note : {clipUnsupportedNote(), clipReadyNote(), clipEnableRefusedNote(), clipBaselineNote(),
                             clipSyncStartedNote(), clipSyncFailedNote(), clipSyncTooLongNote(),
                             clipSendNote(ClipSend::Empty), clipSendNote(ClipSend::TooLong),
                             clipSendNote(ClipSend::NotReady), clipSendNote(ClipSend::Ok), clipAcceptedNote()})
        CHECK(!note.contains(secret));
    CHECK(clipUnsupportedNote().contains("不显示") && clipUnsupportedNote().contains("Windows"));
    CHECK(clipReadyNote().contains("30000") && clipReadyNote().contains("128"));
    CHECK(clipSyncTooLongNote().contains("30000") && clipSyncTooLongNote().contains("32767"));
    CHECK(clipSyncStartedNote().contains("已开始") && !clipSyncStartedNote().contains("成功"));
    CHECK(clipSyncFailedNote().contains("testhelper") && !clipSyncFailedNote().contains("Error:"));
    CHECK(decideClipSend(false, 0) == ClipSend::NotReady);
    CHECK(decideClipSend(false, 3) == ClipSend::NotReady);
    CHECK(decideClipSend(true, 0) == ClipSend::Empty);
    CHECK(decideClipSend(true, -1) == ClipSend::Empty);
    CHECK(decideClipSend(true, 4096) == ClipSend::Ok);
    CHECK(decideClipSend(true, 4097) == ClipSend::TooLong);
    for (const auto &note : {clipUnsupportedNote(), clipSendNote(ClipSend::Empty), clipSendNote(ClipSend::TooLong),
                             clipSendNote(ClipSend::NotReady), clipSendNote(ClipSend::Ok), clipAcceptedNote()})
        CHECK(!note.contains(secret));
    CHECK(clipAcceptedNote().contains("不是手机剪贴板"));
    CHECK(clipSendNote(ClipSend::Empty).contains("没有文本"));
    CHECK(clipSendNote(ClipSend::TooLong).contains("4096"));
    CHECK(clipSendNote(ClipSend::NotReady).contains("未输入"));

    // The fake hdc programs below require a POSIX shell.
#ifdef Q_OS_UNIX
    QTemporaryDir fakeRoot;
    CHECK(fakeRoot.isValid());
    const auto argFile = fakeRoot.filePath("argv.bin");
    const auto helper = fakeRoot.filePath("hdc-fake.sh");
    const auto broken = fakeRoot.filePath("hdc-fail.sh");
    const auto slow = fakeRoot.filePath("hdc-slow.sh");
    auto plant = [](const QString &path, const QString &body) {
        QFile file(path);
        CHECK(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        const auto bytes = body.toUtf8();
        CHECK(file.write(bytes) == bytes.size());
        file.close();
        CHECK(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
    };
    plant(helper, QString("#!/bin/sh\nprintf '%s\\0' \"$@\" > '%1'\n"
                          "cmd=\ntake=0\nfor arg in \"$@\"; do\n"
                          "  if [ \"$take\" -eq 1 ]; then cmd=$arg; break; fi\n"
                          "  if [ \"$arg\" = testhelper ]; then take=1; fi\ndone\n"
                          "if [ \"$cmd\" = get-pastedata ]; then printf 'Pasteboard text: %2\\n'; exit 0; fi\n"
                          "if [ \"$cmd\" = set-pastedata ]; then printf 'Pasteboard text set successfully.\\n'; exit 0; fi\n"
                          "if [ \"$cmd\" = clear-pastedata ]; then printf 'Pasteboard text cleared successfully.\\n'; exit 0; fi\n"
                          "printf 'Error: Operation is not supported.\\n'\nexit 1\n").arg(argFile, secret));
    plant(broken, "#!/bin/sh\nprintf 'Error: " + secret + "\\n'\nexit 1\n");
    plant(slow, "#!/bin/sh\nsleep 2\nprintf 'Pasteboard text: hidden\\n'\n");
    clipLogs.clear();
    const auto previous = qInstallMessageHandler(rememberClipLog);
    PasteboardClient client;
    client.setProgram(helper, {"-t", "fictional"});
    auto finish = [](QEventLoop *loop, QTimer *timer) {
        timer->stop();
        loop->quit();
    };
    {
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        bool ok = false;
        client.onFetch = [&](quint64 token, bool good, QString text) {
            ok = token == 1 && good && text == secret;
            finish(&loop, &timer);
        };
        timer.start(3000);
        client.fetch(1);
        loop.exec();
        CHECK(ok);
        QFile recorded(argFile);
        CHECK(recorded.open(QIODevice::ReadOnly));
        const auto argv = recorded.readAll();
        recorded.close();
        CHECK(argv.startsWith("-t"));
        CHECK(argv.contains("fictional"));
        CHECK(argv.contains("get-pastedata"));
    }
    const QString shaped = "a b'中";
    {
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        bool ok = false;
        client.onStore = [&](quint64 token, bool good) {
            ok = token == 2 && good;
            finish(&loop, &timer);
        };
        timer.start(3000);
        client.store(shaped, 2);
        loop.exec();
        CHECK(ok);
        QFile recorded(argFile);
        CHECK(recorded.open(QIODevice::ReadOnly));
        CHECK(recorded.readAll().contains(pasteboardQuote(shaped).toUtf8()));
        recorded.close();
    }
    {
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        bool ok = false;
        client.onStore = [&](quint64 token, bool good) {
            ok = token == 3 && good;
            finish(&loop, &timer);
        };
        timer.start(3000);
        client.store(QString(), 3);
        loop.exec();
        CHECK(ok);
        QFile recorded(argFile);
        CHECK(recorded.open(QIODevice::ReadOnly));
        CHECK(recorded.readAll().contains("clear-pastedata"));
        recorded.close();
    }
    client.setProgram(broken, {"-t", "fictional"});
    {
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        bool rejectedClean = false;
        client.onFetch = [&](quint64, bool good, QString text) {
            rejectedClean = !good && text.isEmpty();
            finish(&loop, &timer);
        };
        timer.start(3000);
        client.fetch(4);
        loop.exec();
        CHECK(rejectedClean);
    }
    client.setProgram(slow, {});
    {
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        bool delivered = false;
        client.onFetch = [&](quint64, bool, QString) { delivered = true; };
        timer.start(500);
        client.fetch(5);
        QTimer::singleShot(40, &client, [&] { client.stop(); });
        loop.exec();
        CHECK(!delivered);
    }
    qInstallMessageHandler(previous);
    for (const auto &line : clipLogs) CHECK(!line.contains(secret));
#endif
    Device idle;
    QString idleNote;
    idle.note = [&](QString msg) { idleNote = msg; };
    bool sawPull = false;
    idle.clipFetched = [&](quint64 token, bool good, QString text) {
        sawPull = token == 7 && !good && text.isEmpty();
    };
    idle.pullClipboard(7);
    CHECK(sawPull);
    int pushes = 0;
    idle.clipStored = [&](quint64 token, bool good) {
        ++pushes;
        CHECK(token == 8 && !good);
    };
    idle.pushClipboard(secret, 8);
    CHECK(pushes == 1);
    idle.pushClipboard(QString(clipSyncMax + 1, QChar('q')), 9);
    CHECK(pushes == 1);
    CHECK(!idleNote.contains(secret));

    QTemporaryDir media;
    CHECK(media.isValid());
    QString err;
    CHECK(!saveFrame(QImage(), media.path(), nullptr, &err));
    CHECK(err.contains("尚无画面"));
    QImage red(8, 8, QImage::Format_RGB32);
    red.fill(QColor(220, 10, 10));
    QString png;
    if (!saveFrame(red, media.path(), &png, &err)) qFatal("png %s", qPrintable(err));
    QImage roundtrip(png);
    CHECK(!roundtrip.isNull());
    CHECK(roundtrip.pixelColor(3, 3).red() > 200);
    CHECK(roundtrip.pixelColor(3, 3).blue() < 40);
    QFile blocker(media.filePath("blocked"));
    CHECK(blocker.open(QIODevice::WriteOnly));
    blocker.write("x");
    blocker.close();
    Recorder blocked;
    CHECK(!blocked.start(blocker.fileName(), &err));
    CHECK(err.contains("目录"));
    Recorder emptyRec;
    CHECK(emptyRec.start(media.path(), &err));
    auto emptyPath = emptyRec.path();
    CHECK(!emptyRec.finish(&err));
    CHECK(err.contains("没有可写入"));
    CHECK(!QFileInfo::exists(emptyPath));
    auto cut = sample.indexOf(QByteArray::fromHex("0000000141"));
    CHECK(cut > 0);
    Recorder partial;
    CHECK(partial.start(media.path(), &err));
    partial.push(QByteArrayView(sample).first(cut));
    CHECK(partial.finish(&err));
    CHECK(err.isEmpty());
    auto partialMovie = loadMovie(partial.path());
    CHECK(partialMovie.width == 64 && partialMovie.height == 64 && partialMovie.samples == 1);
    expectFrames(partialMovie.annexB, 1);
    Recorder late;
    CHECK(late.start(media.path(), &err));
    late.push(QByteArrayView(sample).sliced(cut));
    CHECK(!late.finish(&err));
    CHECK(err.contains("没有可写入"));
    Recorder full;
    CHECK(full.start(media.path(), &err));
    full.push(sample);
    if (!full.finish(&err)) qFatal("finish %s", qPrintable(err));
    auto movie = loadMovie(full.path());
    CHECK(movie.width == 64 && movie.height == 64 && movie.samples == 4);
    expectFrames(movie.annexB, 4);
    probeMovie(full.path());

    QTemporaryDir videos;
    CHECK(videos.isValid());
    QWebSocketServer recWs("rec", QWebSocketServer::NonSecureMode);
    CHECK(recWs.listen(QHostAddress::LocalHost));
    Device recDevice;
    recDevice.opt.ws = recWs.serverPort();
    recDevice.status = [](QString) {};
    QString savedNote;
    recDevice.note = [&](QString msg) {
        if (msg.contains("录像已保存") || msg.contains("未能") || msg.contains("没有可写入")) {
            savedNote = msg;
            app.quit();
        }
    };
    QWebSocket *recPeer = nullptr;
    bool recOnce = false, requestedSync = false;
    QObject::connect(&recWs, &QWebSocketServer::newConnection, [&] {
        recPeer = recWs.nextPendingConnection();
        QObject::connect(recPeer, &QWebSocket::textMessageReceived, &app, [&](QString message) {
            if (message == R"({"type":"requestIDR"})") {
                requestedSync = true;
                recPeer->sendBinaryMessage(packet(sample));
                QTimer::singleShot(40, recPeer, [peer=recPeer] { peer->close(); });
            } else if (message == R"({"type":"start"})") {
                recPeer->sendBinaryMessage(packet(sample));
            }
        });
    });
    recDevice.frame = [&](QImage image) {
        CHECK(image.size() == QSize(64, 64));
        CHECK(image.pixelColor(31, 31).blue() > 235);
        if (recOnce) return;
        recOnce = true;
        recDevice.startRecording(videos.path());
    };
    recDevice.start();
    deadline.start(3000);
    app.exec();
    deadline.stop();
    recDevice.stop();
    CHECK(requestedSync);
    if (!savedNote.contains("录像已保存")) qFatal("recording: %s", qPrintable(savedNote));
    CHECK(savedNote.contains("连接已结束"));
    auto videoPath = savedNote.mid(savedNote.indexOf(QString("：")) + 1);
    CHECK(QFileInfo(videoPath).size() > 100);
    auto recorded = loadMovie(videoPath);
    CHECK(recorded.width == 64 && recorded.height == 64 && recorded.samples == 4);
    expectFrames(recorded.annexB, 4);

    QWebSocketServer keyWs("keys", QWebSocketServer::NonSecureMode);
    QTcpServer keyCtl;
    CHECK(keyWs.listen(QHostAddress::LocalHost));
    CHECK(keyCtl.listen(QHostAddress::LocalHost));
    Device keyDevice;
    keyDevice.opt.ws = keyWs.serverPort();
    keyDevice.opt.control = keyCtl.serverPort();
    keyDevice.status = [](QString) {};
    QStringList keyNotes;
    int accepted = 0;
    keyDevice.note = [&](QString msg) {
        keyNotes << msg;
        if (msg.contains("设备已接受") && ++accepted >= 3) app.quit();
    };
    QByteArray keyWire, pending;
    bool framed = false, created = false, fired = false;
    auto fire = [&] {
        if (fired || !framed || !created) return;
        fired = true;
        keyDevice.command("back");
        keyDevice.command("home");
        keyDevice.inputClipboard(secret);
    };
    QObject::connect(&keyWs, &QWebSocketServer::newConnection, [&] {
        auto peer = keyWs.nextPendingConnection();
        QObject::connect(peer, &QWebSocket::textMessageReceived, &app, [&, peer](QString) {
            peer->sendBinaryMessage(packet(sample));
        });
    });
    QObject::connect(&keyCtl, &QTcpServer::newConnection, [&] {
        auto peer = keyCtl.nextPendingConnection();
        QObject::connect(peer, &QTcpSocket::readyRead, &app, [&, peer] {
            auto chunk = peer->readAll();
            keyWire += chunk;
            pending += chunk;
            replyRpc(&pending, peer);
            if (!created && keyWire.contains("Driver.create")) {
                created = true;
                QTimer::singleShot(80, &app, fire);
            }
        });
    });
    keyDevice.frame = [&](QImage) {
        framed = true;
        QTimer::singleShot(80, &app, fire);
    };
    keyDevice.start();
    deadline.start(3000);
    app.exec();
    deadline.stop();
    keyDevice.stop();
    CHECK(accepted >= 3);
    CHECK(keyWire.contains(secret.toUtf8()));
    CHECK(keyWire.contains("Driver.pressBack"));
    CHECK(keyWire.contains("Driver.triggerKey"));
    CHECK(keyWire.contains("\"args\":[1]"));
    bool sawBack = false, sawHome = false, sawClip = false;
    for (const auto &msg : keyNotes) {
        CHECK(!msg.contains(secret));
        if (msg.contains("设备已接受返回")) sawBack = true;
        if (msg.contains("设备已接受主页")) sawHome = true;
        if (msg.contains("不是手机剪贴板")) sawClip = true;
    }
    CHECK(sawBack && sawHome && sawClip);
    QString after;
    keyDevice.note = [&](QString msg) { after = msg; };
    keyDevice.command("back");
    CHECK(after.contains("未发送") && !after.contains(secret));
    keyDevice.inputClipboard(secret);
    CHECK(after.contains("未输入") && !after.contains(secret));

    qInfo() << "Framing, FFmpeg, loopback, touch, input, gRPC, shortcuts, clipboard, testhelper and recording passed";
}
