#pragma once
#include <QSize>
#include <QtMath>

namespace hos {
// Use one backing pixel per source pixel whenever the available desktop permits it.
// Keep chrome outside the image and leave room for the native window frame.
inline QSize mirrorSize(QSize pixels, qreal dpr, QSize available, int chrome, int frameHeight) {
    if (pixels.isEmpty() || dpr <= 0) return {};
    const auto maxVideo = QSize(qMax(1, available.width()-32),
                                qMax(1, available.height()-frameHeight-24-chrome));
    QSize video(qCeil(pixels.width()/dpr), qCeil(pixels.height()/dpr));
    if (video.width() > maxVideo.width() || video.height() > maxVideo.height())
        video.scale(maxVideo, Qt::KeepAspectRatio);
    return QSize(qMax(356, video.width()), qMax(530, video.height()+chrome));
}
}
