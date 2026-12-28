#pragma once
#include "video.h"
#include <QWindow>

class VideoSurface {
    struct Impl;
    std::shared_ptr<Impl> p;
public:
    VideoSurface();
    ~VideoSurface();
    void place(QWindow *window, QRectF rect, bool shown);
    bool showFrame(const hos::SurfaceFrame &frame);
    QImage snapshot(const hos::SurfaceFrame &frame);
};
