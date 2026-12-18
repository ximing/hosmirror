#include "clip.h"
#include <QProcess>
#include <QTimer>

namespace hos {
bool EchoGuard::isEcho(const QString &text) {
    if (!armed || text != pending) return false;
    armed = false;
    pending.clear();
    return true;
}

QString clipUnsupportedNote() {
    return "当前没有 hdc USB 调试会话，所以不显示双向同步开关。"
           "HarmonyOS 7.0 及以上在本应用已经建立的 USB 调试连接上，系统自带 "
           "hdc shell testhelper，可以读写手机纯文本剪贴板，不需要另装应用，也不需要剪贴板权限。"
           "控制协议不能读写剪贴板。WebSocket 或 gRPC 回环没有这条 hdc 通道。"
           "Windows 与 macOS 都可以使用「输入到焦点」：先让手机输入框获得焦点，再把本机纯文本交给 "
           "Driver.inputText。这只输入到焦点，不会写入手机剪贴板，也拉不回手机里复制的内容。";
}

QString clipReadyNote() {
    return "这条 USB 调试会话可以用 hdc shell testhelper 双向同步纯文本。"
           "手机需要 HarmonyOS 7.0 及以上。工具随系统提供，不需要另装应用或剪贴板权限。"
           "开关默认关闭，只在本次连接有效，断开后关闭，不写入配置。"
           "开启时先把两边现有内容当作起点，不互相覆盖，之后的变更才传递。"
           "本机单次最多 30000 字。官方设备上限是 128 MB，Windows 命令行大约 32767 个字符。"
           "控制协议仍然不能读写剪贴板。「输入到焦点」是 Driver.inputText，只输入到焦点，不是写入手机剪贴板。"
           "空文本、超过 4096 字或控制通道未连接时不会发送。"
           "仅投屏时，只要 hdc 会话还在，同步仍可用。";
}

QString clipEnableRefusedNote() {
    return "没有 hdc USB 会话，不能开启双向剪贴板同步。"
           "需要 HarmonyOS 7.0 及以上，并且本应用已经通过 hdc 连接该手机。"
           "testhelper 随系统提供，不需要额外安装或剪贴板权限。";
}

QString clipBaselineNote() {
    return "正在用 hdc shell testhelper 读取手机剪贴板作为起点，不会覆盖两边现有内容。";
}

QString clipSyncStartedNote() {
    return "双向纯文本同步已开始。只传递之后的变更；断开 hdc 会话后关闭，不写入配置。";
}

QString clipSyncFailedNote() {
    return "双向剪贴板同步已关闭。hdc testhelper 这次没有完成读写。"
           "请确认手机是 HarmonyOS 7.0 及以上，且 USB 调试会话仍在。"
           "手机若提示剪贴板不受支持，这条能力不可用。";
}

QString clipSyncTooLongNote() {
    return "本机文本超过 30000 字，这次没有送往手机。"
           "官方设备上限是 128 MB；Windows 创建进程时命令行大约只有 32767 个字符，所以这里取更小的上限。";
}

bool ClipGate::enable(bool hdcReady, QString *message) {
    disable();
    if (!hdcReady) {
        if (message) *message = clipEnableRefusedNote();
        return false;
    }
    phase = Phase::Baseline;
    dirty = false;
    if (message) *message = clipBaselineNote();
    return true;
}

void ClipGate::disable() {
    phase = Phase::Off;
    dirty = false;
    echo.clear();
    localEcho.clear();
    lastLocal.clear();
    lastDevice.clear();
    ++revision_;
}

void ClipGate::disconnect() { disable(); }

void ClipGate::noteLocalChangeDuringBaseline() {
    if (phase == Phase::Baseline) dirty = true;
}

ClipPush ClipGate::finishBaseline(const QString &deviceText, const QString &localText, bool localChanged) {
    if (phase != Phase::Baseline) return ClipPush::Ignore;
    lastDevice = deviceText;
    lastLocal = deviceText;
    phase = Phase::Live;
    dirty = false;
    if (localChanged) return ingestLocal(localText);
    lastLocal = localText;
    return ClipPush::Ignore;
}

bool ClipGate::ingestDevice(const QString &text) {
    if (phase != Phase::Live) return false;
    if (echo.holding()) {
        if (echo.isEcho(text)) lastDevice = text;
        else echo.clear();
        return false;
    }
    if (text == lastDevice) return false;
    lastDevice = text;
    lastLocal = text;
    localEcho.sent(text);
    return true;
}

ClipPush ClipGate::ingestLocal(const QString &text) {
    if (phase == Phase::Baseline) {
        dirty = true;
        return ClipPush::Ignore;
    }
    if (phase != Phase::Live) return ClipPush::Ignore;
    if (localEcho.isEcho(text)) {
        lastLocal = text;
        return ClipPush::Ignore;
    }
    if (text == lastLocal) return ClipPush::Ignore;
    if (text.size() > clipSyncMax) return ClipPush::TooLong;
    lastLocal = text;
    lastDevice = text;
    echo.sent(text);
    ++revision_;
    return text.isEmpty() ? ClipPush::Clear : ClipPush::Set;
}

PasteText parsePasteboardGet(const QString &output) {
    auto body = output.trimmed();
    if (body.startsWith("Error:")) return {};
    const QString prefix = "Pasteboard text:";
    if (!body.startsWith(prefix)) return {};
    body.remove(0, prefix.size());
    if (body.startsWith(' ')) body.remove(0, 1);
    return {true, body};
}

bool parsePasteboardSet(const QString &output, int exitCode) {
    if (exitCode != 0) return false;
    if (output.trimmed().startsWith("Error:")) return false;
    return output.contains("Pasteboard text set successfully.");
}

bool parsePasteboardClear(const QString &output, int exitCode) {
    if (exitCode != 0) return false;
    if (output.trimmed().startsWith("Error:")) return false;
    return output.contains("Pasteboard text cleared successfully.");
}

QString pasteboardQuote(const QString &text) {
    QString out = "'";
    for (const auto ch : text) {
        if (ch == '\'') out += "'\\''";
        else out += ch;
    }
    out += "'";
    return out;
}

QStringList pasteboardGetArgs() { return {"shell", "testhelper", "get-pastedata"}; }
QStringList pasteboardSetArgs(const QString &text) {
    return {"shell", "testhelper", "set-pastedata", pasteboardQuote(text)};
}
QStringList pasteboardClearArgs() { return {"shell", "testhelper", "clear-pastedata"}; }

ClipSend decideClipSend(bool controlReady, int length) {
    if (!controlReady) return ClipSend::NotReady;
    if (length <= 0) return ClipSend::Empty;
    if (length > 4096) return ClipSend::TooLong;
    return ClipSend::Ok;
}

QString clipSendNote(ClipSend decision) {
    switch (decision) {
    case ClipSend::Empty: return "本机剪贴板没有文本";
    case ClipSend::TooLong: return "剪贴板文本超过 4096 字，未发送";
    case ClipSend::NotReady: return "控制通道未连接，本机剪贴板文本未输入";
    case ClipSend::Ok: return "正在把本机剪贴板文本输入到手机焦点";
    }
    return "本机剪贴板文本未发送";
}

QString clipAcceptedNote() {
    return "设备已接受文本输入。这是焦点输入，不是手机剪贴板";
}

PasteboardClient::~PasteboardClient() {
    ++epoch;
    havePending = false;
    if (!proc) return;
    proc->disconnect();
    proc->kill();
    proc->waitForFinished(200);
    delete proc;
    proc = nullptr;
}

void PasteboardClient::setProgram(QString program, QStringList prefix) {
    stop();
    this->program = std::move(program);
    this->prefix = std::move(prefix);
}

void PasteboardClient::stop() {
    ++epoch;
    havePending = false;
    if (!proc) return;
    auto dying = proc;
    proc = nullptr;
    dying->disconnect();
    dying->kill();
    dying->deleteLater();
}

void PasteboardClient::enqueue(Job job) {
    if (proc) {
        if (havePending && !pending.reading && job.reading) return;
        pending = std::move(job);
        havePending = true;
        return;
    }
    start(std::move(job));
}

void PasteboardClient::fetch(quint64 token) {
    Job job;
    job.token = token;
    job.reading = true;
    job.args = pasteboardGetArgs();
    enqueue(std::move(job));
}

void PasteboardClient::store(const QString &text, quint64 token) {
    Job job;
    job.token = token;
    job.clearing = text.isEmpty();
    job.args = text.isEmpty() ? pasteboardClearArgs() : pasteboardSetArgs(text);
    enqueue(std::move(job));
}

void PasteboardClient::complete(quint64 ticket, const Job &job, bool ok, QString text) {
    if (ticket != epoch) return;
    ++epoch;
    if (proc) {
        proc->deleteLater();
        proc = nullptr;
    }
    Job follow;
    bool has = havePending;
    if (has) {
        follow = std::move(pending);
        havePending = false;
    }
    if (has) start(std::move(follow));
    if (job.reading) {
        if (onFetch) onFetch(job.token, ok, ok ? std::move(text) : QString());
    } else if (onStore) onStore(job.token, ok);
}

void PasteboardClient::start(Job job) {
    if (program.isEmpty()) {
        complete(++epoch, job, false, {});
        return;
    }
    proc = new QProcess(this);
    proc->setProcessChannelMode(QProcess::MergedChannels);
    const auto ticket = ++epoch;
    connect(proc, &QProcess::finished, this, [this, ticket, job](int code, QProcess::ExitStatus status) {
        if (ticket != epoch || !proc) return;
        const auto out = QString::fromUtf8(proc->readAll());
        bool ok = false;
        QString text;
        if (status == QProcess::NormalExit) {
            if (job.reading) {
                auto parsed = parsePasteboardGet(out);
                ok = parsed.ok;
                text = std::move(parsed.text);
            } else if (job.clearing) ok = parsePasteboardClear(out, code);
            else ok = parsePasteboardSet(out, code);
        }
        complete(ticket, job, ok, std::move(text));
    });
    connect(proc, &QProcess::errorOccurred, this, [this, ticket, job](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart && ticket == epoch) complete(ticket, job, false, {});
    });
    QTimer::singleShot(5000, this, [this, ticket] {
        if (ticket != epoch || !proc) return;
        proc->kill();
    });
    proc->start(program, prefix + job.args);
}
}
