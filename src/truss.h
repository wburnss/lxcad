#pragma once

#include <QList>
#include <QPair>
#include <QString>
#include <QVector3D>

// A truss series from a maker's catalogue: its section, and the straight
// lengths it is sold in with their weights.
struct TrussModel {
    enum Shape { Tube, Ladder, Triangle, Square, Rectangle };
    struct Section {
        double length; // mm
        double weight; // kg
    };
    // A corner block: legs from a node, `angle` apart (90 for a T or a cross).
    struct Corner {
        double angle; // between two legs, degrees
        int ways;     // 2 legs, 3 (a T) or 4 (a cross)
        double leg;   // node to the end of a leg, mm
        double weight;
    };

    QString id;     // stable, saved in plans: "asd-sz290"
    QString maker;  // "ASD"
    QString series; // "SZ 290"
    Shape shape = Square;
    double width = 290;  // outer, across the run, mm
    double height = 290; // outer, mm
    double chord = 50;   // main tube diameter, mm
    QList<Section> sections;
    QList<Corner> corners;

    QString label() const { return maker + QLatin1Char(' ') + series; }
    // The straight lengths that make up `length`, longest first, the fewest
    // pieces that come within 5 mm of it; empty when nothing comes close
    // enough, and then `built` says the nearest shorter run.
    QList<Section> split(double length, double *built = nullptr) const;
    // The tube centres across the run (y) and up from the bottom (z), mm.
    QList<QPair<double, double>> chords() const;
    // The pieces of a run: `parts` when they were laid one by one and still
    // add up to it, else split().
    QList<Section> pieces(double length, const QList<double> &parts, double *built = nullptr) const;
    // Where the pieces of a run of `length` meet, ends included, mm along it.
    QList<double> joints(double length, const QList<double> &parts = {}) const;
    // The diagonals of its side faces, for 3D: segments in mm, x along the
    // run from its start, y across, z up from the trim.
    QList<QPair<QVector3D, QVector3D>> braces(double length, const QList<double> &parts = {}) const;

    const Corner *corner(double angle, int ways) const;
    // How far out from the node of a corner its legs start clear of each other, mm.
    double hubOffset(double angle, int ways) const;

    static const QList<TrussModel> &catalogue();
    static const TrussModel *find(const QString &id);
};
