#pragma once

#include <functional>
#include <QColor>
#include <QImage>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QTransform>

class QPainter;
class Plan;
struct GdtfType;

// How the plan is drawn: the window passes the theme's colors, the PDF
// passes ink on paper.
struct PlanStyle {
    QColor background = Qt::white;
    QColor ink = Qt::black;
    QColor muted = QColor(140, 140, 140);
    QColor grid = QColor(225, 225, 225);
    QColor accent = QColor(0, 120, 215);
    QColor accentInk = Qt::white;
    QColor conflict = QColor(210, 40, 40);
    QColor symbolFill = QColor(245, 245, 245);
    QColor tape = QColor(200, 120, 0);   // measuring tapes with no layer color
    double labelPx = 12;   // text size for labels, in device pixels
    double lineWidth = 1;  // in device pixels
    // Times lineWidth for the fixtures' outlines, and for the truss, pipes
    // and stands' (a sheet page's own line weights).
    double fixtureLine = 1;
    double structureLine = 1;
    bool showGrid = true;
    bool showUnderlay = true; // the CAD drawings under the plan
    // Or them drawn already into this picture, laid on with this transform.
    const QImage *underlayImage = nullptr;
    QTransform underlayImageTransform;
    // "+uuid": that drawing alone; "-uuid": all but it; empty: all of them.
    QString underlayFocus;
    bool showSelection = true;
    bool showPatch = true;
    bool showIds = true;
    bool showDirections = false; // upstage, downstage, stage left and right at the edges
    bool showHanging = false;    // trusses on hoists also as they hang still, bent (larger)
    bool showHeights = false;
    bool showHoistLabels = true; // each hoist's name and load by it (a selected one's always)    // in an elevation: how low and how high each truss reaches, by its name
    bool sheet = false;    // the printed sheet: its labels have offsets of their own, in paper mm
    double dpmm = 1;       // on the sheet: device pixels a millimetre of paper
    // As Capture prints: symbols filled with their full color, black outlined,
    // and the patch in a tag of that color against the symbol.
    bool solidSymbols = false;
    bool patchTags = false;
};

struct Pipe;
struct Tape;
struct TrussModel;

namespace PlanRenderer {

// A truss seen from above: its chords, the diagonals of its faces, and a
// plate across at each joint between the straight lengths it is built from.
void paintTruss(QPainter &painter, const QTransform &t, const Pipe &p, const TrussModel &truss, const QColor &ink,
                const PlanStyle &style, double pxPerMeter);

// A shape drawn on the plan (not a measuring tape): its outline in `ink`; a
// box with its top height in the middle, a drape as a wavy line.
void paintShape(QPainter &painter, const QTransform &t, const Tape &shape, const QColor &ink, const PlanStyle &style);
// A note: its text in a clear frame, an arrow to what it points at. Its frame, in the painter's coordinates.
QRectF paintNote(QPainter &painter, const QTransform &t, const Tape &note, const QColor &ink, const PlanStyle &style);
// A dimension: extension lines, the line with its arrows, its distance in metres. Where the distance is.
QRectF paintDimension(QPainter &painter, const QTransform &t, const Tape &dimension, const QColor &ink, const PlanStyle &style);
// A horseshoe magnet `size` pixels high centred on `at`, its poles in `poles`:
// where something drawn or moved holds on something else.
void paintMagnet(QPainter &painter, const QPointF &at, double size, const QColor &body, const QColor &poles);
// What a dimension reads: its words, then the distance.
QString dimensionText(const Tape &dimension);

// Plan millimetres to device pixels, with `pxPerMeter` and the plan point
// `center` in the middle of `viewport`. Y goes up the plan (upstage) and
// down the screen.
QTransform transform(const QRectF &viewport, const QPointF &center, double pxPerMeter);

// Where a label was drawn, in device pixels: a pipe's "name" (with its
// trim), a fixture's "id" bubble or its "patch".
struct LabelBox {
    QString uuid;
    QString part;
    QRectF rect;
};

// The look of the printed sheet, `dpmm` device pixels to a paper millimetre.
PlanStyle sheetStyle(double dpmm, bool small = false);
// The CAD drawings laid under the plan, as `paint` draws them first.
void paintUnderlays(QPainter &painter, const Plan &plan, const QTransform &toDevice, const QRectF &viewport, const PlanStyle &style);
// The sections standing in the room, in an elevation as `paintElevation` draws them first.
void paintStandingUnderlays(QPainter &painter, const Plan &plan, const QTransform &toDevice, const QRectF &viewport,
                            const PlanStyle &style, const QString &view);
// Draws the plan; `labels`, when given, collects where its labels went.
void paint(QPainter &painter, const Plan &plan, const QTransform &toDevice, const QRectF &viewport,
           const PlanStyle &style, QList<LabelBox> *labels = nullptr);

// The front ("front") or side ("side") elevation: the floor, the heights,
// and what stands and hangs over it, with each fixture's beam. `t` maps the
// view's (u, v) millimetres to device pixels as `transform` does.
// With `rig`, that draws the rig itself (the sheet's, from the 3D models),
// and only the names and Fixture IDs go over it.
// On the sheet its labels go where they were moved to, and `labels` gets
// where each went, as `paint` gives them.
void paintElevation(QPainter &painter, const Plan &plan, const QTransform &t, const QRectF &viewport,
                    const PlanStyle &style, const QString &view, const std::function<void()> &rig = {},
                    QList<LabelBox> *labels = nullptr);

// The body color for a fixture outlined in `c`: the color mixed 60 % of the
// way to white, so the outline stands out on it.
QColor tint(const QColor &c);

// One fixture type's symbol, centered on `at` in device pixels, for a
// legend or a placement preview.
void paintSymbol(QPainter &painter, const GdtfType *type, const QPointF &at, double pxPerMeter,
                 double rotation, const QColor &fill, const QColor &ink, double lineWidth);

} // namespace PlanRenderer
