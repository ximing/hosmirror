#pragma once
#include <QHash>
#include <QString>
#include <QStringList>

namespace hos {
// OH_MD_KEY_I_FRAME_INTERVAL is in milliseconds. 1 would encode every
// picture as an IDR, starving detailed screens of bits for text and icons.
inline QString videoTiming() {
    return QStringLiteral("-iFrameInterval 1000 -repeatInterval 16");
}

// The only uitest daemons this app starts. A later launch may reclaim these
// after a crash. Any other uitest command is left alone.
inline QString agentDaemonCommand() {
    return QStringLiteral("uitest start-daemon singleness");
}
inline QString videoDaemonCommand() {
    return QStringLiteral("uitest start-daemon singleness --extension-name libscreen_casting.z.so "
        "-m 0 -screenId 0 -scale 1 -frameRate 60 -bitRate 33554432 -p 5000 ") + videoTiming();
}

enum class DaemonSession { Idle, Own, Other };

QHash<QString, QString> parseDaemonList(const QString &ps);
DaemonSession classifyDaemonSession(const QHash<QString, QString> &daemons, const QStringList &uitestPids);

// Managed sessions use a pinned pair of Huawei test components, supplied separately.
QString findHdc();
QString componentDir();
QString componentFile(bool video);
bool componentsReady();
void importComponents(const QString &wheel);
inline constexpr auto wheelUrl = "https://mirrors.huaweicloud.com/repository/pypi/xdevice-devicetest/26.0.0.500/xdevice_devicetest-26.0.0.500-py3-none-any.whl";
}
