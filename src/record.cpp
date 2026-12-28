#include "record.h"
#include <algorithm>
#include <functional>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QtEndian>

namespace hos {
namespace {
struct Bits {
    const uchar *p;
    int bytes;
    int bit = 0;
    bool ok = true;
    uint32_t u(int n) {
        uint32_t v = 0;
        for (int i = 0; i < n; ++i) {
            int pos = bit++;
            if (pos / 8 >= bytes) { ok = false; return 0; }
            v = (v << 1) | ((p[pos / 8] >> (7 - pos % 8)) & 1);
        }
        return v;
    }
    uint32_t ue() {
        int zeros = 0;
        while (ok && !u(1)) if (++zeros > 31) { ok = false; return 0; }
        if (!ok) return 0;
        return zeros ? ((1u << zeros) - 1 + u(zeros)) : 0;
    }
    int se() {
        auto v = ue();
        return (v & 1) ? int((v + 1) / 2) : -int(v / 2);
    }
};

QByteArray rbsp(const QByteArray &nal) {
    QByteArray out;
    for (int i = 1; i < nal.size(); ++i) {
        if (i + 2 < nal.size() && uchar(nal[i]) == 0 && uchar(nal[i + 1]) == 0 && uchar(nal[i + 2]) == 3) {
            out.append('\0');
            out.append('\0');
            i += 2;
            continue;
        }
        out.append(nal[i]);
    }
    return out;
}

void skipScaling(Bits &b, int size) {
    int last = 8, next = 8;
    for (int i = 0; i < size && b.ok; ++i) {
        if (next) next = (last + b.se() + 256) % 256;
        last = next ? next : last;
    }
}

bool parseSps(const QByteArray &nal, int *width, int *height) {
    auto body = rbsp(nal);
    if (body.size() < 4) return false;
    Bits b{reinterpret_cast<const uchar *>(body.constData()), int(body.size())};
    auto profile = b.u(8);
    b.u(8);
    b.u(8);
    b.ue();
    int chroma = 1;
    const int high[] = {100, 110, 122, 244, 44, 83, 86, 118, 128, 138, 139, 134, 135};
    if (std::find(std::begin(high), std::end(high), int(profile)) != std::end(high)) {
        chroma = int(b.ue());
        if (chroma == 3) b.u(1);
        b.ue();
        b.ue();
        b.u(1);
        if (b.u(1)) {
            int count = chroma != 3 ? 8 : 12;
            for (int i = 0; i < count && b.ok; ++i)
                if (b.u(1)) skipScaling(b, i < 6 ? 16 : 64);
        }
    }
    b.ue();
    auto poc = b.ue();
    if (!poc) b.ue();
    else if (poc == 1) {
        b.u(1);
        b.se();
        b.se();
        auto cycles = b.ue();
        for (uint32_t i = 0; i < cycles && b.ok; ++i) b.se();
    }
    b.ue();
    b.u(1);
    auto widthMbs = b.ue() + 1;
    auto heightUnits = b.ue() + 1;
    auto frameOnly = b.u(1);
    if (!frameOnly) b.u(1);
    b.u(1);
    int cropL = 0, cropR = 0, cropT = 0, cropB = 0;
    if (b.u(1)) { cropL = int(b.ue()); cropR = int(b.ue()); cropT = int(b.ue()); cropB = int(b.ue()); }
    if (!b.ok || !widthMbs || !heightUnits) return false;
    int unitX = 1, unitY = 2 - int(frameOnly);
    if (chroma == 1) { unitX = 2; unitY = 2 * unitY; }
    else if (chroma == 2) unitX = 2;
    *width = int(widthMbs) * 16 - (cropL + cropR) * unitX;
    *height = int(heightUnits) * 16 * (frameOnly ? 1 : 2) - (cropT + cropB) * unitY;
    return *width > 0 && *height > 0 && *width <= 4096 && *height <= 4096;
}

// Walk Annex B in place. During normal playback only the small SPS/PPS
// need to outlive the video packet; a full slice can be hundreds of KiB.
template<typename Visit>
void visitNals(QByteArrayView bytes, Visit visit) {
    qsizetype start = -1;
    qsizetype pos = 0;
    while ((pos = bytes.indexOf(QByteArrayView("\0\0\1", 3), pos)) >= 0) {
        qsizetype end = pos;
        if (end > 0 && bytes[end-1] == 0) --end;
        if (start >= 0 && end > start)
            visit(uchar(bytes[start]) & 31, bytes.sliced(start, end-start));
        pos += 3;
        start = pos;
    }
    if (start >= 0 && start < bytes.size())
        visit(uchar(bytes[start]) & 31, bytes.sliced(start));
}

struct Nal { int type; QByteArray data; };
QVector<Nal> splitNals(QByteArrayView in) {
    QVector<Nal> nals;
    visitNals(in, [&](int type, QByteArrayView data) {
        nals.push_back({type, QByteArray(data.data(), data.size())});
    });
    return nals;
}

struct Access { QVector<QByteArray> nals; bool sync = false; bool vcl = false; };
QVector<Access> group(const QVector<Nal> &nals, QByteArray *sps, QByteArray *pps) {
    QVector<Access> all;
    Access cur;
    auto flush = [&] {
        if (!cur.nals.isEmpty()) all << cur;
        cur = {};
    };
    for (const auto &nal : nals) {
        if (nal.type == 7) *sps = nal.data;
        if (nal.type == 8) *pps = nal.data;
        if (nal.type == 9 && !cur.nals.isEmpty()) flush();
        bool vcl = nal.type >= 1 && nal.type <= 5;
        if (vcl && cur.vcl) flush();
        cur.nals << nal.data;
        if (vcl) {
            cur.vcl = true;
            if (nal.type == 5) cur.sync = true;
        }
    }
    flush();
    return all;
}

QByteArray avccOf(const QVector<QByteArray> &nals) {
    QByteArray out;
    for (const auto &nal : nals) {
        char len[4];
        qToBigEndian(quint32(nal.size()), len);
        out.append(len, 4);
        out.append(nal);
    }
    return out;
}

struct Buf {
    QByteArray b;
    void u8(uint v) { b.append(char(v)); }
    void u16(uint v) { char p[2]; qToBigEndian(quint16(v), p); b.append(p, 2); }
    void u32(uint v) { char p[4]; qToBigEndian(quint32(v), p); b.append(p, 4); }
    void u64(quint64 v) { char p[8]; qToBigEndian(v, p); b.append(p, 8); }
    void cc(const char *s) { b.append(s, 4); }
    void raw(const QByteArray &a) { b.append(a); }
    void zeros(int n) { b.append(QByteArray(n, '\0')); }
    void ver(int version, quint32 flags) {
        u8(version);
        u8((flags >> 16) & 255);
        u8((flags >> 8) & 255);
        u8(flags & 255);
    }
    int begin(const char *type) { int at = b.size(); u32(0); cc(type); return at; }
    void end(int at) { qToBigEndian(quint32(b.size() - at), b.data() + at); }
};

QString allocateFile(const QString &directory, const QString &ext, QString *error) {
    auto set = [&](const QString &msg) { if (error) *error = msg; return QString(); };
    auto trimmed = directory.trimmed();
    if (trimmed.isEmpty()) return set("请先填写保存目录");
    QFileInfo info(trimmed);
    if (info.exists() && !info.isDir()) return set("保存路径不是目录");
    QDir dir(trimmed);
    if (!dir.exists() && !dir.mkpath(".")) return set("无法创建保存目录");
    auto stamp = QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
    for (int i = 0; i < 1000; ++i) {
        auto name = i ? QString("HosMirror-%1-%2%3").arg(stamp).arg(i).arg(ext)
                      : QString("HosMirror-%1%2").arg(stamp, ext);
        auto path = dir.filePath(name);
        if (!QFileInfo::exists(path)) return path;
    }
    return set("保存目录里无法分配文件名");
}

quint32 take32(const QByteArray &b, int at) {
    return qFromBigEndian<quint32>(b.constData() + at);
}
quint64 take64(const QByteArray &b, int at) {
    return qFromBigEndian<quint64>(b.constData() + at);
}
}

void parameterSets(QByteArrayView annexB, QByteArray *sps, QByteArray *pps) {
    visitNals(annexB, [=](int type, QByteArrayView data) {
        if (type == 7 && sps) *sps = QByteArray(data.data(), data.size());
        if (type == 8 && pps) *pps = QByteArray(data.data(), data.size());
    });
}

bool Recorder::start(const QString &directory, QString *error) {
    if (open) { if (error) *error = "已在录像"; return false; }
    QString err;
    auto path = allocateFile(directory, ".mp4", &err);
    if (path.isEmpty()) { if (error) *error = err; return false; }
    if (file.isOpen()) file.close();
    sawSync = header = false;
    samples = 0;
    sequence = 1;
    decodeTime = 0;
    lastMs = 0;
    width = height = 0;
    error_.clear();
    path_ = path;
    open = true;
    return true;
}

void Recorder::prime(const QByteArray &sequenceParameter, const QByteArray &pictureParameter) {
    if (!sequenceParameter.isEmpty()) sps = sequenceParameter;
    if (!pictureParameter.isEmpty()) pps = pictureParameter;
}

void Recorder::fail(const QString &message) {
    if (error_.isEmpty()) error_ = message;
}

bool Recorder::writeHeader() {
    if (sps.size() < 4 || pps.isEmpty() || !parseSps(sps, &width, &height)) {
        fail("无法从码流解析分辨率，已停止录像");
        return false;
    }
    file.setFileName(path_);
    if (!file.open(QIODevice::WriteOnly)) { fail("无法创建录像文件"); return false; }
    Buf w;
    int ftyp = w.begin("ftyp");
    w.cc("isom");
    w.u32(0x200);
    w.cc("isom");
    w.cc("iso6");
    w.cc("mp41");
    w.end(ftyp);
    int moov = w.begin("moov");
    int mvhd = w.begin("mvhd");
    w.ver(0, 0);
    w.u32(0); w.u32(0); w.u32(60000); w.u32(0);
    w.u32(0x00010000); w.u16(0x0100); w.u16(0); w.zeros(8);
    w.u32(0x10000); w.u32(0); w.u32(0);
    w.u32(0); w.u32(0x10000); w.u32(0);
    w.u32(0); w.u32(0); w.u32(0x40000000);
    w.zeros(24); w.u32(2);
    w.end(mvhd);
    int trak = w.begin("trak");
    int tkhd = w.begin("tkhd");
    w.ver(0, 3);
    w.u32(0); w.u32(0); w.u32(1); w.u32(0); w.u32(0);
    w.zeros(8); w.u16(0); w.u16(0); w.u16(0); w.u16(0);
    w.u32(0x10000); w.u32(0); w.u32(0);
    w.u32(0); w.u32(0x10000); w.u32(0);
    w.u32(0); w.u32(0); w.u32(0x40000000);
    w.u32(quint32(width) << 16); w.u32(quint32(height) << 16);
    w.end(tkhd);
    int mdia = w.begin("mdia");
    int mdhd = w.begin("mdhd");
    w.ver(0, 0); w.u32(0); w.u32(0); w.u32(60000); w.u32(0); w.u16(0x55C4); w.u16(0);
    w.end(mdhd);
    int hdlr = w.begin("hdlr");
    w.ver(0, 0); w.u32(0); w.cc("vide"); w.zeros(12); w.raw(QByteArray("VideoHandler")); w.u8(0);
    w.end(hdlr);
    int minf = w.begin("minf");
    int vmhd = w.begin("vmhd");
    w.ver(0, 1); w.u16(0); w.zeros(6);
    w.end(vmhd);
    int dinf = w.begin("dinf");
    int dref = w.begin("dref");
    w.ver(0, 0); w.u32(1);
    int url = w.begin("url ");
    w.ver(0, 1);
    w.end(url); w.end(dref); w.end(dinf);
    int stbl = w.begin("stbl");
    int stsd = w.begin("stsd");
    w.ver(0, 0); w.u32(1);
    int avc1 = w.begin("avc1");
    w.zeros(6); w.u16(1); w.u16(0); w.u16(0); w.zeros(12);
    w.u16(width); w.u16(height);
    w.u32(0x00480000); w.u32(0x00480000); w.u32(0); w.u16(1); w.zeros(32); w.u16(0x18); w.u16(0xffff);
    int avcC = w.begin("avcC");
    w.u8(1); w.u8(uchar(sps[1])); w.u8(uchar(sps[2])); w.u8(uchar(sps[3]));
    w.u8(0xfc | 3); w.u8(0xe0 | 1); w.u16(sps.size()); w.raw(sps); w.u8(1); w.u16(pps.size()); w.raw(pps);
    w.end(avcC); w.end(avc1); w.end(stsd);
    for (auto type : {"stts", "stsc", "stco"}) {
        int box = w.begin(type); w.ver(0, 0); w.u32(0); w.end(box);
    }
    int stsz = w.begin("stsz"); w.ver(0, 0); w.u32(0); w.u32(0); w.end(stsz);
    w.end(stbl); w.end(minf); w.end(mdia); w.end(trak);
    int mvex = w.begin("mvex");
    int trex = w.begin("trex");
    w.ver(0, 0); w.u32(1); w.u32(1); w.u32(960); w.u32(0); w.u32(0);
    w.end(trex); w.end(mvex); w.end(moov);
    if (file.write(w.b) != w.b.size()) { fail("录像写入失败"); return false; }
    header = true;
    return true;
}

bool Recorder::writeSample(const QByteArray &sample, bool sync) {
    auto now = QDateTime::currentMSecsSinceEpoch();
    qint64 delta = lastMs ? now - lastMs : 16;
    lastMs = now;
    if (delta < 16) delta = 16;
    if (delta > 5000) delta = 5000;
    auto duration = quint32(delta * 60);
    Buf w;
    int moof = w.begin("moof");
    int mfhd = w.begin("mfhd"); w.ver(0, 0); w.u32(sequence); w.end(mfhd);
    int traf = w.begin("traf");
    int tfhd = w.begin("tfhd"); w.ver(0, 0x020000); w.u32(1); w.end(tfhd);
    int tfdt = w.begin("tfdt"); w.ver(1, 0); w.u64(decodeTime); w.end(tfdt);
    int trun = w.begin("trun");
    w.ver(0, 0x701); w.u32(1);
    int offsetAt = w.b.size();
    w.u32(0); w.u32(duration); w.u32(sample.size()); w.u32(sync ? 0x02000000 : 0x01010000);
    w.end(trun); w.end(traf); w.end(moof);
    qToBigEndian(quint32(w.b.size() + 8), w.b.data() + offsetAt);
    Buf media;
    int mdat = media.begin("mdat"); media.raw(sample); media.end(mdat);
    if (file.write(w.b) != w.b.size() || file.write(media.b) != media.b.size()) {
        fail("录像写入失败");
        return false;
    }
    decodeTime += duration;
    ++sequence;
    ++samples;
    return true;
}

void Recorder::push(QByteArrayView annexB) {
    if (!open || !error_.isEmpty()) return;
    auto units = group(splitNals(annexB), &sps, &pps);
    for (auto &unit : units) {
        if (!unit.vcl || (!unit.sync && !sawSync)) continue;
        if (!header && !writeHeader()) return;
        if (samples == 0) {
            bool hasSps = false, hasPps = false;
            for (const auto &nal : unit.nals) {
                hasSps = hasSps || ((uchar(nal[0]) & 31) == 7);
                hasPps = hasPps || ((uchar(nal[0]) & 31) == 8);
            }
            if (!hasPps) unit.nals.prepend(pps);
            if (!hasSps) unit.nals.prepend(sps);
        }
        sawSync = true;
        if (!writeSample(avccOf(unit.nals), unit.sync)) return;
    }
}

bool Recorder::finish(QString *error) {
    if (!open) {
        if (error) *error = error_.isEmpty() ? QString("当前没有录像") : error_;
        return false;
    }
    open = false;
    if (file.isOpen() && !file.flush()) fail("录像写入失败");
    file.close();
    if (!samples) {
        if (!path_.isEmpty()) QFile::remove(path_);
        if (error_.isEmpty()) error_ = "没有可写入的画面";
        if (error) *error = error_;
        return false;
    }
    if (!error_.isEmpty()) {
        if (error) *error = "磁盘写入中断，已保存部分录像：" + path_;
        return true;
    }
    if (error) error->clear();
    return true;
}

bool saveFrame(const QImage &image, const QString &directory, QString *saved, QString *error) {
    if (image.isNull()) { if (error) *error = "尚无画面，无法截图"; return false; }
    auto path = allocateFile(directory, ".png", error);
    if (path.isEmpty()) return false;
    if (!image.save(path, "PNG")) {
        QFile::remove(path);
        if (error) *error = "截图写入失败";
        return false;
    }
    if (saved) *saved = path;
    return true;
}

bool readMovie(const QString &path, Movie *movie, QString *error) {
    auto set = [&](const QString &msg) { if (error) *error = msg; return false; };
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return set("无法读取录像");
    auto data = file.readAll();
    if (data.size() < 8) return set("录像文件不完整");
    QByteArray sps, pps, annex;
    int samples = 0, width = 0, height = 0;
    std::function<bool(int, int)> walk = [&](int begin, int end) {
        int at = begin;
        while (at + 8 <= end) {
            auto size = int(take32(data, at));
            if (size < 8 || at + size > end) return false;
            auto type = data.mid(at + 4, 4);
            int payload = at + 8, payloadEnd = at + size;
            if (type == "avc1" && payload + 32 <= payloadEnd) {
                width = qFromBigEndian<quint16>(data.constData() + payload + 24);
                height = qFromBigEndian<quint16>(data.constData() + payload + 26);
                if (!walk(payload + 78, payloadEnd)) return false;
            } else if (type == "avcC" && payload + 7 < payloadEnd) {
                int p = payload + 5;
                if (p >= payloadEnd) return false;
                int nsps = data[p++] & 31;
                for (int i = 0; i < nsps; ++i) {
                    if (p + 2 > payloadEnd) return false;
                    int n = qFromBigEndian<quint16>(data.constData() + p); p += 2;
                    if (n < 0 || p + n > payloadEnd) return false;
                    sps = data.mid(p, n); p += n;
                }
                if (p >= payloadEnd) return false;
                int npps = uchar(data[p++]);
                for (int i = 0; i < npps; ++i) {
                    if (p + 2 > payloadEnd) return false;
                    int n = qFromBigEndian<quint16>(data.constData() + p); p += 2;
                    if (p + n > payloadEnd) return false;
                    pps = data.mid(p, n); p += n;
                }
            } else if (type == "moof") {
                int sampleAt = -1, sampleSize = 0;
                std::function<void(int, int)> trun = [&](int b, int e) {
                    int c = b;
                    while (c + 8 <= e && sampleAt < 0) {
                        auto box = int(take32(data, c));
                        if (box < 8 || c + box > e) return;
                        if (data.mid(c + 4, 4) == "trun" && c + 16 <= c + box) {
                            auto flags = take32(data, c + 8) & 0xffffff;
                            int count = int(take32(data, c + 12));
                            int p = c + 16;
                            int offset = 0;
                            if (flags & 0x1) { if (p + 4 > c + box) return; offset = int(take32(data, p)); p += 4; }
                            if (flags & 0x4) p += 4;
                            if (count > 0) {
                                if (flags & 0x100) p += 4;
                                if (flags & 0x200) {
                                    if (p + 4 > c + box) return;
                                    sampleSize = int(take32(data, p));
                                }
                                sampleAt = at + offset;
                            }
                        } else if (data.mid(c + 4, 4) == "traf") trun(c + 8, c + box);
                        c += box;
                    }
                };
                trun(payload, payloadEnd);
                if (sampleAt < 0 || sampleSize <= 0 || sampleAt + sampleSize > data.size()) return false;
                int p = sampleAt;
                int stop = sampleAt + sampleSize;
                while (p + 4 <= stop) {
                    auto n = int(take32(data, p)); p += 4;
                    if (n <= 0 || p + n > stop) return false;
                    annex.append("\0\0\0\1", 4);
                    annex.append(data.mid(p, n));
                    p += n;
                }
                ++samples;
            } else {
                bool container = type == "moov" || type == "trak" || type == "mdia" || type == "minf" ||
                                 type == "dinf" || type == "stbl" || type == "traf";
                int child = payload;
                if (type == "stsd" || type == "dref") { container = true; child = payload + 8; }
                if (container && (child > payloadEnd || !walk(child, payloadEnd))) return false;
            }
            at += size;
        }
        return at == end;
    };
    if (!walk(0, data.size()) || sps.isEmpty() || pps.isEmpty() || !samples) return set("录像无法解析");
    QByteArray head;
    head.append("\0\0\0\1", 4); head.append(sps);
    head.append("\0\0\0\1", 4); head.append(pps);
    movie->annexB = head + annex;
    movie->width = width;
    movie->height = height;
    movie->samples = samples;
    return true;
}
}
