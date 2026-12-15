#include "device.h"
#include <QCoreApplication>
#include <QTimer>
#include <QTcpServer>
#include <QWebSocketServer>
#include <QWebSocket>
#include <QtEndian>

#define CHECK(expr) do { if (!(expr)) qFatal("%d: %s", __LINE__, #expr); } while(false)

using namespace hos;
static QByteArray packet(QByteArray data) {
    QByteArray prefix(4, 0);
    qToBigEndian(quint32(data.size()), prefix.data());
    return prefix + data;
}
static QByteArray field(int num, QByteArray data) {
    CHECK(data.size() < 128);
    return QByteArray(1, char(num * 8 + 2)) + char(data.size()) + data;
}
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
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
    qInfo() << "Framing, FFmpeg, loopback WebSocket, touch, input and gRPC fallback passed";
}
