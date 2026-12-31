#pragma once
#include <QByteArray>
#include <QPoint>
#include <QList>
#include <QJsonArray>
#include <QJsonObject>
#include <functional>

namespace hos {
constexpr int maxPacket = 16 * 1024 * 1024;
enum class Transport { WebSocket, Grpc };
class Packets {
    QByteArray pending;
public:
    // False means a broken session. Do not try to guess the next frame boundary.
    bool feed(Transport mode, QByteArrayView data,
              const std::function<void(QByteArrayView)> &video);
};

// Hypium sends one newline-delimited JSON reply per request without echoing
// the request ID. Serialize requests to keep acknowledgements unambiguous.
class LineControl {
    struct Request { quint32 id; QByteArray line; bool move; };
    QList<Request> queue;
    QByteArray received;
    quint32 pending = 0;
public:
    bool enqueue(const QByteArray &packet, bool move = false);
    QByteArray take();
    quint32 current() const { return pending; }
    bool feed(const QByteArray &bytes, QJsonObject &reply);
};

QByteArray rpc(quint32 id, QString method, QJsonObject params);
// at is the text box to focus. Driver.inputText clicks it before typing, so it
// must not be the screen corner.
QByteArray driverCall(quint32 id, QString driver = {}, QString text = {}, QPoint at = {});
QByteArray driverApi(quint32 id, QString driver, QString api, QJsonArray args);
QByteArray gesture(quint32 id, const QString &action, QPoint pos);
}
