#pragma once

#include <QList>
#include <QString>
#include <QVector3D>

struct TrussModel;

// A rig's structure worked out as a 3D frame: each truss a Timoshenko beam
// (its bending from its chords, its shear and torsion from its lacing), held
// up by its hoists. Units: mm, N, MPa.
namespace Structure {

struct Section {
    double EA = 0;        // N
    double EIy = 0, EIz = 0; // N·mm², about the local y (across) and z (up) axes
    double GJ = 0;        // N·mm²
    double GAy = 0, GAz = 0; // shear stiffness across and up, N
    double kgPerMeter = 0;
};

// A truss's section from its chords and lacing, aluminium (EN AW 6082 T6).
// Without a model: a plain ø 48.3 aluminium pipe, 4 mm thick, or as thick as
// its weight a metre says when it is given.
Section sectionOf(const TrussModel *model, double pipeKgPerMeter = 0);
// A plain pipe's wall, mm, from its weight a metre (0: 4 mm).
double pipeWall(double kgPerMeter);

struct Node {
    QVector3D at;          // mm
    bool support = false;  // a hoist: held up, free to turn and (nearly) to swing
    double load = 0;       // N, down
    QVector3D chain;       // a hoist's: towards where its chain is hung; none, straight up
};

struct Element {
    int a = 0, b = 0;
    Section section;
    QVector3D up;          // the section's local z, square to a -> b
    double load = 0;       // N/mm down, along its length
};

enum class Problem {
    None,
    Empty,     // nothing to work out
    NoHoist,   // no hoist holds it
    OneHoist,  // one hoist cannot hold it level
    Floating,  // part of it hangs on no hoist
    Tips,      // its hoists in a line, its load off it: it would tip over
    NoLength,  // an element of no length
    Swings,    // its chains all lean one way: it would swing until plumb
};

struct Result {
    bool ok = false;
    Problem problem = Problem::None; // why not, when not ok
    QList<double> reactions;    // a hoist's: its chain's pull, N; 0 for a free node
    QList<double> vertical;     // the part of it up, N
    QList<bool> slack;          // a support that would have to push down: let go
    QList<QVector3D> displacement; // mm
    QList<double> moment;       // an element's largest bending moment, N·mm
    QList<double> shear;        // and its largest shear, N
    QList<double> axial;        // and its pull along it (+), or push (−), N
    double swing = 0;           // how far it moves sideways on its chains to hang still, mm
};

Result solve(const QList<Node> &nodes, const QList<Element> &elements);

constexpr double kGravity = 9.81;           // N a kg
constexpr double kAluminiumE = 70000;       // MPa
constexpr double kAluminiumG = 26300;       // MPa
constexpr double kAluminiumDensity = 2.7e-6; // kg/mm³

} // namespace Structure
