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


bool LineControl::enqueue(const QByteArray &packet, bool move) {
    static const QByteArray head("_uitestkit_rpc_message_head_"), tail("_uitestkit_rpc_message_tail_");
    if (packet.size() < head.size()+8+tail.size() || !packet.startsWith(head) || !packet.endsWith(tail)) return false;
    auto id = qFromBigEndian<quint32>(packet.constData()+head.size());
    auto length = qFromBigEndian<quint32>(packet.constData()+head.size()+4);
    if (!id || length != packet.size()-head.size()-8-tail.size()) return false;
    auto doc = QJsonDocument::fromJson(packet.mid(head.size()+8, length));
    if (!doc.isObject()) return false;
    auto request = doc.object();
    request.insert("request_id", QString::number(id));
    Request item{id, QJsonDocument(request).toJson(QJsonDocument::Compact)+'\n', move};
    if (move && !queue.isEmpty() && queue.last().move) queue.last() = std::move(item);
    else if (queue.size() >= 128) return false;
    else queue.append(std::move(item));
    return true;
}

QByteArray LineControl::take() {
    if (pending || queue.isEmpty()) return {};
    auto item = queue.takeFirst();
    pending = item.id;
    return item.line;
}

bool LineControl::feed(const QByteArray &bytes, QJsonObject &reply) {
    if (!pending || received.size()+bytes.size() > 1024*1024) return false;
    received += bytes;
    auto end = received.indexOf('\n');
    if (end < 0) return true;
    if (end != received.size()-1) return false;
    auto doc = QJsonDocument::fromJson(received);
    if (!doc.isObject()) return false;
    reply = doc.object();
    received.clear();
    pending = 0;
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

namespace {
bool onlySpace(const QString &text) {
    if (text.isEmpty()) return false;
    for (const auto &ch : text) if (!ch.isSpace()) return false;
    return true;
}
}

QByteArray driverCall(quint32 id, QString driver, QString text, QPoint at) {
    QJsonArray args;
    if (!driver.isEmpty()) {
        // addition moves the caret to the end after the click. Without it the
        // next paste lands at the click, which is the start of a Douyin field.
        // A space typed as a key is page-down on a WeChat conversation list,
        // so a space is pasted instead.
        QJsonObject mode{{"addition", true}};
        if (onlySpace(text)) mode.insert("paste", true);
        args = QJsonArray{QJsonObject{{"x", at.x()}, {"y", at.y()}}, text, mode};
    }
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
