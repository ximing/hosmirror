#include "clip.h"
#include "windowfit.h"
#include "setup.h"
#include <QApplication>
#include <QMenuBar>
#include <QSettings>
#include <QElapsedTimer>
#include "device.h"
#include "keys.h"
#include "record.h"
#include <QClipboard>
#include <QCommandLineParser>
#include <QMimeData>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QPainter>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickPaintedItem>
#include <QQuickView>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
#include <mutex>
#include <QScreen>
#ifdef Q_OS_MACOS
#include "macvideo.h"
#endif

class Display : public QQuickPaintedItem {
    Q_OBJECT
    QImage image;
    QSize sourceSize;
#ifdef Q_OS_MACOS
    std::unique_ptr<VideoSurface> native;
    hos::SurfaceFrame buffer;
    void layoutVideo() {
        if (native) native->place(window(), mapRectToScene(rect), isVisible() && bool(buffer.buffer));
    }
#endif
    QRectF rect;
    bool held = false;
    QPoint point;
    QPointF wheelLeft;
public:
    std::function<bool(int, int, bool)> onKey;
    Display() {
        setAcceptedMouseButtons(Qt::LeftButton);
        setFlag(ItemAcceptsInputMethod);
#ifdef Q_OS_MACOS
        connect(this, &QQuickItem::visibleChanged, this, &Display::layoutVideo);
        connect(this, &QQuickItem::windowChanged, this, [this](QQuickWindow *win) {
            if (win) connect(win, &QWindow::screenChanged, this, &Display::layoutVideo, Qt::UniqueConnection);
        });
#endif
    }
    QImage copied() const {
#ifdef Q_OS_MACOS
        if (native && buffer.buffer) return native->snapshot(buffer);
#endif
        return image;
    }
#ifdef Q_OS_MACOS
    void present(hos::SurfaceFrame next) {
        if (!native) native = std::make_unique<VideoSurface>();
        if (sourceSize != next.size || !buffer.buffer) {
            release();
            sourceSize = next.size;
            image = {};
            buffer = std::move(next);
            fit();
            update();
        } else buffer = std::move(next);
        if (!native->showFrame(buffer)) {
            auto fallback = native->snapshot(buffer);
            if (!fallback.isNull()) present(std::move(fallback));
        }
    }
#endif
    void present(QImage next) {
        if (next.size() != sourceSize) release();
#ifdef Q_OS_MACOS
        buffer = {};
#endif
        sourceSize = next.size();
        image = std::move(next);
        fit();
        update();
    }
    void paint(QPainter *painter) override {
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        if (!image.isNull()) painter->drawImage(rect, image);
    }
signals:
    void touch(QString action, QPoint pos);
    void scrolled(QPoint at, QPoint delta, QSize screen);
    void retry();
    void input(QString text);
private:
    void geometryChange(const QRectF &next, const QRectF &old) override {
        QQuickPaintedItem::geometryChange(next, old);
        fit();
    }
    void fit() {
        if (sourceSize.isEmpty()) { rect = {}; return; }
        rect = QRectF(QPointF(), QSizeF(sourceSize).scaled(size(), Qt::KeepAspectRatio));
        rect.moveCenter(boundingRect().center());
#ifdef Q_OS_MACOS
        layoutVideo();
#endif
    }
    QPoint map(QPointF p) const {
        return {qBound(0, int((p.x()-rect.x()) * sourceSize.width()/rect.width()), sourceSize.width()-1),
                qBound(0, int((p.y()-rect.y()) * sourceSize.height()/rect.height()), sourceSize.height()-1)};
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (!rect.contains(e->position())) return;
        forceActiveFocus();
        held = true;
        point = map(e->position());
        emit touch("touchDown", point);
    }
    void keyPressEvent(QKeyEvent *e) override {
        if (onKey && onKey(e->key(), int(e->modifiers()), e->isAutoRepeat())) { e->accept(); return; }
        if (!e->text().isEmpty() && e->text().front().isPrint()) {
            e->accept();
            emit input(e->text());
        } else e->ignore();
    }
    void inputMethodEvent(QInputMethodEvent *e) override {
        if (!e->commitString().isEmpty()) emit input(e->commitString());
        e->accept();
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (!held || rect.isEmpty()) return;
        point = map(e->position());
        emit touch("touchMove", point);
    }
    void release() {
        if (held) emit touch("touchUp", point);
        held = false;
    }
    void mouseReleaseEvent(QMouseEvent *) override { release(); }
    void mouseUngrabEvent() override { release(); }
    void wheelEvent(QWheelEvent *e) override {
        if (sourceSize.isEmpty() || rect.isEmpty() || !rect.contains(e->position())) return;
        e->accept();
        if (held) return;
        // A plain wheel has no phase and reports an angle. Trackpads report pixels.
        // The sign is already the content direction, including macOS natural scrolling.
        const bool classic = e->phase() == Qt::NoScrollPhase;
        QPoint angle = classic ? e->angleDelta() : QPoint();
        QPoint pixel = angle.isNull() ? e->pixelDelta() : QPoint();
        auto add = hos::shiftScroll(hos::wheelToDevice(pixel, angle, sourceSize, rect.size().toSize()),
                                     e->modifiers().testFlag(Qt::ShiftModifier));
        wheelLeft += add;
        QPoint whole(int(wheelLeft.x()), int(wheelLeft.y()));
        if (whole.isNull()) return;
        wheelLeft -= whole;
        emit scrolled(map(e->position()), whole, sourceSize);
    }
};

