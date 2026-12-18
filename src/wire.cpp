#include "wire.h"
#include <QtEndian>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <span>

namespace hos {
namespace {
bool varint(QByteArrayView &in, quint64 &n) {
    n = 0;
    for (int shift = 0; shift < 64 && !in.isEmpty(); shift += 7) {
        const auto b = quint8(in.front());
        in = in.sliced(1);
        if (shift == 63 && b > 1) return false;
        n |= quint64(b & 127) << shift;
        if (b < 128) return true;
    }
    return false;
}

// The gRPC response embeds H.264 bytes in payload map entries, fields 3/2/5.
bool extract(QByteArrayView in, std::span<const int> path,
             const std::function<void(QByteArrayView)> &video) {
    while (!in.isEmpty()) {
        quint64 tag, n;
        if (!varint(in, tag) || tag < 8 || tag > 0xffffffff) return false;
        switch (tag & 7) {
        case 0:
            if (!varint(in, n)) return false;
            continue;
        case 1: n = 8; break;
        case 2: if (!varint(in, n)) return false; break;
        case 5: n = 4; break;
        default: return false;
        }
        if (n > quint64(in.size())) return false;
        if ((tag & 7) == 2 && int(tag >> 3) == path.front()) {
            auto value = in.first(qsizetype(n));
            if (path.size() > 1) {
                if (!extract(value, path.subspan(1), video)) return false;
            } else if (n) video(value);
        }
        in = in.sliced(qsizetype(n));
    }
    return true;
}
}

bool Packets::feed(Transport mode, QByteArrayView data,
                   const std::function<void(QByteArrayView)> &video) {
    const int header = mode == Transport::Grpc ? 5 : 4;
    if (data.size() > maxPacket + header) return false;
    pending.append(data.data(), data.size());
    QByteArrayView in(pending);
    while (in.size() >= header) {
        if (header == 5 && in.front() != 0) return false;
        auto n = qFromBigEndian<quint32>(in.data() + header - 4);
        if (n > maxPacket) return false;
        if (in.size() - header < n) break;
        const auto body = in.sliced(header, n);
        if (header == 5) {
            constexpr int path[] = {3, 2, 5};
            if (!extract(body, path, video)) return false;
        } else if (n) video(body);
        in = in.sliced(header + n);
    }
    pending.remove(0, pending.size() - in.size());
    return true;
}

QByteArray gesture(quint32 id, const QString &action, QPoint pos) {
    QJsonObject args{{"x", pos.x()}, {"y", pos.y()}};
    QJsonObject params{{"api", action}, {"args", args}};
    return rpc(id, "Gestures", params);
}

QByteArray driverApi(quint32 id, QString driver, QString api, QJsonArray args) {
    return rpc(id, "callHypiumApi", {
        {"api", api}, {"this", driver}, {"args", args}, {"message_type", "hypium"}});
}

QByteArray driverCall(quint32 id, QString driver, QString text) {
    QJsonArray args;
    if (!driver.isEmpty()) args = QJsonArray{QJsonObject{{"x", 0}, {"y", 0}}, text};
    return rpc(id, "callHypiumApi", {
        {"api", driver.isEmpty() ? "Driver.create" : "Driver.inputText"},
        {"this", driver.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(driver)},
        {"args", args}, {"message_type", "hypium"}});
}

QByteArray rpc(quint32 id, QString method, QJsonObject params) {
    QJsonObject message{{"module", "com.ohos.devicetest.hypiumApiHelper"},
                        {"method", method}, {"params", params}};
    auto json = QJsonDocument(message).toJson(QJsonDocument::Compact);
    QByteArray prefix(8, 0);
    qToBigEndian(id, prefix.data());
    qToBigEndian(quint32(json.size()), prefix.data() + 4);
    return "_uitestkit_rpc_message_head_" + prefix + json + "_uitestkit_rpc_message_tail_";
}
}
