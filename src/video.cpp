#include "video.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkProxy>
#include <QTimer>
#include <QWebSocket>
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

bool Decoder::finish(const Frame &frame) {
    return push({}, frame) && s->decode(nullptr, frame);
}

Stream::Stream(Transport kind, quint16 port, Frame frame,
               std::function<void(QString)> failed,
               std::function<void(QByteArrayView)> media, QObject *parent) : QObject(parent) {
    auto fail = [this, failed](QString why) {
        if (ended) return;
        ended = true;
        failed(why);
    };
    auto ingest = [this, kind, frame, fail, media](const QByteArray &bytes) {
        if (ended) return;
        bool ok = true;
        if (!packets.feed(kind, bytes, [&](QByteArrayView data) {
            if (media) media(data);
            if (ok) ok = decoder.push(data, [&](QImage img) {
                received = true;
                frame(std::move(img));
            });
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
        QTimer::singleShot(900, this, [this, ws] {
            if (!received && ws->isValid()) ws->sendTextMessage(R"({"type":"requestIDR"})");
        });
        ws->open(QUrl(QString("ws://127.0.0.1:%1/").arg(port)));
    } else {
        auto net = new QNetworkAccessManager(this);
        net->setProxy(QNetworkProxy::NoProxy);
        QNetworkRequest req(QUrl(QString("http://127.0.0.1:%1/ScrcpyService/onStart").arg(port)));
        req.setAttribute(QNetworkRequest::Http2DirectAttribute, true);
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/grpc");
        req.setRawHeader("te", "trailers");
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
