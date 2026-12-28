#pragma once
#include <QString>

namespace hos {
// OH_MD_KEY_I_FRAME_INTERVAL is in milliseconds. 1 would encode every
// picture as an IDR, starving detailed screens of bits for text and icons.
inline QString videoTiming() {
    return QStringLiteral("-iFrameInterval 1000 -repeatInterval 16");
}

// Managed sessions use a pinned pair of Huawei test components, supplied separately.
QString findHdc();
QString componentDir();
QString componentFile(bool video);
bool componentsReady();
void importComponents(const QString &wheel);
inline constexpr auto wheelUrl = "https://mirrors.huaweicloud.com/repository/pypi/xdevice-devicetest/26.0.0.500/xdevice_devicetest-26.0.0.500-py3-none-any.whl";
}
