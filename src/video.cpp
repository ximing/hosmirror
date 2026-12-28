#include "video.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <cstring>
#include <QNetworkProxy>
#include <QTimer>
#include <QWebSocket>
#ifdef Q_OS_MACOS
#include <CoreVideo/CoreVideo.h>
#endif
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libswscale/swscale.h>
}

namespace hos {
struct Decoder::State {
    const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_H264);
    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    AVCodecParserContext *parser = av_parser_init(AV_CODEC_ID_H264);
    AVPacket *packet = av_packet_alloc();
    AVFrame *image = av_frame_alloc();
    SwsContext *sws = nullptr;
    SurfaceSink surface;
    QByteArray headers;
    AVFrame *download = av_frame_alloc();
    // Prefer the platform decoder when FFmpeg and the GPU expose it.
    static AVPixelFormat select(AVCodecContext *ctx, const AVPixelFormat *choices) {
        for (auto p = choices; *p != AV_PIX_FMT_NONE; ++p) {
            if (*p == AV_PIX_FMT_VIDEOTOOLBOX || *p == AV_PIX_FMT_D3D11)
                return *p;
        }
        return avcodec_default_get_format(ctx, choices);
    }
    void enableHardware() {
#if defined(Q_OS_MACOS)
        constexpr auto type = AV_HWDEVICE_TYPE_VIDEOTOOLBOX;
#elif defined(Q_OS_WIN)
        constexpr auto type = AV_HWDEVICE_TYPE_D3D11VA;
#else
        constexpr auto type = AV_HWDEVICE_TYPE_NONE;
#endif
        if (type == AV_HWDEVICE_TYPE_NONE || qEnvironmentVariableIsSet("HOSMIRROR_SOFTWARE")) return;
        for (int i = 0; auto config = avcodec_get_hw_config(codec, i); ++i) {
            if (config->device_type != type ||
                !(config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX)) continue;
            if (av_hwdevice_ctx_create(&ctx->hw_device_ctx, type, nullptr, nullptr, 0) == 0)
                ctx->get_format = select;
            break;
        }
    }
    bool ok = false;
    State() {
        if (!codec || !ctx || !parser || !packet || !image || !download) return;
        enableHardware();
        ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;
        ctx->thread_count = 2;
        ctx->thread_type = FF_THREAD_SLICE;
        ctx->max_pixels = 4096 * 4096;
        ok = avcodec_open2(ctx, codec, nullptr) == 0;
    }
    ~State() {
        sws_freeContext(sws);
        av_frame_free(&image);
        av_frame_free(&download);
        av_packet_free(&packet);
        if (parser) av_parser_close(parser);
        avcodec_free_context(&ctx);
    }
    bool decode(const AVPacket *p, const Frame &frame) {
        if (avcodec_send_packet(ctx, p) < 0) return false;
        for (;;) {
            int ret = avcodec_receive_frame(ctx, image);
            if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) return true;
            if (ret < 0) return false;
#ifdef Q_OS_MACOS
            if (surface && image->format == AV_PIX_FMT_VIDEOTOOLBOX && image->data[3]) {
                auto buffer = reinterpret_cast<CVPixelBufferRef>(image->data[3]);
                std::shared_ptr<void> retained(CVPixelBufferRetain(buffer), [](void *p) {
                    CVPixelBufferRelease(static_cast<CVPixelBufferRef>(p));
                });
                surface({std::move(retained), {image->width, image->height}});
                continue;
            }
#endif
            auto source = image;
            if (image->hw_frames_ctx) {
                av_frame_unref(download);
                if (av_hwframe_transfer_data(download, image, 0) < 0) return false;
                source = download;
            }
            const int w = source->width, h = source->height;
            sws = sws_getCachedContext(sws, w, h, AVPixelFormat(source->format),
                w, h, AV_PIX_FMT_BGRA, SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
            QImage result(w, h, QImage::Format_RGB32);
            if (!sws || result.isNull()) return false;
            uint8_t *planes[] = {result.bits(), nullptr, nullptr, nullptr};
            int strides[] = {int(result.bytesPerLine()), 0, 0, 0};
            if (sws_scale(sws, source->data, source->linesize, 0, h, planes, strides) != h)
                return false;
            frame(std::move(result));
        }
    }
};

Decoder::Decoder() : s(std::make_unique<State>()) {}
Decoder::~Decoder() = default;
void Decoder::setSurface(SurfaceSink sink) { s->surface = std::move(sink); }

bool Decoder::push(QByteArrayView bytes, const Frame &frame) {
    if (!s->ok || bytes.size() > maxPacket) return false;
    QByteArray input(bytes.data(), bytes.size());
    input.append(AV_INPUT_BUFFER_PADDING_SIZE, char(0));
    int left = int(bytes.size());
    auto p = reinterpret_cast<const uint8_t *>(input.constData());
    do {
        int n = av_parser_parse2(s->parser, s->ctx, &s->packet->data, &s->packet->size,
                                 p, left, AV_NOPTS_VALUE, AV_NOPTS_VALUE, -1);
        if (n < 0 || (!n && left && !s->packet->size)) return false;
        if (s->packet->size && !s->decode(s->packet, frame)) return false;
        p += n;
        left -= n;
    } while (left);
    return true;
}