bool readLocalPlain(QString *text) {
    auto board = QGuiApplication::clipboard();
    if (!board || !text) return false;
    const auto mime = board->mimeData(QClipboard::Clipboard);
    if (!mime) return false;
    if (mime->hasText()) {
        *text = board->text(QClipboard::Clipboard);
        return true;
    }
    if (mime->hasImage() || mime->hasUrls() || mime->hasHtml()) return false;
    *text = QString();
    return true;
}

class Bridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString link READ link NOTIFY linkChanged)
    Q_PROPERTY(QString note READ note NOTIFY noteChanged)
    Q_PROPERTY(QString panel READ panel NOTIFY panelChanged)
    Q_PROPERTY(QString saveDir READ saveDir NOTIFY saveDirChanged)
    Q_PROPERTY(bool recording READ recording NOTIFY recordingChanged)
    Q_PROPERTY(bool clipEnabled READ clipEnabled NOTIFY clipChanged)
    Q_PROPERTY(bool clipSyncable READ clipSyncable NOTIFY clipChanged)
    Q_PROPERTY(QString clipNote READ clipNote NOTIFY clipChanged)
    Q_PROPERTY(QStringList shortcutLines READ shortcutLines NOTIFY shortcutsChanged)
public:
    Bridge(QString config, QObject *parent = nullptr) : QObject(parent), configPath(std::move(config)) {
        clipPoll.setInterval(500);
        QObject::connect(&clipPoll, &QTimer::timeout, this, [this] {
            if (clip.baselining()) return;
            requestPull();
        });
        QString warning;
        settings = hos::Settings::load(configPath, &warning);
        if (settings.saveDir.isEmpty())
            settings.saveDir = QDir(QStandardPaths::writableLocation(QStandardPaths::MoviesLocation)).filePath("HosMirror");
        if (!warning.isEmpty()) note_ = warning;
    }
    void attach(hos::Device *next, Display *view) { device = next; screen = view; }
    QString link() const { return link_; }
    QString note() const { return note_; }
    QString panel() const { return panel_; }
    QString saveDir() const { return settings.saveDir; }
    bool recording() const { return recording_; }
    bool clipEnabled() const { return clip.enabled(); }
    bool clipSyncable() const { return clipSyncable_; }
    QString clipNote() const { return clipSyncable_ ? hos::clipReadyNote() : hos::clipUnsupportedNote(); }
    QStringList shortcutLines() const {
        QStringList lines;
        for (const auto &item : settings.keys.list()) {
            auto shown = item.sequence.isEmpty() ? QString("未设置")
                : QKeySequence(item.sequence, QKeySequence::PortableText).toString(QKeySequence::NativeText);
            lines << item.id + "\t" + item.label + "\t" + shown + "\t" + (capture == item.id ? "1" : "0");
        }
        return lines;
    }
    void setLink(QString value) {
        if (link_ == value) return;
        link_ = std::move(value);
        emit linkChanged();
    }
    void setNote(QString value) {
        if (note_ == value) return;
        note_ = std::move(value);
        emit noteChanged();
    }
    void setRecording(bool value) {
        if (recording_ == value) return;
        recording_ = value;
        emit recordingChanged();
    }
    Q_INVOKABLE void togglePanel(const QString &name) {
        panel_ = panel_ == name ? QString() : name;
        emit panelChanged();
    }
    Q_INVOKABLE void setSaveDir(const QString &dir) {
        auto trimmed = dir.trimmed();
        if (trimmed == settings.saveDir) return;
        settings.saveDir = trimmed;
        emit saveDirChanged();
        QString err;
        if (!settings.save(configPath, &err) && !configPath.isEmpty()) setNote(err);
    }
    Q_INVOKABLE void chooseDir() {
        auto folder = QFileDialog::getExistingDirectory(nullptr, "选择截图和录像文件夹", settings.saveDir);
        if (!folder.isEmpty()) setSaveDir(folder);
    }
    Q_INVOKABLE void action(QString id) {
        if (device) QMetaObject::invokeMethod(device, [d=device,id] { d->command(id); });
    }
    Q_INVOKABLE void shoot() {
        const auto capture = screen ? screen->copied() : QImage();
        if (capture.isNull()) { setNote("尚无画面，无法截图"); return; }
        QString saved, err;
        if (!hos::saveFrame(capture, settings.saveDir, &saved, &err)) { setNote(err); return; }
        setNote("截图已保存：" + saved);
    }
    Q_INVOKABLE void toggleRecord() {
        if (!device) { setNote("当前没有设备会话"); return; }
        auto target = device;
        auto dir = settings.saveDir;
        if (recording_) QMetaObject::invokeMethod(target, [target] { target->stopRecording(); });
        else QMetaObject::invokeMethod(target, [target, dir] { target->startRecording(dir); });
    }
    Q_INVOKABLE void setClipEnabled(bool on) {
        if (!on) {
            clip.disable();
            stopWatchingClipboard();
            if (device) {
                auto target = device;
                QMetaObject::invokeMethod(target, [target] { target->stopClipboard(); });
            }
            emit clipChanged();
            setNote("双向剪贴板同步保持关闭");
            return;
        }
        if (clip.enabled()) return;
        QString why;
        if (!clip.enable(clipSyncable_, &why)) {
            emit clipChanged();
            setNote(why);
            return;
        }
        if (!device) {
            clip.disable();
            emit clipChanged();
            setNote("当前没有设备会话");
            return;
        }
        emit clipChanged();
        setNote(why);
        watchClipboard();
        requestPull();
    }
    void setClipSyncable(bool on) {
        if (clipSyncable_ == on) return;
        clipSyncable_ = on;
        if (!on && clip.enabled()) {
            clip.disable();
            stopWatchingClipboard();
            if (device) {
                auto target = device;
                QMetaObject::invokeMethod(target, [target] { target->stopClipboard(); });
            }
            setNote("连接已结束，双向剪贴板同步已关闭");
        }
        emit clipChanged();
    }
    void onClipFetched(quint64 token, bool ok, QString text) {
        if (!clip.enabled() || !clip.pullMatches(token)) return;
        if (!ok) {
            failSync();
            return;
        }
        if (clip.baselining()) {
            QString local = heldLocal;
            const bool changed = clip.localDirty();
            if (!changed) {
                local.clear();
                readLocalPlain(&local);
            }
            auto act = clip.finishBaseline(text, local, changed);
            setNote(hos::clipSyncStartedNote());
            if (!clipPoll.isActive()) clipPoll.start();
            forwardLocal(act, local);
            return;
        }
        if (!clip.ingestDevice(text)) return;
        auto board = QGuiApplication::clipboard();
        if (board) board->setText(text, QClipboard::Clipboard);
    }
    void onClipStored(quint64 token, bool ok) {
        if (ok || !clip.enabled() || token != clip.revision()) return;
        failSync();
    }
    Q_INVOKABLE void sendClipboard() {
        auto board = QGuiApplication::clipboard();
        if (!board) { setNote("无法读取本机剪贴板"); return; }
        auto text = board->text(QClipboard::Clipboard);
        if (!device) { setNote("当前没有设备会话"); return; }
        auto target = device;
        QMetaObject::invokeMethod(target, [target, text] { target->inputClipboard(text); });
    }
    Q_INVOKABLE void beginCapture(const QString &id) {
        capture = id;
        emit shortcutsChanged();
        setNote("请按下新的快捷键，Esc 取消");
    }
    Q_INVOKABLE void cancelCapture() {
        if (capture.isEmpty()) return;
        capture.clear();
        emit shortcutsChanged();
    }
    Q_INVOKABLE void resetKeys() {
        settings.keys.reset();
        capture.clear();
        QString err;
        if (!settings.save(configPath, &err) && !configPath.isEmpty()) { setNote(err); return; }
        emit shortcutsChanged();
        setNote("已恢复默认快捷键");
    }
    Q_INVOKABLE bool takeKey(int key, int modifiers, bool repeat) {
        if (key == Qt::Key_Control || key == Qt::Key_Shift || key == Qt::Key_Alt || key == Qt::Key_Meta || !key)
            return false;
        auto combo = QKeySequence(QKeyCombination(Qt::KeyboardModifiers(modifiers), Qt::Key(key)));
        if (!capture.isEmpty()) {
            if (repeat) return true;
            if (key == Qt::Key_Escape) { cancelCapture(); setNote("已取消修改快捷键"); return true; }
            QString conflict;
            if (!settings.keys.rebind(capture, combo.toString(QKeySequence::PortableText), &conflict)) {
                setNote(conflict);
                return true;
            }
            capture.clear();
            QString err;
            if (!settings.save(configPath, &err) && !configPath.isEmpty()) { setNote(err); return true; }
            emit shortcutsChanged();
            setNote("已更新快捷键");
            return true;
        }
        auto action = settings.keys.actionFor(combo);
        if (action.isEmpty()) return false;
        if (repeat) return true;
        if (!device) { setNote("当前没有设备会话"); return true; }
        auto target = device;
        QMetaObject::invokeMethod(target, [target, action] { target->command(action); });
        return true;
    }
