#pragma once
#include "companion.h"
#include <QFileDialog>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSettings>
#include <QTemporaryFile>
#include <QDesktopServices>

class Setup final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
public:
    Setup(bool enabled, const QString &tool) : enabled_(enabled), tool_(tool) {
        if (enabled_) {
            if (tool_.isEmpty()) tool_ = QSettings().value("connection/hdc").toString();
            ready_ = hos::componentsReady();
        }
    }
    QString tool() const { return tool_; }
    bool available() const { return !enabled_ || (QFileInfo(tool_).isExecutable() && QFileInfo(tool_).isFile()); }
    bool ready() const { return !enabled_ || ready_; }
    bool busy() const { return busy_; }
    QString message() const { return message_; }
    Q_INVOKABLE void chooseHdc() {
        if (!enabled_ || busy_) return;
        const auto file = QFileDialog::getOpenFileName(nullptr, "选择 HarmonyOS SDK 中的 hdc", "/Applications");
        if (file.isEmpty()) return;
        if (QFileInfo(file).fileName() != "hdc" || !QFileInfo(file).isExecutable()) {
            message_ = "请选中可以运行的 hdc 文件。";
        } else {
            tool_ = file;
            QSettings().setValue("connection/hdc", file);
            message_.clear();
        }
        emit changed();
        if (ready() && available()) emit configured(tool_);
    }
    Q_INVOKABLE void toolsPage() {
        QDesktopServices::openUrl(QUrl("https://developer.huawei.com/consumer/cn/download/"));
    }
    Q_INVOKABLE void chooseWheel() {
        if (!enabled_ || busy_) return;
        const auto file = QFileDialog::getOpenFileName(nullptr, "导入 xdevice-devicetest 26.0.0.500", {}, "Python wheel (*.whl)");
        if (!file.isEmpty()) install(file);
    }
    Q_INVOKABLE void download() {
        if (!enabled_ || busy_ || ready_) return;
        message_ = "正在从华为云下载组件…";
        busy_ = true;
        emit changed();
        QNetworkRequest req(QUrl(QString::fromLatin1(hos::wheelUrl)));
        req.setTransferTimeout(30000);
        auto reply = net.get(req);
        connect(reply, &QNetworkReply::downloadProgress, this, [this, reply](qint64 bytes, qint64 total) {
            if (bytes > 8*1024*1024 || total > 8*1024*1024) { reply->abort(); return; }
            if (total > 0) {
                message_ = QString("正在下载组件  %1%").arg(bytes*100/total);
                emit changed();
            }
        });
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            reply->deleteLater();
            busy_ = false;
            QTemporaryFile wheel;
            const auto bytes = reply->readAll();
            if (reply->error() || !wheel.open() || wheel.write(bytes) != bytes.size() || !wheel.flush()) {
                message_ = "下载未完成。请重试，或导入官方 .whl 文件。";
                emit changed();
                return;
            }
            wheel.close();
            install(wheel.fileName());
        });
    }
signals:
    void changed();
    void configured(QString hdc);
private:
    void install(const QString &path) {
        try {
            hos::importComponents(path);
            ready_ = true;
            message_.clear();
        } catch (const QString &why) { message_ = why; }
        emit changed();
        if (ready() && available()) emit configured(tool_);
    }
    bool enabled_ = false, ready_ = false, busy_ = false;
    QString tool_, message_;
    QNetworkAccessManager net;
};
