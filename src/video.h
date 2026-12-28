#pragma once
#include "wire.h"
#include <QImage>
#include <QObject>
#include <memory>

namespace hos {
struct SurfaceFrame {
    std::shared_ptr<void> buffer;
    QSize size;
};
using SurfaceSink = std::function<void(SurfaceFrame)>;
using Frame = std::function<void(QImage)>;
class Decoder {
    struct State;
    std::unique_ptr<State> s;
public:
    Decoder();
    void setSurface(SurfaceSink sink);
    ~Decoder();
    bool push(QByteArrayView bytes, const Frame &frame);
    bool pushAccessUnit(QByteArrayView bytes, const Frame &frame);
    bool finish(const Frame &frame);
};

class Stream : public QObject {
public:
    Stream(Transport kind, quint16 port, Frame frame,
           std::function<void(QString)> failed,
           std::function<void(QByteArrayView)> media = {}, QObject *parent = nullptr, SurfaceSink surface = {},
           bool completeFrames = false);
    void requestKeyFrame();
private:
    std::function<void()> refresh;
    Packets packets;
    Decoder decoder;
    bool ended = false;
    bool received = false;
};
}
