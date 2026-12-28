#pragma once
#include <QString>

namespace hos {
// Managed sessions use a pinned pair of Huawei test components, supplied separately.
QString findHdc();
QString componentDir();
QString componentFile(bool video);
bool componentsReady();
void importComponents(const QString &wheel);
inline constexpr auto wheelUrl = "https://mirrors.huaweicloud.com/repository/pypi/xdevice-devicetest/26.0.0.500/xdevice_devicetest-26.0.0.500-py3-none-any.whl";
}
