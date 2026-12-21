#pragma once

#include <QPointF>

struct Tape;

// A crash barrier (a box of role "barrier") laid in sections along its length:
// a foot plate the crowd stands on, on its audience side, a panel and its top
// rail, and the frames bracing it from behind, as the steel barriers of a
// festival's pit are.
namespace Barrier {
constexpr double section = 1000; // mm, a section's length, as a maker's are
struct Layout {
    QPointF middle;     // on the plan, mm
    QPointF along;      // a unit along its length
    QPointF audience;   // a unit across it, toward its audience
    double length = 0, depth = 0, base = 0, tall = 0;
    int sections = 1;
};
// Its audience on the side of it toward -Y (toward the front of house), or the other when flipped.
Layout layout(const Tape &t);
}
