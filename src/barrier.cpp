#include "barrier.h"

#include "plan.h"

#include <QtMath>

#include <cmath>

namespace Barrier {

Layout layout(const Tape &t) {
    Layout l;
    const double r = qDegreesToRadians(t.rotation);
    l.middle = t.middle();
    l.along = QPointF(std::cos(r), std::sin(r));
    QPointF across(std::sin(r), -std::cos(r));
    // Toward -Y; along Y, toward -X.
    if (across.y() > 1e-6 || (std::abs(across.y()) <= 1e-6 && across.x() > 0))
        across = -across;
    l.audience = t.flip ? -across : across;
    l.length = t.size().width();
    l.depth = t.size().height();
    l.base = t.base;
    l.tall = t.tall;
    l.sections = std::max(1, int(std::lround(l.length / section)));
    return l;
}

} // namespace Barrier
