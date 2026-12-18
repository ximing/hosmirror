#pragma once
#include <QByteArray>
#include <QFile>
#include <QImage>
#include <QString>

namespace hos {
struct Movie {
    QByteArray annexB;
    int width = 0;
    int height = 0;
    int samples = 0;
};

// Remux the mirrored H.264 annex-B stream into a fragmented MP4.
// Timestamps follow local arrival, because the cast protocol has no PTS.
class Recorder {
public:
    bool start(const QString &directory, QString *error);
    void prime(const QByteArray &sps, const QByteArray &pps);
    void push(QByteArrayView annexB);
    bool finish(QString *error);
    bool active() const { return open; }
    QString path() const { return path_; }
    QString error() const { return error_; }
private:
    bool open = false;
    bool sawSync = false;
    bool header = false;
    int samples = 0;
    int sequence = 1;
    quint64 decodeTime = 0;
    qint64 lastMs = 0;
    int width = 0;
    int height = 0;
    QString path_;
    QString error_;
    QByteArray sps, pps;
    QFile file;
    bool writeHeader();
    bool writeSample(const QByteArray &avcc, bool sync);
    void fail(const QString &message);
};

void parameterSets(QByteArrayView annexB, QByteArray *sps, QByteArray *pps);
bool readMovie(const QString &path, Movie *movie, QString *error);
bool saveFrame(const QImage &image, const QString &directory, QString *saved, QString *error);
}