signals:
    void linkChanged();
    void noteChanged();
    void panelChanged();
    void saveDirChanged();
    void recordingChanged();
    void clipChanged();
    void shortcutsChanged();
private:
    void requestPull() {
        if (!device || !clip.enabled()) return;
        auto token = clip.revision();
        auto target = device;
        QMetaObject::invokeMethod(target, [target, token] { target->pullClipboard(token); });
    }
    void forwardLocal(hos::ClipPush act, const QString &text) {
        if (act == hos::ClipPush::Ignore) return;
        if (act == hos::ClipPush::TooLong) {
            setNote(hos::clipSyncTooLongNote());
            return;
        }
        if (!device) return;
        auto payload = act == hos::ClipPush::Clear ? QString() : text;
        auto token = clip.revision();
        auto target = device;
        QMetaObject::invokeMethod(target, [target, payload, token] { target->pushClipboard(payload, token); });
    }
    void onLocalClipboard() {
        if (!clip.enabled()) return;
        QString text;
        if (!readLocalPlain(&text)) return;
        if (clip.baselining()) {
            clip.noteLocalChangeDuringBaseline();
            heldLocal = text;
            return;
        }
        forwardLocal(clip.ingestLocal(text), text);
    }
    void watchClipboard() {
        auto board = QGuiApplication::clipboard();
        if (!board || clipConn) return;
        clipConn = connect(board, &QClipboard::dataChanged, this, [this] { onLocalClipboard(); });
    }
    void stopWatchingClipboard() {
        if (clipConn) QObject::disconnect(clipConn);
        clipConn = {};
        heldLocal.clear();
        clipPoll.stop();
    }
    void failSync() {
        if (!clip.enabled()) return;
        clip.disable();
        stopWatchingClipboard();
        emit clipChanged();
        setNote(hos::clipSyncFailedNote());
        if (device) {
            auto target = device;
            QMetaObject::invokeMethod(target, [target] { target->stopClipboard(); });
        }
    }
    hos::Device *device = nullptr;
    Display *screen = nullptr;
    hos::Settings settings;
    hos::ClipGate clip;
    QTimer clipPoll;
    QMetaObject::Connection clipConn;
    QString configPath, link_ = "正在连接", note_, panel_, capture, heldLocal;
    bool recording_ = false;
    bool clipSyncable_ = false;
};