// The managed extension delivers one complete access unit per video message,
// with SPS/PPS sometimes sent separately. Waiting for the next start code
// adds a frame of latency and can stall forever on an unchanged screen.
bool Decoder::pushAccessUnit(QByteArrayView bytes, const Frame &frame) {
    if (!s->ok || bytes.size() + s->headers.size() > maxPacket) return false;
    bool picture = false;
    qsizetype offset = 0;
    while ((offset = bytes.indexOf(QByteArrayView("\0\0\1", 3), offset)) >= 0) {
        offset += 3;
        if (offset == bytes.size()) break;
        const auto type = bytes.at(offset) & 31;
        if (type == 1 || type == 5) { picture = true; break; }
    }
    if (!picture) {
        s->headers.append(bytes.data(), bytes.size());
        return true;
    }
    const int length = int(s->headers.size() + bytes.size());
    av_packet_unref(s->packet);
    if (av_new_packet(s->packet, length) < 0) return false;
    auto out = s->packet->data;
    if (!s->headers.isEmpty()) {
        memcpy(out, s->headers.constData(), s->headers.size());
        out += s->headers.size();
        s->headers.clear();
    }
    memcpy(out, bytes.data(), bytes.size());
    const auto ok = s->decode(s->packet, frame);
    av_packet_unref(s->packet);
    return ok;
}

bool Decoder::finish(const Frame &frame) {
    return push({}, frame) && s->decode(nullptr, frame);
}

void Stream::requestKeyFrame() {
    if (refresh && !ended) refresh();
}

Stream::Stream(Transport kind, quint16 port, Frame frame,
               std::function<void(QString)> failed,
               std::function<void(QByteArrayView)> media, QObject *parent, SurfaceSink surface, bool completeFrames) : QObject(parent) {
    if (surface) decoder.setSurface([this, surface](SurfaceFrame image) {
        received = true;
        surface(std::move(image));
    });
    auto fail = [this, failed](QString why) {
        if (ended) return;
        ended = true;
        failed(why);
    };
    auto ingest = [this, kind, frame, fail, media, completeFrames](const QByteArray &bytes) {
        if (ended) return;
        bool ok = true;
        if (!packets.feed(kind, bytes, [&](QByteArrayView data) {
            if (media) media(data);
            if (!received && qEnvironmentVariableIsSet("HOSMIRROR_DIAGNOSTICS"))
                qInfo() << "Initial H264 payload bytes" << data.size();
            if (!ok) return;
            auto deliver = [&](QImage img) {
                received = true;
                frame(std::move(img));
            };
            ok = completeFrames ? decoder.pushAccessUnit(data, deliver) : decoder.push(data, deliver);
        }) || !ok) fail("视频数据无效");
    };
    QTimer::singleShot(6000, this, [this, fail] {
        if (!received) fail("首帧超时");
    });
    if (kind == Transport::WebSocket) {
        auto ws = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
        ws->setProxy(QNetworkProxy::NoProxy);
        ws->setMaxAllowedIncomingMessageSize(maxPacket + 4);
        ws->setMaxAllowedIncomingFrameSize(maxPacket + 4);
        connect(ws, &QWebSocket::connected, this, [ws] {
            ws->sendTextMessage(R"({"type":"start"})");
        });
        connect(ws, &QWebSocket::binaryMessageReceived, this, ingest);
        connect(ws, &QWebSocket::errorOccurred, this, [ws, fail] { fail(ws->errorString()); });
        connect(ws, &QWebSocket::disconnected, this, [fail] { fail("投屏连接已断开"); });
        refresh = [ws] {
            if (ws->isValid()) ws->sendTextMessage(R"({"type":"requestIDR"})");
        };
        QTimer::singleShot(900, this, [this] { if (!received) requestKeyFrame(); });
        ws->open(QUrl(QString("ws://127.0.0.1:%1/").arg(port)));
    } else {
        auto net = new QNetworkAccessManager(this);
        net->setProxy(QNetworkProxy::NoProxy);
        QNetworkRequest req(QUrl(QString("http://127.0.0.1:%1/ScrcpyService/onStart").arg(port)));
        req.setAttribute(QNetworkRequest::Http2DirectAttribute, true);
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/grpc");
        req.setRawHeader("te", "trailers");
        req.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
        if (completeFrames) {
            auto idr = req;
            idr.setUrl(req.url().resolved(QUrl("onRequestIDRFrame")));
            idr.setTransferTimeout(2000);
            refresh = [net, idr] {
                auto reply = net->post(idr, QByteArray(5, char(0)));
                QObject::connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
            };
        }
        auto reply = net->post(req, QByteArray(5, char(0)));
        connect(reply, &QIODevice::readyRead, this, [reply, ingest] {
            while (reply->bytesAvailable() > 0) ingest(reply->read(65536));
        });
        connect(reply, &QNetworkReply::finished, this, [reply, fail] {
            fail(reply->errorString());
        });
    }
}
}
