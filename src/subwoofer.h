#pragma once

#include "linearray.h"

#include <QList>
#include <QString>

struct Tape;

// A subwoofer, as its maker publishes it: its size (width across, height,
// depth back to front), its weight, and whether it is cardioid of itself (a
// driver of its own firing back).
struct SubModel {
    QString id;
    QString maker;
    QString name;
    double width, height, depth; // mm
    double weight;               // kg
    bool cardioid;               // a rear-firing driver of its own
    int drivers;                 // facing front
    double inches;               // their size
    static const QList<SubModel> &all();
    static const SubModel *find(const QString &id);
};

// A block of subs on the floor (or on a stage): side by side, stacked, each
// a box of eight corners on the plan (mm), as ArrayShape::Box orders them,
// its front the way it fires: a cabinet turned back, for a cardioid set-up,
// has its front at the block's back.
struct SubShape {
    struct Cabinet {
        ArrayShape::Box box;
        bool turned = false;
    };
    QList<Cabinet> cabinets;
    double kg = 0;
};

namespace Subwoofer {
// Its cabinets where they stand: from the tape's model, how many side by side,
// how many high, and which are turned back.
SubShape shape(const Tape &t);
// Whether the cabinet `across` along, `up` from the floor of the block, is turned back.
bool turned(const Tape &t, int across, int up);
// Lays its outline on the plan (a, b, tall) round its cabinets, about its middle.
void fit(Tape &t);
}