QString configPath(bool smoke) {
    auto env = qEnvironmentVariable("HOSMIRROR_CONFIG");
    if (!env.isEmpty()) return env;
    if (smoke) return {};
    auto dir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    if (dir.isEmpty()) return {};
    QDir().mkpath(dir);
    return QDir(dir).filePath("hosmirror.ini");
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationDomain("ximing.github.io");
    QCoreApplication::setOrganizationName("HosMirror");
#ifdef HOSMIRROR_VERSION
    QCoreApplication::setApplicationVersion(HOSMIRROR_VERSION);
#endif
    QCoreApplication::setApplicationName("HosMirror");
    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addVersionOption();
    cli.addOptions({
        {"serial", "HDC target", "serial"},
        {"hdc", "Path to hdc", "path", hos::findHdc()},
        {"server", "Deploy a supplied video extension", "file"},
        {"agent", "Deploy a supplied control agent", "file"},
        {"ws", "Attach to a loopback WebSocket port", "port"},
        {"grpc", "Attach to a loopback h2c port", "port"},
        {"control", "Forwarded UiTest RPC port", "port"},
        {"attach", "Use an existing phone service without uploading files"},
        {"import-components", "Verify and install an official xdevice-devicetest wheel locally", "wheel"},
        {"smoke", "Load the UI without contacting devices, then exit"}
    });
    cli.process(app);
    for (auto name : {"ws", "grpc", "control"})
        if (cli.isSet(name) && !cli.value(name).toUShort()) cli.showHelp(2);
    const bool local = cli.isSet("ws") || cli.isSet("grpc");
    if (cli.isSet("agent") != cli.isSet("server") || (local && cli.isSet("agent")) ||
        (!local && cli.isSet("control"))) cli.showHelp(2);

    bool managed = false;
#ifdef Q_OS_MACOS
    if (cli.isSet("import-components")) {
        try { hos::importComponents(cli.value("import-components")); }
        catch (const QString &why) { qWarning().noquote() << why; return 1; }
        return 0;
    }
    managed = !local && !cli.isSet("attach") && !cli.isSet("server") && !cli.isSet("smoke");
#endif
    QString hdcPath = cli.value("hdc");
    if (managed && !cli.isSet("hdc")) {
        auto saved = QSettings().value("connection/hdc").toString();
        if (QFileInfo(saved).isExecutable()) hdcPath = saved;
    }
    Setup setup(managed, hdcPath);
    qmlRegisterType<Display>("HosMirror", 1, 0, "Display");
    Bridge bridge(configPath(cli.isSet("smoke")));
    QQuickView view;
    view.engine()->rootContext()->setContextProperty("bridge", &bridge);
    view.engine()->rootContext()->setContextProperty("setup", &setup);
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.setTitle("HosMirror");
    view.setMinimumSize({356, 530});
    view.setSource(QUrl("qrc:/src/Main.qml"));
    if (view.status() != QQuickView::Ready) {
        for (const auto &error : view.errors()) qWarning().noquote() << error.toString();
        return 1;
    }
    auto root = view.rootObject();
    auto screen = root->findChild<Display *>("screen");
    if (!screen || bridge.shortcutLines().size() != 8) return 1;
    bridge.attach(nullptr, screen);
    screen->onKey = [&bridge](int key, int modifiers, bool repeat) {
        return bridge.takeKey(key, modifiers, repeat);
    };
    if (cli.isSet("smoke")) {
        if (bridge.clipSyncable()) return 1;
        const auto clip = bridge.clipNote();
        if (!clip.contains("剪贴板") || !clip.contains("不能") || !clip.contains("Windows")) return 1;
        if (!clip.contains("testhelper") || !clip.contains("hdc") || !clip.contains("不显示")) return 1;
        bridge.setClipEnabled(true);
        if (bridge.clipEnabled() || !bridge.note().contains("不能")) return 1;
        if (!bridge.note().contains("hdc") || !bridge.note().contains("testhelper")) return 1;
        if (bridge.note().contains("已同步") || bridge.note().contains("已开启") || bridge.note().contains("成功"))
            return 1;
        if (bridge.note().contains("fiction-secret-value")) return 1;
        bridge.setClipEnabled(false);
        if (bridge.clipEnabled() || !bridge.note().contains("保持关闭")) return 1;
        bridge.togglePanel("clip");
        if (bridge.panel() != "clip") return 1;
        auto clipSwitch = root->findChild<QObject *>("clipSwitch");
        auto clipSend = root->findChild<QObject *>("clipSend");
        if (!clipSwitch || clipSwitch->property("visible").toBool()) return 1;
        if (!clipSend || !clipSend->property("visible").toBool()) return 1;
        bridge.setClipSyncable(true);
        if (!bridge.clipSyncable() || !bridge.clipNote().contains("30000") || !bridge.clipNote().contains("testhelper"))
            return 1;
        if (bridge.clipNote().contains("不显示") || !clipSwitch->property("visible").toBool()) return 1;
        bridge.setClipEnabled(true);
        if (bridge.clipEnabled() || !bridge.note().contains("没有设备会话")) return 1;
        if (bridge.note().contains("已同步") || bridge.note().contains("已开启") || bridge.note().contains("成功"))
            return 1;
        if (bridge.note().contains("fiction-secret-value")) return 1;
        bridge.setClipSyncable(false);
        if (bridge.clipSyncable() || clipSwitch->property("visible").toBool()) return 1;
        bridge.beginCapture("power");
        if (!bridge.takeKey(int(Qt::Key_H), int(Qt::ControlModifier | Qt::AltModifier), true)) return 1;
        if (!bridge.takeKey(int(Qt::Key_H), int(Qt::ControlModifier | Qt::AltModifier), false)) return 1;
        if (!bridge.note().contains("主页")) return 1;
        bool kept = false;
        for (const auto &line : bridge.shortcutLines())
            if (line.startsWith("power\t") && line.contains("\t" + QKeySequence("Ctrl+Alt+P").toString(QKeySequence::NativeText) + "\t")) kept = true;
        if (!kept) { qWarning("conflict rebind changed the power shortcut"); return 1; }
        bridge.beginCapture("home");
        if (!bridge.takeKey(int(Qt::Key_Escape), 0, false) || !bridge.note().contains("已取消")) return 1;
        bridge.resetKeys();
        if (!bridge.note().contains("已恢复默认")) return 1;
        QFile ini(qEnvironmentVariable("HOSMIRROR_CONFIG"));
        if (!ini.open(QIODevice::ReadOnly)) return 1;
        const auto stored = ini.readAll();
        ini.close();
        if (!stored.contains("Ctrl+Alt+P") || stored.contains("clipboard") || stored.contains("fiction-secret-value"))
            return 1;
        bridge.togglePanel("keys");
        if (bridge.panel() != "keys") return 1;
    }
    QSize lastVideo;
    auto actualSize = [&] {
        if (!view.screen() || view.visibility() == QWindow::FullScreen || view.visibility() == QWindow::Maximized) return;
        const auto available = view.screen()->availableGeometry();
        auto borders = view.frameMargins();
        const int title = qMax(32, borders.top() + borders.bottom());
        const auto video = lastVideo.isEmpty() ? QSize(1320, 2848) : lastVideo;
        const auto size = hos::mirrorSize(video, view.devicePixelRatio(), available.size(),
            root->property("toolbarHeight").toInt(), title);
        if (size == view.size()) return;
        const auto center = view.isVisible() ? view.frameGeometry().center() : available.center();
        const auto maxX = qMax(available.left(), available.right() - size.width());
        const auto maxY = qMax(available.top(), available.bottom() - size.height() - title);
        view.resize(size);
        view.setFramePosition({qBound(available.left(), center.x()-size.width()/2, maxX),
                               qBound(available.top(), center.y()-(size.height()+title)/2, maxY)});
    };
    if (!cli.isSet("smoke")) actualSize();
    view.show();
    if (cli.isSet("smoke")) {
        QTimer::singleShot(50, &app, [&] {
            auto keys = root->findChild<QQuickItem *>("keys");
            if (!keys) { qWarning("keys focus item missing"); app.exit(1); return; }
            keys->forceActiveFocus();
            QKeyEvent press(QEvent::KeyPress, Qt::Key_H, Qt::ControlModifier | Qt::AltModifier);
            QCoreApplication::sendEvent(&view, &press);
            if (!bridge.note().contains("当前没有设备会话")) {
                qWarning().noquote() << "shortcut key was not delivered, note:" << bridge.note();
                app.exit(1);
                return;
            }
            app.quit();
        });
        return app.exec();
    }

    QThread thread;
    auto device = new hos::Device;
    bridge.attach(device, screen);
    device->opt = {setup.tool(), cli.value("serial"), cli.value("server"), cli.value("agent"),
                   cli.value("ws").toUShort(), cli.value("grpc").toUShort(), cli.value("control").toUShort()};
    device->opt.managed = managed;
#ifdef Q_OS_MACOS
    QMenuBar menu;
    auto connection = menu.addMenu("设备");
    auto retry = connection->addAction("重新连接", QKeySequence("Ctrl+R"), screen, &Display::retry);
    auto updateRetry = [&] { retry->setEnabled(setup.ready() && setup.available() && !setup.busy()); };
    QObject::connect(&setup, &Setup::changed, &menu, updateRetry);
    updateRetry();
    if (managed) {
        connection->addAction("选择 hdc…", &setup, &Setup::chooseHdc);
        connection->addAction("导入投屏组件…", &setup, &Setup::chooseWheel);
    }
    connection->addSeparator();
    connection->addAction("返回", &bridge, [&] { bridge.action("back"); });
    connection->addAction("主页", &bridge, [&] { bridge.action("home"); });
    auto display = menu.addMenu("显示");
    display->addAction("原始像素大小（最大适合屏幕）", QKeySequence("Ctrl+1"), &view, actualSize);
    auto files = menu.addMenu("保存");
    files->addAction("截图", QKeySequence("Ctrl+S"), &bridge, &Bridge::shoot);
    files->addAction("开始或停止录像", &bridge, &Bridge::toggleRecord);
    files->addAction("选择保存文件夹…", &bridge, &Bridge::chooseDir);
    auto help = menu.addMenu("帮助");
    help->addAction("HosMirror 使用说明", &app, [] {
        QDesktopServices::openUrl(QUrl("https://github.com/ximing/hosmirror#readme"));
    });
#endif
    // One pending GUI notification. A slow or hidden window never builds up a frame queue.
    std::mutex lock;
    QImage latest;
    hos::SurfaceFrame native;
    bool queued = false;
    const bool diagnostic = qEnvironmentVariableIsSet("HOSMIRROR_DIAGNOSTICS");
    QElapsedTimer tick;
    tick.start();
    int frames = 0;
    bool firstFrame = true;
    auto present = [&] {
        QImage next;
        hos::SurfaceFrame pixels;
        {
            std::lock_guard guard(lock);
            next.swap(latest);
            pixels = std::move(native);
            queued = false;
        }
        const auto size = pixels.buffer ? pixels.size : next.size();
        if (!size.isEmpty() && lastVideo != size) {
            lastVideo = size;
            actualSize();
        }
#ifdef Q_OS_MACOS
        ++frames;
        if (diagnostic && (firstFrame || tick.elapsed() >= 5000)) {
            qInfo() << (pixels.buffer ? "VideoToolbox / AVFoundation" : "CPU")
                    << (pixels.buffer ? pixels.size : next.size())
                    << frames << "GUI frames in ms" << tick.restart();
            frames = 0;
            firstFrame = false;
        }
        if (pixels.buffer) { screen->present(std::move(pixels)); return; }
#endif
        if (!next.isNull()) screen->present(std::move(next));
    };
    auto publish = [&](QImage cpu, hos::SurfaceFrame hw) {
        std::lock_guard guard(lock);
        latest = std::move(cpu);
        native = std::move(hw);
        if (queued) return;
        queued = true;
        QMetaObject::invokeMethod(screen, present, Qt::QueuedConnection);
    };
    device->frame = [&](QImage img) { publish(std::move(img), {}); };
#ifdef Q_OS_MACOS
    if (!qEnvironmentVariableIsSet("HOSMIRROR_CPU_RENDER"))
        device->surface = [&](hos::SurfaceFrame img) { publish({}, std::move(img)); };
#endif
    device->status = [&bridge, diagnostic](QString msg) {
        if (diagnostic) qInfo().noquote() << msg;
        QMetaObject::invokeMethod(&bridge, [&bridge, msg] { bridge.setLink(msg); }, Qt::QueuedConnection);
    };
    device->note = [&bridge](QString msg) {
        QMetaObject::invokeMethod(&bridge, [&bridge, msg] { bridge.setNote(msg); }, Qt::QueuedConnection);
    };
    device->recording = [&bridge](bool on) {
        QMetaObject::invokeMethod(&bridge, [&bridge, on] { bridge.setRecording(on); }, Qt::QueuedConnection);
    };
    device->clipCapable = [&bridge](bool on) {
        QMetaObject::invokeMethod(&bridge, [&bridge, on] { bridge.setClipSyncable(on); }, Qt::QueuedConnection);
    };
    device->clipFetched = [&bridge](quint64 token, bool ok, QString text) {
        QMetaObject::invokeMethod(&bridge, [&bridge, token, ok, text] {
            bridge.onClipFetched(token, ok, text);
        }, Qt::QueuedConnection);
    };
    device->clipStored = [&bridge](quint64 token, bool ok) {
        QMetaObject::invokeMethod(&bridge, [&bridge, token, ok] { bridge.onClipStored(token, ok); }, Qt::QueuedConnection);
    };
    device->moveToThread(&thread);
    QObject::connect(screen, &Display::input, device, &hos::Device::input);
    QObject::connect(screen, &Display::touch, device, &hos::Device::touch);
    QObject::connect(screen, &Display::scrolled, device, &hos::Device::scroll);
    QObject::connect(screen, &Display::retry, device, [device] {
        device->stop();
        device->opt.server.clear();
        device->opt.agent.clear();
        device->start();
    });
    QObject::connect(&setup, &Setup::configured, device, [device](const QString &hdc) {
        device->stop();
        device->opt.hdc = hdc;
        device->start();
    });
    if (setup.ready() && setup.available())
        QObject::connect(&thread, &QThread::started, device, &hos::Device::start);
    else bridge.setLink("准备连接");
    QObject::connect(&thread, &QThread::finished, device, &QObject::deleteLater);
    thread.start();
    int code = app.exec();
    QMetaObject::invokeMethod(device, &hos::Device::stop, Qt::BlockingQueuedConnection);
    thread.quit();
    thread.wait();
    return code;
}
#include "main.moc"
