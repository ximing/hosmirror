#include "device.h"
#include <QCommandLineParser>
#include <QGuiApplication>
#include <QPainter>
#include <QQuickPaintedItem>
#include <QQuickView>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
#include <mutex>

class Display : public QQuickPaintedItem {
    Q_OBJECT
    QImage image;
    QRectF rect;
    bool held = false;
    QPoint point;
public:
    Display() { setAcceptedMouseButtons(Qt::LeftButton); setFlag(ItemAcceptsInputMethod); }
    void present(QImage next) {
        if (next.size() != image.size()) release();
        image = std::move(next);
        fit();
        update();
    }
    void paint(QPainter *painter) override {
        if (!image.isNull()) painter->drawImage(rect, image);
    }
signals:
    void touch(QString action, QPoint pos);
    void retry();
    void input(QString text);
private:
    void geometryChange(const QRectF &next, const QRectF &old) override {
        QQuickPaintedItem::geometryChange(next, old);
        fit();
    }
    void fit() {
        if (image.isNull()) { rect = {}; return; }
        rect = QRectF(QPointF(), QSizeF(image.size()).scaled(size(), Qt::KeepAspectRatio));
        rect.moveCenter(boundingRect().center());
    }
    QPoint map(QPointF p) const {
        return {qBound(0, int((p.x()-rect.x()) * image.width()/rect.width()), image.width()-1),
                qBound(0, int((p.y()-rect.y()) * image.height()/rect.height()), image.height()-1)};
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (!rect.contains(e->position())) return;
        forceActiveFocus();
        held = true;
        point = map(e->position());
        emit touch("touchDown", point);
    }
    void keyPressEvent(QKeyEvent *e) override {
        if (!e->text().isEmpty() && e->text().front().isPrint()) emit input(e->text());
        else e->ignore();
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
};

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    QCoreApplication::setApplicationName("HosMirror");
    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addOptions({
        {"serial", "HDC target", "serial"},
        {"hdc", "Path to hdc", "path", QStandardPaths::findExecutable("hdc")},
        {"server", "Deploy a supplied video extension", "file"},
        {"agent", "Deploy a supplied control agent", "file"},
        {"ws", "Attach to a loopback WebSocket port", "port"},
        {"grpc", "Attach to a loopback h2c port", "port"},
        {"control", "Forwarded UiTest RPC port", "port"},
        {"smoke", "Load the UI without contacting devices, then exit"}
    });
    cli.process(app);
    for (auto name : {"ws", "grpc", "control"})
        if (cli.isSet(name) && !cli.value(name).toUShort()) cli.showHelp(2);
    const bool local = cli.isSet("ws") || cli.isSet("grpc");
    if (cli.isSet("agent") != cli.isSet("server") || (local && cli.isSet("agent")) ||
        (!local && cli.isSet("control"))) cli.showHelp(2);

    qmlRegisterType<Display>("HosMirror", 1, 0, "Display");
    QQuickView view;
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.setTitle("HosMirror");
    view.setMinimumSize({320, 460});
    view.setSource(QUrl("qrc:/src/Main.qml"));
    if (view.status() != QQuickView::Ready) return 1;
    auto root = view.rootObject();
    auto screen = root->findChild<Display *>("screen");
    if (!screen) return 1;
    view.show();
    if (cli.isSet("smoke")) {
        QTimer::singleShot(250, &app, &QCoreApplication::quit);
        return app.exec();
    }

    QThread thread;
    auto device = new hos::Device;
    device->opt = {cli.value("hdc"), cli.value("serial"), cli.value("server"), cli.value("agent"),
                   cli.value("ws").toUShort(), cli.value("grpc").toUShort(), cli.value("control").toUShort()};
    // Bound the render queue to one image even while the window is occluded.
    std::mutex lock;
    QImage latest;
    device->frame = [&](QImage frame) {
        std::lock_guard guard(lock);
        latest = std::move(frame);
    };
    QTimer render;
    QObject::connect(&render, &QTimer::timeout, screen, [&] {
        QImage next;
        { std::lock_guard guard(lock); next.swap(latest); }
        if (!next.isNull()) screen->present(std::move(next));
    });
    render.start(8);
    device->status = [root](QString msg) {
        QMetaObject::invokeMethod(root, [root, msg] { root->setProperty("status", msg); },
                                  Qt::QueuedConnection);
    };
    device->moveToThread(&thread);
    QObject::connect(screen, &Display::input, device, &hos::Device::input);
    QObject::connect(screen, &Display::touch, device, &hos::Device::touch);
    QObject::connect(screen, &Display::retry, device, [device] {
        device->stop();
        device->opt.server.clear();
        device->opt.agent.clear();
        device->start();
    });
    QObject::connect(&thread, &QThread::started, device, &hos::Device::start);
    QObject::connect(&thread, &QThread::finished, device, &QObject::deleteLater);
    thread.start();
    int code = app.exec();
    QMetaObject::invokeMethod(device, &hos::Device::stop, Qt::BlockingQueuedConnection);
    thread.quit();
    thread.wait();
    return code;
}
#include "main.moc"
