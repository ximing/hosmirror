#pragma once
#include "wire.h"
#include <QImage>
#include <QObject>
#include <memory>

namespace hos {
using Frame = std::function<void(QImage)>;
class Decoder {
    struct State;
    std::unique_ptr<State> s;
public:
    Decoder();
    ~Decoder();
    bool push(QByteArrayView bytes, const Frame &frame);
    bool finish(const Frame &frame);
};

class Stream : public QObject {
public:
    Stream(Transport kind, quint16 port, Frame frame,
           std::function<void(QString)> failed,
           std::function<void(QByteArrayView)> media = {}, QObject *parent = nullptr);
private:
    Packets packets;
    Decoder decoder;
    bool ended = false;
    bool received = false;
};
}
