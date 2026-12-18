#pragma once
#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>

class QProcess;

namespace hos {
// Manual focus entry still uses Driver.inputText and is not a pasteboard write.
enum class ClipSend { Ok, Empty, TooLong, NotReady };
enum class ClipPush { Ignore, Set, Clear, TooLong };

// Official device limit is 128 MB. Windows CreateProcess is about 32767 characters,
// so the client refuses anything above this before building hdc argv.
inline constexpr int clipSyncMax = 30000;

class EchoGuard {
public:
    void sent(QString text) { pending = std::move(text); armed = true; }
    bool isEcho(const QString &text);
    void clear() { pending.clear(); armed = false; }
    bool holding() const { return armed; }
private:
    QString pending;
    bool armed = false;
};

class ClipGate {
public:
    bool enable(bool hdcReady, QString *message);
    void disable();
    void disconnect();
    bool enabled() const { return phase != Phase::Off; }
    bool baselining() const { return phase == Phase::Baseline; }
    quint64 revision() const { return revision_; }
    bool pullMatches(quint64 token) const { return phase != Phase::Off && token == revision_; }
    void noteLocalChangeDuringBaseline();
    bool localDirty() const { return dirty; }
    // First phone sample plus the local text already on the computer. A local edit that
    // happened while that read was in flight is the only change forwarded immediately.
    ClipPush finishBaseline(const QString &deviceText, const QString &localText, bool localChanged);
    bool ingestDevice(const QString &text);
    ClipPush ingestLocal(const QString &text);
    EchoGuard echo;
private:
    enum class Phase { Off, Baseline, Live } phase = Phase::Off;
    EchoGuard localEcho;
    QString lastLocal, lastDevice;
    quint64 revision_ = 1;
    bool dirty = false;
};

struct PasteText {
    bool ok = false;
    QString text;
};

// Strings match the public HarmonyOS Testhelper guide: "Pasteboard text:" and
// "Pasteboard text set successfully." Error lines stay out of the returned text.
PasteText parsePasteboardGet(const QString &output);
bool parsePasteboardSet(const QString &output, int exitCode);
bool parsePasteboardClear(const QString &output, int exitCode);
QString pasteboardQuote(const QString &text);
QStringList pasteboardGetArgs();
QStringList pasteboardSetArgs(const QString &text);
QStringList pasteboardClearArgs();

QString clipUnsupportedNote();
QString clipReadyNote();
QString clipEnableRefusedNote();
QString clipBaselineNote();
QString clipSyncStartedNote();
QString clipSyncFailedNote();
QString clipSyncTooLongNote();
QString clipSendNote(ClipSend decision);
QString clipAcceptedNote();
ClipSend decideClipSend(bool controlReady, int length);

// One hdc at a time. The program is hdc itself; prefix is usually {"-t", serial}.
class PasteboardClient : public QObject {
public:
    using FetchFn = std::function<void(quint64, bool, QString)>;
    using StoreFn = std::function<void(quint64, bool)>;
    explicit PasteboardClient(QObject *parent = nullptr) : QObject(parent) {}
    ~PasteboardClient() override;
    FetchFn onFetch;
    StoreFn onStore;
    void setProgram(QString program, QStringList prefix);
    void fetch(quint64 token);
    void store(const QString &text, quint64 token);
    void stop();
private:
    struct Job {
        quint64 token = 0;
        QStringList args;
        bool reading = false;
        bool clearing = false;
    };
    void enqueue(Job job);
    void start(Job job);
    void complete(quint64 ticket, const Job &job, bool ok, QString text);
    QString program;
    QStringList prefix;
    ::QProcess *proc = nullptr;
    Job pending;
    bool havePending = false;
    quint64 epoch = 0;
};
}
