#pragma once
#include <QList>
#include <QPoint>
#include <QPointF>
#include <QSize>

namespace hos {
// Positive y moves the finger down, and the content follows it down.
// Qt already folds macOS natural scrolling into the delta sign.
inline QPointF wheelToDevice(QPoint pixel, QPoint angle, QSize source, QSize view) {
    if (!pixel.isNull()) {
        if (source.isEmpty() || view.isEmpty()) return {};
        return {pixel.x() * double(source.width()) / view.width(),
                pixel.y() * double(source.height()) / view.height()};
    }
    // One mouse notch is 120 eighths of a degree. Keep it long enough to scroll
    // a phone list instead of landing as a tap.
    return {angle.x() * (160.0 / 120.0), angle.y() * (160.0 / 120.0)};
}

inline QPointF shiftScroll(QPointF delta, bool shift) {
    if (shift && qAbs(delta.y()) >= qAbs(delta.x())) return {delta.y(), 0};
    return delta;
}

struct ScrollStep {
    enum Kind { Down, Move, Up } kind;
    QPoint at;
};

// Turns a stream of wheel deltas into one finger drag. The uitest axis calls
// accept only a point, so they cannot carry a distance.
class ScrollTrace {
public:
    static constexpr int slop = 24;
    bool tracking() const { return live; }
    void feed(QPoint where, QPoint delta, QSize screen, QList<ScrollStep> *out);
    void finish(QList<ScrollStep> *out);
private:
    bool live = false;
    bool finger = false;
    QSize screen;
    QPoint anchor;
    QPoint at;
    QPoint carried;
    static QPoint clampPoint(QPoint p, QSize screen);
    static bool inside(QPoint p, QSize screen);
    static QPoint restart(QPoint from, QPoint step, QSize screen);
    void go(QPoint delta, QList<ScrollStep> *out);
};
}
