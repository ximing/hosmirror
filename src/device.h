#pragma once
#include "video.h"
#include <QTcpSocket>

namespace hos {
struct Options {
    QString hdc, serial, server, agent;
    quint16 ws = 0, grpc = 0, control = 0;
};
class Device : public QObject {
public:
    Options opt;
    std::function<void(QString)> status;
    Frame frame;
    void start();
    void touch(QString action, QPoint point);
    void stop();
    void input(QString text);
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
    Options original;
    quint64 generation = 0;
    quint32 handshake = 0;
    int retries = 0;
    QString driver;
    QByteArray responses;
    void readControl();
    void prepare();
    void recover(QString reason);
};
}
