#pragma once

#include <QList>
#include <QPointF>
#include <QString>
#include <QVector3D>

#include <array>

struct Tape;

// A line array's cabinet, as its maker publishes it: its size (width across,
// height of its front, depth back), its weight, the angles its rigging sets
// between it and the next, and the frame (bumper) it is flown from.
struct ArrayModel {
    QString id;
    QString maker;
    QString name;
    double width, height, depth; // mm
    double weight;               // kg
    QList<double> angles;        // degrees between two cabinets, as its rigging allows
    QString frame;               // its flying frame
    double frameWeight;          // kg
    double frameHeight;          // mm
    int most;                    // cabinets a frame may take, at most
    bool frameEstimated;         // the frame's weight not published: an estimate
    // A sub flown in a column: the SubModel (subwoofer.h) of the same id.
    bool isSub() const;
    static const QList<ArrayModel> &all();
    static const ArrayModel *find(const QString &id);
};

// A hung line array: its frame and cabinets as boxes, each eight corners on
// the plan (mm: x, y on the plan, z up): top-front-left, top-front-right,
// bottom-front-right, bottom-front-left, then the same at the back.
struct ArrayShape {
    using Box = std::array<QVector3D, 8>;
    Box frame;
    QList<Box> cabinets;
    QVector3D pickup;   // where it is hung: the middle of its frame's top
    double lowest = 0;  // its lowest point, mm
    double kg = 0;      // all of it
};

namespace LineArray {
// Its shape where it is: from the tape's model, cabinets, angles, site and top.
ArrayShape shape(const Tape &t);
// Where it is hung, seen from above.
QPointF hangPoint(const Tape &t);
// Lays its outline on the plan (a, b, base, tall) round its shape, hung at `hang`.
void fit(Tape &t, const QPointF &hang);
// A new one of `model`: `count` cabinets, a gentle curve down its length.
void setUp(Tape &t, const QString &model, int count);
// The smallest rectangle round `points` (a symbol drawn in many lines, say):
// its middle, its turn (across its longer side, its front, -Y turned, toward
// -Y, -180 to 180) and its sides, mm.
void footprint(const QList<QPointF> &points, QPointF *middle, double *rotation, double *length, double *thick);
// Whether a column of flown subs' cabinet `index`, from the top, is turned back:
// in a cardioid column, the third of every four.
bool turned(const Tape &t, int index);
// The angle nearest `degrees` its rigging allows.
double allowed(const ArrayModel &m, double degrees);
}
