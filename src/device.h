#pragma once
#include "record.h"
#include "scroll.h"
#include "wire.h"
#include "video.h"
#include <QHash>
#include <QTcpSocket>
#include <functional>
class QTimer;

namespace hos { class PasteboardClient; }

namespace hos {
struct Options {
    QString hdc, serial, server, agent;
    quint16 ws = 0, grpc = 0, control = 0;
    bool managed = false;
    bool lineControl = false;
};
class Device : public QObject {
public:
    Options opt;
    std::function<void(QString)> status;
    std::function<void(QString)> note;
    std::function<void(bool)> recording;
    Frame frame;
    SurfaceSink surface;
    std::function<void(bool)> clipCapable;
    std::function<void(quint64, bool, QString)> clipFetched;
    std::function<void(quint64, bool)> clipStored;
    Device();
    void start();
    void touch(QString action, QPoint point);
    void scroll(QPoint at, QPoint delta, QSize screen);
    void stop();
    void input(QString text);
    void inputClipboard(QString text);
    void command(QString action);
    void startRecording(QString directory);
    void stopRecording();
    void pullClipboard(quint64 token);
    void pushClipboard(QString text, quint64 token);
    void stopClipboard();
private:
    QString run(QStringList args);
    quint16 forward(QString target);
    void begin(Transport mode);
    void cleanup();
    QStringList targetArgs;
    QList<QStringList> rules;
    Stream *stream = nullptr;
    QTcpSocket *socket = nullptr;
    quint32 nextId = 0;
    bool active = false;
    bool holding = false;
    QPoint last;
    // Last tap, not a drag. Text input clicks here instead of the screen corner.
    QPoint textAt;
    bool textAtSet = false;
    QPoint pressAt;
    bool pressMoved = false;
    ScrollTrace scrolling;
    QTimer *scrollIdle = nullptr;
    void releaseScroll();
    void sendScroll(const ScrollStep &step);
    Options original;
    quint64 generation = 0;
    quint32 handshake = 0;
    int retries = 0;
    QString driver;
    QByteArray responses;
    QHash<quint32, QString> waiting;
    Recorder recorder;
    QByteArray cachedSps, cachedPps;
    bool alive = false;
    PasteboardClient *paste = nullptr;
    void readControl();
    void handleReply(quint32 id, const QJsonObject &obj);
    void sendControl(const QByteArray &packet, bool move = false);
    void sendNext();
    LineControl lines;
    QString ownerSerial;
    QHash<QString,QString> owned;
    QHash<QString,QString> services();
    void startService(const QString &command, const QString &endpoint);
    void stopServices();
    void prepareManaged();
    void prepare();
    void recover(QString reason);
    void tell(QString message);
    void watch(quint32 id, QString label);
    void observe(QByteArrayView bytes);
    void finishRecording(bool userStop);
};
}
