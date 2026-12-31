#include "scroll.h"

namespace hos {
QPoint ScrollTrace::clampPoint(QPoint p, QSize screen) {
    return {qBound(0, p.x(), screen.width() - 1), qBound(0, p.y(), screen.height() - 1)};
}

bool ScrollTrace::inside(QPoint p, QSize screen) {
    return p.x() >= 0 && p.y() >= 0 && p.x() < screen.width() && p.y() < screen.height();
}

QPoint ScrollTrace::restart(QPoint from, QPoint step, QSize screen) {
    int x = from.x();
    int y = from.y();
    if (step.x() > 0) x = screen.width() / 5;
    else if (step.x() < 0) x = screen.width() * 4 / 5;
    if (step.y() > 0) y = screen.height() / 5;
    else if (step.y() < 0) y = screen.height() * 4 / 5;
    return clampPoint({x, y}, screen);
}

void ScrollTrace::go(QPoint delta, QList<ScrollStep> *out) {
    QPoint next = at + delta;
    for (int guard = 0; guard < 8 && !inside(next, screen); ++guard) {
        QPoint edge = clampPoint(next, screen);
        if (edge != at) out->append({ScrollStep::Move, edge});
        QPoint step = next - edge;
        QPoint again = restart(edge, step, screen);
        if (again == edge) {
            at = edge;
            return;
        }
        out->append({ScrollStep::Up, edge});
        out->append({ScrollStep::Down, again});
        at = again;
        next = at + step;
    }
    next = clampPoint(next, screen);
    if (next != at) out->append({ScrollStep::Move, next});
    at = next;
}

void ScrollTrace::feed(QPoint where, QPoint delta, QSize nextScreen, QList<ScrollStep> *out) {
    if (nextScreen.isEmpty() || delta.isNull() || !out) return;
    if (live && screen != nextScreen) finish(out);
    if (!live) {
        live = true;
        screen = nextScreen;
        anchor = clampPoint(where, screen);
        at = anchor;
        carried = {};
        finger = false;
    }
    if (!finger) {
        carried += delta;
        if (qAbs(carried.x()) < slop && qAbs(carried.y()) < slop) return;
        finger = true;
        out->append({ScrollStep::Down, anchor});
        at = anchor;
        go(carried, out);
        return;
    }
    go(delta, out);
}

void ScrollTrace::finish(QList<ScrollStep> *out) {
    if (finger && out) out->append({ScrollStep::Up, at});
    live = finger = false;
    carried = {};
}
}
