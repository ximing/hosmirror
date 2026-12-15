#pragma once
#include <QByteArray>
#include <QPoint>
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
QByteArray rpc(quint32 id, QString method, QJsonObject params);
QByteArray driverCall(quint32 id, QString driver = {}, QString text = {});
QByteArray gesture(quint32 id, const QString &action, QPoint pos);
}
