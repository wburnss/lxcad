#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <algorithm>
#include <memory>
#include <QLineF>
#include <QMatrix4x4>
#include <QHash>
#include <QMap>
#include <QSet>
#include <QObject>
#include <QPointF>
#include <QImage>
#include <QPainterPath>
#include <QPolygonF>
#include <QQuaternion>
#include <QVector3D>
#include <QSizeF>
#include <QRectF>
#include <QStringList>
#include <QTransform>
#include <QVariantList>
#include <QVariantMap>

class Library;
struct GdtfType;
class QPainter;
struct CadDrawing;
struct PlanStyle;

// A pipe, a bar or a truss that fixtures hang on, seen from above.
// Plan coordinates are millimetres, as in MVR: X towards stage right as the
// audience sees it, Y upstage, Z up from the stage floor.
// A floor stand's base: a round steel plate a tube stands up from.
struct StandBase {
    QString id;
    QString name;
    double diameter; // mm
    double thickness; // mm
    double weight;    // kg
    static const StandBase *find(const QString &id);
    static const QList<StandBase> &all();
};

struct Pipe {
    QString uuid;
    QString name;
    QPointF a, b;
    double height = 6000;
    QString layer;  // the layer it is in
    QString truss;  // a TrussModel id, or empty for a plain ø 48 pipe
    double kgPerMeter = 0; // a plain pipe's weight a metre, kg, as given; 0: ø 48.3 × 4 aluminium taken
    bool hangs = false;    // its structure kept where it hangs still on its chains
    QString group;  // the group it moves and is picked with, if any
    QString color;  // "#rrggbb" of its own, or empty for its layer's
    bool labelHidden = false; // its name and trim left off the plan
    // Named apart from the structure it is part of (Plan::positionName): a
    // position of its own.
    bool ownName = false;
    QPointF labelOffset;      // its name and trim moved from where they go, mm
    QPointF sheetLabelOffset; // the same on the printed sheet, which has its own
    // On the sheet's elevations, "front:name" and "side:name": paper mm, +y up.
    QHash<QString, QPointF> viewOffsets;
    double sheetLabelSize = 1; // its text on the sheet, times the usual size
    QList<double> parts; // the truss lengths it was laid from, in order from a; empty: worked out
    // Turned about its own length, degrees (right hand round a -> b), about
    // the middle of its section: a square truss on its edge, a triangle point down.
    double roll = 0;
    // How much higher b is than a, mm: a sloping truss, or a tower when a
    // and b meet seen from above. `height` is a's.
    double rise = 0;
    // A truss corner block instead of a run: `a` is its node, `b` the end of
    // its first leg, and its `ways` legs are `corner` degrees apart, turning
    // anticlockwise when positive.
    double corner = 0;
    int ways = 0;
    // A floor stand: a tube standing on this round base (a StandBase id), a
    // and b together, `rise` its tube; fixtures stand on its top.
    QString base;
    // How high a stand's top can be set above what its base stands on, mm.
    static constexpr double kStandLowest = 1250, kStandHighest = 2500;

    bool isStand() const { return !base.isEmpty(); }
    // Where a fixture on a stand stands: the top of its tube.
    double standTop() const { return height + rise + halfSection(); }
    bool isCorner() const { return ways > 0; }
    // A corner's leg ends, seen from above and in 3D (at the trim level).
    QList<QPointF> legEnds() const;
    QList<QVector3D> legEnds3d() const;
    // A two-way corner's leg `leg` is mitred where it meets the other: with
    // `n` its tubes' sideways axis (world), a tube point x along the leg (from
    // the node) and y across is kept when x >= slope · y; `past` is how far
    // the leg reaches back beyond the node for its outer side, half its width
    // times |slope|. False when the corner has no mitre.
    bool mitre(int leg, const QVector3D &n, double halfWidth, double *slope, double *past) const;

    QPointF center() const { return (a + b) / 2; }
    // Seen from above.
    double length() const;
    // End to end in 3D, slope and all.
    double trueLength() const;
    bool isLevel() const { return std::abs(rise) < 0.5; }
    // a and b at their trim heights.
    QVector3D a3() const { return QVector3D(float(a.x()), float(a.y()), float(height)); }
    QVector3D b3() const { return QVector3D(float(b.x()), float(b.y()), float(height + rise)); }
    // Half its section's height: the middle of its section is this far above the trim line.
    double halfSection() const;
    // Its frame: along a -> b, across (left of along, level when unrolled),
    // up; turned by its roll about along.
    void frame(QVector3D *along, QVector3D *across, QVector3D *up) const;
    // Turns its frame to `across` (with `along` already set by a and b), as a roll.
    void setAcross(const QVector3D &across);
};

// A measuring tape laid on the plan: a graduated line, to read distances off
// it. Or, with a `kind`, a plain shape drawn on the plan (the stage edge, a
// set piece, a note's arrow): a line or an arrow from `a` to `b`, or a
// rectangle or an ellipse with `a` and `b` at opposite corners, turned
// `rotation` degrees about its middle. A note is text written at `a`, with
// an arrow to `b` unless they are the same point. A dimension marks the
// distance from `a` to `b`, drawn `offset` aside of them.
struct Tape {
    QString uuid;
    QPointF a, b;
    QString layer;
    bool centered = false; // reads from 0 in its middle, out to both ends
    QString group;
    QString kind;          // empty for a tape; "line", "arrow", "rect", "ellipse", "box", "drape", "note", "dimension"
    double rotation = 0;   // rect, ellipse and box, degrees counter-clockwise
    bool filled = false;   // rect and ellipse: a tint of its color inside
    QString color;         // "#rrggbb" of its own, or empty for its layer's
    // A box is a rectangle with a volume: a riser, a podium, a set piece. A
    // drape (a leg, a border, a backdrop) hangs along a line from `a` to `b`.
    double base = 0;       // its underside (a drape's hem), above the floor, mm
    double tall = 1000;    // how high it stands from there, mm
    bool heightHidden = false; // a box: its height left off the plan
    bool stage = false;        // a box: a stage or deck, what is put on the floor over it stands on its top
    // What a box is, when more than a box: "wall" (a door put in it cuts it,
    // Plan::addDoor), "barrier" (a crash barrier), "sub" (a subwoofer or a
    // stack of them), "array" (a hung line array). Walls and barriers are
    // laid along their length (their width), as thick as their depth.
    QString role;
    bool isWall() const { return isBox() && role == QLatin1String("wall"); }
    // A line array of a maker's cabinets (linearray.h): `arrayCount` of
    // `arrayModel` hung from their frame, its top `arrayTop` mm up, turned
    // down `arraySite` degrees, each opened from the one over it by its
    // `arraySplays` angle; facing the way its rotation turns -Y. Its outline
    // on the plan, base and tall follow from them. No model: a plain volume.
    QString arrayModel;
    int arrayCount = 0;
    QList<double> arraySplays;
    double arraySite = 0;
    double arrayTop = 0;
    // Subs may hang so too, their model a SubModel's, some turned back when `subCardioid`.
    double arrayFrameKg = -1; // its frame's weight, kg, when given; -1: the maker's
    bool isLineArray() const { return isBox() && role == QLatin1String("array") && !arrayModel.isEmpty(); }
    // A block of a maker's subwoofers (subwoofer.h): `subCount` of `subModel`
    // side by side, `subStack` high, from its base; some turned back when
    // `subCardioid`. Facing the way its rotation turns -Y; its outline on the
    // plan and tall follow from them. No model: a plain volume.
    QString subModel;
    int subCount = 1;
    int subStack = 1;
    bool subCardioid = false;
    bool isSubBlock() const { return isBox() && role == QLatin1String("sub") && !subModel.isEmpty(); }
    bool isSpeaker() const { return isLineArray() || isSubBlock(); }
    bool isBarrier() const { return isBox() && role == QLatin1String("barrier"); }
    // A prop (props.h): someone, a musician, a piece of furniture, its model
    // `propModel` stretched to the box. No model: a plain volume.
    QString propModel;
    bool isProp() const { return isBox() && role == QLatin1String("prop") && !propModel.isEmpty(); }
    // Drawn in detail in 3D, not as a plain box.
    bool isDetailed() const { return isSpeaker() || isBarrier() || isProp(); }
    static bool knownRole(const QString &r) {
        return r == QLatin1String("wall") || r == QLatin1String("barrier") || r == QLatin1String("sub") || r == QLatin1String("array")
            || r == QLatin1String("prop");
    }
    // A door: the opening from a (its hinge) to b, `tall` high; its leaf
    // swings to the left of a→b, or to the right when flipped.
    bool flip = false;
    QString text;              // a note's text; a dimension's words before its distance
    // Drawn in an elevation ("front", "back", "side", "sideLeft"): it belongs
    // to that view, `a` and `b` across it and up (u, v), mm. Empty: on the plan.
    QString view;
    bool onPlan() const { return view.isEmpty(); }
    double textSize = 1;       // a note's or a dimension's text, times the labels' size
    double offset = 0;         // a dimension: its line, this far to the left of a→b, mm
    // A box of any outline (a volume made from a drawing's outline): its
    // corners in its own axes, as shares of its size about its middle (-0.5
    // to 0.5), so it moves, turns and is sized as a rectangle is. Empty: a
    // rectangle.
    QPolygonF points;
    // Sets `points`, a, b and rotation from an outline on the plan (mm), unturned.
    void setOutline(const QPolygonF &outline);
    // The same, in its own axes turned `degrees`: a rectangle in them stays a
    // plain one (no points).
    void setOutlineTurned(const QPolygonF &outline, double degrees);

    bool isDrape() const { return kind == QLatin1String("drape"); }
    bool isDoor() const { return kind == QLatin1String("door"); }
    bool hasVolume() const { return isBox() || isDrape(); }

    bool isTape() const { return kind.isEmpty(); }
    bool isNote() const { return kind == QLatin1String("note"); }
    bool isDimension() const { return kind == QLatin1String("dimension"); }
    // Drawn over everything else, as text is.
    bool isAnnotation() const { return isNote() || isDimension(); }
    // A dimension's own line, `offset` aside of a→b.
    QLineF dimensionLine() const;
    bool isBox() const { return kind == QLatin1String("box"); }
    bool isArea() const { return kind == QLatin1String("rect") || kind == QLatin1String("ellipse") || isBox(); }
    static bool knownKind(const QString &k) {
        return k == QLatin1String("line") || k == QLatin1String("arrow") || k == QLatin1String("rect")
               || k == QLatin1String("ellipse") || k == QLatin1String("box") || k == QLatin1String("drape")
               || k == QLatin1String("note") || k == QLatin1String("dimension") || k == QLatin1String("door");
    }
    // A rect's or an ellipse's width and height, before it is turned.
    QSizeF size() const;
    // Its middle: of its outline for an area, else halfway along it.
    QPointF middle() const { return isArea() ? outline().boundingRect().center() : isNote() ? a : (a + b) / 2; }
    // Sets them, about its middle.
    void setSize(double width, double height);
    // Its outline as drawn: two points for a line, four corners, or the ellipse as a polygon.
    QPolygonF outline() const;
    double length() const;
    // Where its 0 is; a shape turns about its middle.
    QPointF zero() const { return centered || !isTape() ? (a + b) / 2 : a; }
    // The way it runs from its start, in degrees counter-clockwise from the +X axis.
    double angle() const;
};

// A layer fixtures are put in, to show, hide or print them together.
// A chain hoist over a truss: where it picks it up, along a pipe (that far
// from its a, along it; on a corner, its node), and what it may lift.
struct Hoist {
    QString uuid;
    QString name;
    QString pipe;
    double at = 0;          // mm
    double capacity = 500;  // kg, its working load limit
    // Where its chain is hung from (a beam, a point in the roof), mm: it stays
    // there when the truss moves, its chain leaning to reach it.
    QVector3D anchor;
    // Its body on the truss, climbing its chain; else, as is usual, its body
    // hangs just under where it is hung, its chain down to the truss.
    bool climbing = false;
    // Its own weight, kg, chain bag included; estimated from its limit unless set.
    double weight = 0;
    // Its chain's weight a metre, kg; estimated from its limit unless set.
    double chainKgPerM = 0;
    // A chain hoist's weight and its chain's a metre, kg, as makers' are near:
    // some 30 kg and 0.55 kg/m for 500 kg, 53 kg and 1.1 kg/m for 1 t.
    static double estimatedWeight(double capacity) { return std::clamp(8 + 0.045 * capacity, 12.0, 150.0); }
    static double chainKgPerMeter(double capacity) { return std::clamp(0.0011 * capacity, 0.3, 4.0); }
};

// A CAD drawing under the plan: a venue's DWG or DXF, drawn from above
// under everything else, never picked or moved on the plan itself.
struct Underlay {
    QString uuid;
    QString name;        // its file's name
    QString data;        // its drawing, by id (Plan::underlayDrawing)
    QPointF offset;      // where the drawing's 0 is on the plan, mm
    double rotation = 0; // degrees, anticlockwise
    double unitMm = 1;   // plan mm a drawing unit
    bool visible = true;
    bool ownColors = false;   // in its layers' colors; else all in grey
    QStringList hiddenLayers; // its layers left off, by name
    // A section stood up in the room: its point `base` (drawing units, on the
    // floor) at `offset`, its +x running the way `rotation` points on the plan, +y up.
    bool standing = false;
    QPointF base;
    // Drawing units to plan mm, laid flat.
    QTransform transform() const;
    // Standing: a point of the drawing in the room, mm (x, y on the plan, z up).
    QVector3D roomPoint(const QPointF &q) const;
    // Standing: drawing units to an elevation's (u, v) mm; false when it is seen edge on there.
    bool viewTransform(const QString &view, QTransform *t) const;
    // What it is drawn from: changes when anything that moves or shows it does.
    QByteArray key() const;
};

struct Layer {
    QString uuid;
    QString name;
    bool visible = true;
    QString color; // "#rrggbb" for its fixtures that have none of their own, or empty
};

struct Fixture {
    QString uuid;
    QString type;      // the .gdtf file name in the library
    QString mode;
    QString name;
    QString pipe;      // the pipe it hangs on, if any
    QString layer;     // the layer it is in
    QString gel;
    QString color;     // "#rrggbb" to pick it out, or empty for its layer's
    QString purpose;
    QPointF pos;
    double z = 6000;
    double rotation = 0; // degrees, counter-clockwise from above
    // Then tipped about its own X (left-right) and Y (front-back) axes, degrees.
    double tilt = 0, roll = 0;
    // On the floor or a deck, the right way up: its base under it, the beam up.
    // (GDTF draws a fixture hanging, the beam down.)
    bool standing = false;
    // Keeps its aim when the truss it hangs on turns: it still points down.
    bool fixedAim = false;
    // Its whole orientation, in the plan's axes (X right, Y upstage, Z up).
    QQuaternion orientation() const;
    // The same without its tilt: how the yoke hangs of a fixture whose tilt
    // turns its body alone (see Plan::poseOf).
    QQuaternion orientationUntilted() const;
    void setOrientation(const QQuaternion &q);
    int fixtureId = 0;   // 0 is none
    int unit = 0;
    int universe = 1;
    int address = 0;     // 0 is unpatched
    QString group;
    // Its Fixture ID bubble and its patch, moved from where they go, mm.
    QPointF idOffset, patchOffset;
    // The same on the printed sheet: its labels are bigger next to the drawing,
    // so they are laid out on their own.
    QPointF sheetIdOffset, sheetPatchOffset;
    // On the sheet's elevations, "front:id", "side:patch"…: paper mm, +y up.
    QHash<QString, QPointF> viewOffsets;
    // Their text on the sheet, times the usual size.
    double sheetIdSize = 1, sheetPatchSize = 1;
};

// Something as the front or side view shows it, in that view's millimetres:
// u across (left to right as the audience sees it from the front; downstage
// to upstage from the side, seen from stage left), v up from the floor.
// A piece of a wall seen along its line, whichever of its sides it was laid
// along: on the plan, a unit along it and one across it; its run along
// (u0 to u1) and across (n0 to n1), mm from the plan's 0 on them; and up.
// Walls in one plane (a wall's pieces, walls laid in line) share `plane`.
struct WallSpan {
    QPointF along, across;
    double u0 = 0, u1 = 0, n0 = 0, n1 = 0, z0 = 0, z1 = 0;
    QString plane;
    QPointF at(double u, double n) const { return along * u + across * n; }
};

struct ElevationItem {
    QString uuid;
    QString kind;            // "fixture", "pipe", "box", "drape"
    QList<QPolygonF> shapes; // its outline, a polygon a part
    QPainterPath outline;    // a fixture's: round all its parts together
    QList<QLineF> lines;     // details inside it: a truss's chords and lacing
    // A truss's tubes as the view shows them, its true widths, drawn as the
    // top view draws them: each one, nearest last, in an outline.
    struct Tube { QLineF line; double diameter, depth; };
    QList<Tube> tubes;
    QLineF beam;             // a fixture's beam, from the lens out, or null
    double beamSpread = 0;   // the beam's half width at its far end
    double depth = 0;        // farther from the viewer is larger
    QString label;           // a fixture's ID, a pipe's name
    QString heights;         // a structure's head: how low and how high it reaches, as text
    QString patch;           // a fixture's "universe.address", or empty
    double idSize = 1, patchSize = 1; // on the sheet: its labels' sizes, as the plan's (a pipe's name: idSize)
    QPointF idOffset, patchOffset; // on the sheet: a fixture's labels moved, paper mm, +y up (a pipe's name: idOffset)
    QString color;           // as colorOf, or empty
    bool selected = false;
    bool conflict = false;
    QRectF bounds() const;
};

// The lighting plan being edited: pipes, fixtures, their numbers and their
// patch, with undo, saving, and the selection the window acts on.
class Plan : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString title READ title WRITE setTitle NOTIFY changed)
    Q_PROPERTY(QString venue READ venue WRITE setVenue NOTIFY changed)
    // Whom to call about the plan, in its title block when shown: each
    // { firstName, lastName, role, company, phone, email }.
    Q_PROPERTY(QVariantList contacts READ contacts NOTIFY changed)
    Q_PROPERTY(bool contactsShown READ contactsShown WRITE setContactsShown NOTIFY changed)
    // Today's date in the title block.
    Q_PROPERTY(bool dateShown READ dateShown WRITE setDateShown NOTIFY changed)
    Q_PROPERTY(QString paper READ paper WRITE setPaper NOTIFY changed)
    // The load calculation's pages again in French, each after its own.
    Q_PROPERTY(bool loadsInFrench READ loadsInFrench WRITE setLoadsInFrench NOTIFY changed)
    // How much of the fixtures' models the 3D sketch draws (preview and PDF):
    // 0 everything, 1 simplified, 2 very simplified, 3 rough: the fixtures'
    // models on a grid of 15, 25 or 40 mm, truss with fewer tubes (rough: a
    // block), drapes with fewer folds (rough: flat).
    Q_PROPERTY(int sketchDetail READ sketchDetail WRITE setSketchDetail NOTIFY changed)
    // The 3D pages in greys only: each face its lightness, for a page printed without colour.
    Q_PROPERTY(bool sketchMono READ sketchMono WRITE setSketchMono NOTIFY changed)
    // Snapshots stored from the simulator's programmer:
    // [{ name, values: { fixture uuid: { attribute: value } } }].
    Q_PROPERTY(QVariantList snapshots READ snapshots NOTIFY changed)
    // The title block on the plan, smaller, where it is put (the drawing then
    // takes the whole sheet), instead of beside it.
    // The sheet's pages, in the PDF and the preview, in this order: "top"
    // the plan, "front" and "side" elevations, "3d" the drawing, "report".
    Q_PROPERTY(QStringList sheetPages READ sheetPages NOTIFY changed)
    Q_PROPERTY(QString filePath READ filePath NOTIFY filePathChanged)
    Q_PROPERTY(QString displayName READ displayName NOTIFY filePathChanged)
    Q_PROPERTY(bool dirty READ dirty NOTIFY changed)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY changed)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY changed)
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(int fixtureCount READ fixtureCount NOTIFY changed)
    Q_PROPERTY(int pipeCount READ pipeCount NOTIFY changed)
    Q_PROPERTY(int tapeCount READ tapeCount NOTIFY changed)
    Q_PROPERTY(int conflictCount READ conflictCount NOTIFY changed)
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    Q_PROPERTY(QStringList selection READ selection NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap selectionInfo READ selectionInfo NOTIFY selectionInfoChanged)
    Q_PROPERTY(QVariantList layers READ layers NOTIFY changed)
    Q_PROPERTY(QString currentLayer READ currentLayer WRITE setCurrentLayer NOTIFY changed)
    // The CAD drawings under the plan: [{ uuid, name, visible }].
    Q_PROPERTY(QVariantList drawings READ drawings NOTIFY changed)

public:
    explicit Plan(Library *library, QObject *parent = nullptr);

    QString title() const { return m_title; }
    void setTitle(const QString &title);
    QString venue() const { return m_venue; }
    void setVenue(const QString &venue);
    struct Contact {
        QString firstName, lastName, role, company, phone, email;
        QString logo; // a picture (SheetImage's data URL), beside the name in the title block
        bool isEmpty() const {
            return firstName.isEmpty() && lastName.isEmpty() && role.isEmpty() && company.isEmpty() && phone.isEmpty() && email.isEmpty()
                   && logo.isEmpty();
        }
    };
    QVariantList contacts() const;
    bool contactsShown() const { return m_contactsShown; }
    void setContactsShown(bool shown);
    bool dateShown() const { return m_dateShown; }
    void setDateShown(bool shown);
    // Another, empty, at the end (and shown); one taken out; one's
    // "firstName", "lastName", "role", "company", "phone", "email" or "logo"
    // (a picture's data URL, SheetImage::fromFile; empty takes it off).
    Q_INVOKABLE int addContact();
    Q_INVOKABLE void removeContact(int index);
    Q_INVOKABLE void setContact(int index, const QString &key, const QString &value);
    // The sheet the plan prints on, in landscape: "A3" or "A4".
    QString paper() const { return m_paper; }
    int sketchDetail() const { return m_sketchDetail; }
    bool sketchMono() const { return m_sketchMono; }
    QVariantList snapshots() const { return m_snapshots.toVariantList(); }
    // Replaces them, as one step to undo.
    void setSnapshots(const QJsonArray &snapshots);
    // The title block over the drawing of that sheet view ("top", "front" or
    // "side"), each its own, and where in the room left (0 to 1 across and down).
    Q_INVOKABLE bool blockOnPlan(const QString &view = QStringLiteral("top")) const { return m_blockPlaces.contains(view); }
    QStringList sheetPages() const { return m_sheetPages; }
    // The Fixture IDs ("id") and patches ("patch") shown on a sheet view.
    Q_INVOKABLE bool sheetLabelShown(const QString &view, const QString &what) const;
    Q_INVOKABLE void setSheetLabelShown(const QString &view, const QString &what, bool on);
    // The fixture report's columns, in their order: "id", "type", "mode",
    // "channels", "patch", "x", "y", "z", "layer", "pipe", "gel", "purpose",
    // "power", "weight". At least one. One put back goes where it was in
    // that list among those shown; moving one puts it before the column now
    // at `slot` (the number shown: after the last).
    QStringList reportColumns() const { return m_reportColumns; }
    Q_INVOKABLE void setReportColumn(const QString &key, bool on);
    Q_INVOKABLE void moveReportColumn(const QString &key, int slot);
    Q_INVOKABLE bool reportColumnShown(const QString &key) const { return m_reportColumns.contains(key); }
    // One kind of page in or out; the last one stays. The pages go in any
    // order, a "3d" for each 3D view (the n-th one the n-th view).
    Q_INVOKABLE void setSheetPage(const QString &kind, bool on);
    // A page (of sheetPageList) moved to take the place of the page `onto`
    // (after it when that is further on, before it when back; the count or
    // more: last), a report's pages all together; or taken out, a report
    // whole, a 3D view with its page.
    Q_INVOKABLE void moveSheetPage(int from, int onto);
    Q_INVOKABLE void removeSheetPage(int page);
    // Each page's place in sheetPages().
    QList<int> sheetPageUnits() const;
    // Every page in order, the report's once a page: "top", "front", "side", "3d", "report".
    QStringList sheetPageList() const;
    // One of them, by its kind (`report` the report page's number).
    void paintSheetPage(QPainter &painter, const QRectF &page, double dpmm, const QString &kind, int report = 0) const;
    Q_INVOKABLE void setBlockOnPlan(bool on, const QString &view = QStringLiteral("top"));
    void setPaper(const QString &paper);
    bool loadsInFrench() const { return m_loadsInFrench; }
    void setLoadsInFrench(bool on);
    void setSketchDetail(int detail);
    void setSketchMono(bool on);
    // Its size in millimetres, landscape.
    QSizeF paperSize() const;
    // Whether a drawing's page stands upright (portrait) rather than lies
    // across: "top", "front", "side", "flat", or "3d" (`index` the n-th 3D
    // view). The other pages stay landscape.
    Q_INVOKABLE bool pagePortrait(const QString &kind, int index = 0) const;
    Q_INVOKABLE void setPagePortrait(const QString &kind, int index, bool on);
    // The drawing pages ("top", "front", "side") and their copies: "front#2",
    // "top#3"… Each its own area, title block, labels, scale and paper, and
    // drawn as its view. A copy goes after its page, with all its settings,
    // and goes when its page is taken out (the original's checkbox does not).
    static QString pageView(const QString &page) { return page.section(QLatin1Char('#'), 0, 0); }
    static bool isDrawingPage(const QString &page);
    static bool isPageCopy(const QString &page) { return page.contains(QLatin1Char('#')) && isDrawingPage(page); }
    Q_INVOKABLE QString copySheetPage(const QString &page);
    // A drawing page's own name, written on its tab and in its title block;
    // empty: none ("Front 2" on its tab for a copy).
    Q_INVOKABLE QString pageName(const QString &page) const { return m_pageLooks.value(page).name; }
    Q_INVOKABLE void setPageName(const QString &page, const QString &name);
    // How heavy a drawing page draws the outlines of the fixtures ("fixtures")
    // and of the truss, pipes and stands ("structure"): times their usual
    // width, kMinPageLine to kMaxPageLine.
    static constexpr double kMinPageLine = 0.25, kMaxPageLine = 4;
    Q_INVOKABLE double pageLine(const QString &page, const QString &what) const;
    Q_INVOKABLE void setPageLine(const QString &page, const QString &what, double factor);
    // What a drawing page leaves out, the rest of the plan unchanged: whole
    // layers, or things one by one (a group: what is in it).
    Q_INVOKABLE bool pageLayerShown(const QString &page, const QString &layer) const {
        return !m_pageLooks.value(page).layers.contains(layer);
    }
    Q_INVOKABLE void setPageLayerShown(const QString &page, const QString &layer, bool on);
    Q_INVOKABLE void hideOnPage(const QString &page, const QStringList &uuids);
    Q_INVOKABLE int pageHiddenCount(const QString &page) const { return int(m_pageLooks.value(page).items.size()); }
    Q_INVOKABLE void showAllOnPage(const QString &page);
    // While one lives, isVisible() also leaves out what `page` hides, and the
    // sheet draws with its line weights; nested, the inner one counts.
    struct PageLook {
        QString name;
        double fixtureLine = 1, structureLine = 1;
        QSet<QString> items, layers;
        bool isEmpty() const {
            return name.isEmpty() && fixtureLine == 1 && structureLine == 1 && items.isEmpty() && layers.isEmpty();
        }
    };
    class PageScope {
    public:
        PageScope(const Plan *plan, const QString &page);
        ~PageScope();
        PageScope(const PageScope &) = delete;
        PageScope &operator=(const PageScope &) = delete;
    private:
        const Plan *m_plan;
        const PageLook *m_was;
    };
    // The page being drawn's look, or nothing.
    const PageLook *pageLook() const { return m_page; }
    // A page's paper as it stands, mm.
    QSizeF pageSize(const QString &kind, int index = 0) const;
    QString filePath() const { return m_filePath; }
    QString displayName() const;
    bool dirty() const;
    bool canUndo() const { return !m_undo.isEmpty(); }
    bool canRedo() const { return !m_redo.isEmpty(); }
    int revision() const { return m_revision; }
    int fixtureCount() const { return int(m_fixtures.size()); }
    int pipeCount() const { return int(m_pipes.size()); }
    int tapeCount() const { return int(m_tapes.size()); }
    int conflictCount() const { return m_conflicts; }
    QVariantList rows() const { return m_rows; }
    QStringList selection() const { return m_selection; }
    QVariantMap selectionInfo() const { return m_selectionInfo; }

    // Layers, in order: uuid, name, visible, count and whether new
    // fixtures go in it.
    QVariantList layers() const;
    QString currentLayer() const { return m_currentLayer; }
    void setCurrentLayer(const QString &uuid);
    const QList<Layer> &layerList() const { return m_layers; }
    // Whether a fixture's layer is shown.
    // While a sheet page is drawn, also not hidden on that page (Plan::PageScope).
    bool isVisible(const Fixture &f) const { return layerVisible(f.layer) && !hiddenOnPage(f.uuid, f.layer); }
    bool isVisible(const Pipe &p) const { return layerVisible(p.layer) && !hiddenOnPage(p.uuid, p.layer); }
    bool isVisible(const Tape &t) const { return layerVisible(t.layer) && !hiddenOnPage(t.uuid, t.layer); }
    bool layerVisible(const QString &uuid) const;
    // The fixture's own color, or else its layer's; empty when neither has one.
    QString colorOf(const Fixture &f) const;
    // A pipe's color is its layer's.
    QString colorOf(const Pipe &p) const;
    QString colorOf(const Tape &t) const;
    const Layer *layer(const QString &uuid) const;
    // How many fixtures, and how many pipes, a layer holds.
    int layerCount(const QString &uuid) const;
    int layerPipeCount(const QString &uuid) const;
    int layerTapeCount(const QString &uuid) const;
    Q_INVOKABLE void setLayerColor(const QString &uuid, const QString &color);
    Q_INVOKABLE QString addLayer(const QString &name = QString());
    Q_INVOKABLE void renameLayer(const QString &uuid, const QString &name);
    Q_INVOKABLE void setLayerVisible(const QString &uuid, bool visible);
    // Shows only this layer, or every layer again when it already is the only one.
    Q_INVOKABLE void soloLayer(const QString &uuid);
    // Its fixtures and pipes move to the layer above it (or below, for the first).
    Q_INVOKABLE void deleteLayer(const QString &uuid);
    Q_INVOKABLE void moveLayer(const QString &uuid, int by);
    Q_INVOKABLE void selectLayer(const QString &uuid);

    // CAD drawings under the plan (a venue's DWG or DXF).
    const QList<Underlay> &underlays() const { return m_underlays; }
    const Underlay *underlay(const QString &uuid) const;
    // The drawing an underlay shows, read once from what the file keeps; null when missing.
    std::shared_ptr<const CadDrawing> underlayDrawing(const QString &data) const;
    QVariantList drawings() const;
    // Reads a DXF or a DWG and lays it under the plan, its 0 on the plan's,
    // in the units it says (or seems to be drawn in). Its uuid, or empty.
    // A drawing far from its own 0 (a venue drawn 300 m out) has its middle put on the plan's.
    Q_INVOKABLE QString importDrawing(const QString &path);
    // The second half of importDrawing, once the file is read (on another thread, say):
    // lays it, or says why not when `read` failed with `error`.
    QString layDrawing(const QString &path, const CadDrawing &drawing, bool read, const QString &error);
    // The same with a drawing already read (tests, the command line).
    // With centreIfFar, a drawing far from its own 0 has its middle put on the plan's.
    QString addUnderlay(const CadDrawing &drawing, const QString &name, bool centreIfFar = false);
    // An underlay's "name", "visible", "ownColors", "unitMm", "x", "y" or "rotation".
    Q_INVOKABLE void setUnderlay(const QString &uuid, const QString &key, const QVariant &value);
    // What a drawing says about itself: { name, unitMm, fileUnitMm, x, y, rotation, visible, ownColors, paths, texts,
    // width, height (plan mm), skipped }.
    Q_INVOKABLE QVariantMap underlayInfo(const QString &uuid, int revision = 0) const;
    // Its layers: [{ name, color, visible, count }], as the file lists them.
    Q_INVOKABLE QVariantList underlayLayers(const QString &uuid, int revision = 0) const;
    Q_INVOKABLE void setUnderlayLayer(const QString &uuid, const QString &layer, bool visible);
    // Every layer of it shown, or none.
    Q_INVOKABLE void setUnderlayLayers(const QString &uuid, bool visible);
    Q_INVOKABLE void removeUnderlay(const QString &uuid);
    // Moves the drawing so its point now at (x, y) on the plan is the plan's 0.
    Q_INVOKABLE void setUnderlayZero(const QString &uuid, double x, double y);
    // Stands a section up: its point now at (px, py) on the plan, on its floor,
    // goes to (ax, ay), its right-hand side running toward (bx, by).
    Q_INVOKABLE void standUnderlay(const QString &uuid, double px, double py, double ax, double ay, double bx, double by);
    // Lays a standing section flat again, where it stood.
    Q_INVOKABLE void layUnderlayFlat(const QString &uuid);
    // Scales a drawing so the two plan points a and b (on it) are `realMm`
    // apart; a stays where it is. For a PDF, or a CAD file in odd units.
    Q_INVOKABLE void scaleUnderlay(const QString &uuid, double ax, double ay, double bx, double by, double realMm);
    // Pipes from a drawing's straight lines: every one on `layer` at least
    // `minLength` mm long (pieces in line joined), not where a pipe is already.
    // How many were made.
    Q_INVOKABLE int pipesFromUnderlay(const QString &uuid, const QString &layer, double minLength = 1000);
    // A pipe from the straight line of a drawing under (x, y), with the pieces
    // in line with it on its layer; its uuid, or empty when there is none.
    Q_INVOKABLE QString pipeFromUnderlayAt(double x, double y, double tolerance);
    // The straight line pipeFromUnderlayAt would make, { x1, y1, x2, y2 } on the plan, or empty.
    Q_INVOKABLE QVariantMap underlayLineAt(double x, double y, double tolerance) const;
    // What of the drawings is under (x, y) to make something of: its nearest
    // line, else the smallest closed outline it is in. { points (plan mm),
    // closed, straight; x1, y1, x2, y2 its straight run, pieces in line joined;
    // door: { x1, y1, x2, y2, flip } when it can be a door: a straight line or
    // a door's swing arc }, or empty.
    Q_INVOKABLE QVariantMap underlayElementAt(double x, double y, double tolerance) const;
    // Those wholly inside a box, as a lasso takes them.
    Q_INVOKABLE QVariantList underlayElementsIn(double x1, double y1, double x2, double y2) const;
    // All the lines and outlines of one of a drawing's layers, as underlayElementsIn gives them.
    Q_INVOKABLE QVariantList underlayLayerElements(const QString &uuid, const QString &layer) const;
    // A box of that outline (plan mm), as extrudeOutlineAt makes; `role` as Tape::role.
    Q_INVOKABLE QString extrudeOutline(const QVariantList &points, double tall, bool stage = false, double base = 0,
                                       const QString &role = QString());
    // Boxes along a line through `points` (plan mm), round it when closed:
    // one a side, `thick` thick, from `base` up `tall`, grouped; a wall or a
    // crash barrier by `role`. The first one's uuid.
    Q_INVOKABLE QString addWall(const QVariantList &points, bool closed, double thick = 200, double tall = 4000,
                                const QString &role = QStringLiteral("wall"), double base = 0);
    // Walls along several lines and outlines at once ({ points, closed }
    // each, plan mm): lines meeting end to end are one run first, a run that
    // comes back on itself an outline. `side`: 1 the wall outside the line
    // (an outline's) or to one side of it (an open run's), 0 on its middle,
    // -1 inside or on the other side. Joined to each other and to the walls
    // they meet. The new walls' uuids.
    Q_INVOKABLE QStringList addWalls(const QVariantList &elements, double thick, double tall, const QString &role = QStringLiteral("wall"),
                                     int side = 1, double base = 0);
    // What addWalls would lay, as outlines (plan mm), without laying it.
    Q_INVOKABLE QVariantList wallFootprints(const QVariantList &elements, double thick, const QString &role = QStringLiteral("wall"),
                                            int side = 1) const;
    // A door from (x1, y1), its hinge, to (x2, y2): the walls it lies in are
    // cut there, a lintel left over it.
    Q_INVOKABLE QString addDoor(double x1, double y1, double x2, double y2, double tall = 2100, bool flip = false);
    // Line arrays (linearray.h). The cabinets there are, by maker:
    // { id, maker, name, weight, most, angles, frame, frameWeight, frameEstimated }.
    Q_INVOKABLE QVariantList arrayModels() const;
    // `count` cabinets of `model` hung at (x, y), their frame's top `top` mm up, facing
    // the way `rotation` turns -Y (degrees, anticlockwise).
    Q_INVOKABLE QString addLineArray(const QString &model, int count, double x, double y, double rotation, double top);
    // One over a line or an outline: across its longest side, facing the audience (-Y) side of it.
    Q_INVOKABLE QString addLineArrayOver(const QVariantList &points, const QString &model, int count, double top);
    // "model", "count", "site", "top", "frameKg" (-1: the maker's); it stays hung where it is.
    Q_INVOKABLE void setLineArray(const QString &uuid, const QString &key, const QVariant &value);
    // The angle under cabinet `index` (from 0, the top one's), to the nearest its rigging allows.
    Q_INVOKABLE void setArraySplay(const QString &uuid, int index, double degrees);
    // { model, maker, name, count, most, splays, angles, site, top, bottom, length, kg, cabinetKg, frame,
    //   frameKg, frameEstimated, hung (the structure it hangs on, or "") }.
    // Flies a block of subs, all its cabinets in one column under their frame, or
    // puts a flown column back on the floor; how many its frame could not take.
    Q_INVOKABLE int flySubs(const QString &uuid, bool fly);
    Q_INVOKABLE QVariantMap lineArrayInfo(const QString &uuid, int revision) const;
    // Their frames and cabinets for the 3D view: { uuid, x, y, z (middle, scene axes as
    // fixtureAt's), width, height, depth, orientation, selected, frame, color }.
    Q_INVOKABLE QVariantList arrayBoxes(int revision) const;
    // What the 3D view draws in detail (DetailGeometry): line arrays, subs,
    // crash barriers, as { uuid, kind: "array", "sub" or "barrier", selected, ownColor }.
    Q_INVOKABLE QVariantList detailed(int revision) const;
    // Subwoofers (subwoofer.h): the makers' models.
    Q_INVOKABLE QVariantList subModels() const;
    // A block of `count` subs of `model` side by side, `stack` high, about (x, y), its front -Y turned `rotation`.
    Q_INVOKABLE QString addSubs(const QString &model, int count, int stack, double x, double y, double rotation);
    // Subs over what was picked on a drawing (each pick a list of points): a
    // block for each group of picks that touch, as many side by side as fill it.
    Q_INVOKABLE QStringList addSubsOver(const QVariantList &picks, const QString &model, int stack);
    // Props (props.h): people, musicians, furniture, as { id, category,
    // categoryName, name, width, depth, height }.
    Q_INVOKABLE QVariantList propModels() const;
    // One of `model` standing at (x, y), on the stage there if any, facing
    // the way `rotation` turns -Y (degrees, anticlockwise), at its own size.
    Q_INVOKABLE QString addProp(const QString &model, double x, double y, double rotation = 0);
    // Another model for a prop, at that model's own size; "" a plain volume.
    Q_INVOKABLE void setPropModel(const QString &uuid, const QString &model);
    // A 3D model from a file (glTF, OBJ, STL, Collada, 3DS) made a model to put
    // down: its id, or empty (and why, through failed). In mm per its unit
    // when given (> 0), else as the file says, else as big as it looks.
    Q_INVOKABLE QString importModel(const QString &path, double unitMm = 0);
    // Sets a sub block's "model" (empty: a plain volume), "count", "stack" or "cardioid".
    Q_INVOKABLE void setSubs(const QString &uuid, const QString &key, const QVariant &value);
    // A sub block: its model, how many, its weight; { model: "" } for a plain volume.
    Q_INVOKABLE QVariantMap subInfo(const QString &uuid, int revision) const;
    // The structure a line array hangs on: the pipe under its pickup, or empty.
    QString arrayPipe(const Tape &t) const;
    // Walls (or barriers) whose ends meet another's: mitred where two ends
    // meet, stopped on its face where one ends on another's side; those in
    // line end to end made one. Those given, and what they meet. How many
    // were made part of another.
    Q_INVOKABLE int joinWalls(const QStringList &uuids);
    // A line, an arrow, a rectangle or an ellipse drawn on the plan, as
    // underlayElementAt gives what is drawn on a drawing, with its "source"
    // uuid: so it can become a wall, a pipe… Empty for anything else.
    Q_INVOKABLE QVariantMap shapeElement(const QString &uuid) const;
    // The one of those under (x, y), or empty.
    Q_INVOKABLE QVariantMap shapeElementAt(double x, double y, double tolerance) const;
    // Those wholly inside a box.
    Q_INVOKABLE QVariantList shapeElementsIn(double x1, double y1, double x2, double y2) const;
    // Several picked as one element: lines meeting end to end run on, a
    // door's swing and its leaf drawn apart are one door, a wave drawn in
    // pieces one drape. Its "parts" are its runs, its "sources" the shapes
    // drawn on the plan it is made of.
    Q_INVOKABLE QVariantMap joinElements(const QVariantList &elements) const;
    // Changes made one after the other that one undo takes back together.
    Q_INVOKABLE void beginBatch() { ++m_batch; }
    Q_INVOKABLE void endBatch() { if (m_batch > 0 && --m_batch == 0) m_batchSaved = false; }
    // Takes these shapes away (what was made of them stays).
    Q_INVOKABLE void removeShapes(const QStringList &uuids);
    // The nearest end or corner of a line of one drawing laid flat ("uuid"), or of
    // any but it ("-uuid"), within `tolerance` mm: { x, y }, or empty.
    Q_INVOKABLE QVariantMap underlayPoint(const QString &which, double x, double y, double tolerance) const;
    // In an elevation: the nearest end or corner of a line of the sections standing, within `tolerance`.
    bool sectionSnap(const QString &view, const QPointF &p, double tolerance, QPointF *to, double *distance = nullptr) const;
    // Whether a section stands in the room.
    Q_INVOKABLE bool hasStandingDrawing(int revision = 0) const;
    // The nearest end or corner of a line of the drawings shown, within `tolerance` mm.
    bool underlaySnap(const QPointF &p, double tolerance, QPointF *to, double *distance = nullptr) const;
    // The closed outline of a drawing shown under (x, y), plan mm: the smallest
    // one round the point, else one whose line is within `tolerance`. Empty when none.
    QPolygonF underlayOutlineAt(const QPointF &p, double tolerance) const;
    Q_INVOKABLE QVariantList outlineAt(double x, double y, double tolerance) const;
    // A box standing on the outline under (x, y), `tall` high, in the current
    // layer (a stage when `stage`): a volume made from the drawing. Its uuid, or empty.
    // Its underside `base` over the floor.
    Q_INVOKABLE QString extrudeOutlineAt(double x, double y, double tolerance, double tall, bool stage = false, double base = 0);
    // Every line of the drawings shown, in the room (mm, z up): flat ones on the floor, sections standing.
    QList<QPair<QVector3D, QVector3D>> underlayLines() const;

    const QList<Pipe> &pipes() const { return m_pipes; }
    const QList<Hoist> &hoists() const { return m_hoists; }
    const Hoist *hoist(const QString &uuid) const;
    // Where a hoist picks its pipe up: on its axis, at the middle of its section.
    QVector3D hoistPoint(const Hoist &h) const;
    // Seen from above with each tilted structure laid level about its middle,
    // what hangs on it with it, its chains plumb: hoists and fixtures in their
    // places as on the ground. The plan itself when nothing is tilted.
    const Plan &laidFlat() const;
    Q_INVOKABLE bool hasTilted() const;
    // A point of the laid-flat view, from above, where it is in the plan.
    Q_INVOKABLE QPointF unflatten(double x, double y) const;
    Q_INVOKABLE QString flatItemAt(double x, double y, double tolerance) const;
    Q_INVOKABLE void selectInFlat(double x1, double y1, double x2, double y2, bool additive);
    // Placed and dragged in the laid-flat view: on the chord under the pointer
    // there (any of its chords, as on the ground), then put back where that
    // chord is as it hangs; untilted, as any fixture is hung.
    // `high` (Alt): of a chord straight over another, the higher.
    Q_INVOKABLE QString addFixtureFlat(const QString &type, const QString &mode, double x, double y, bool high = false);
    Q_INVOKABLE void moveSelectionFlatBy(double x0, double y0, double x1, double y1, bool high = false);
    // Its anchor straight over where it holds its pipe, `height` high (at
    // least a metre over the truss).
    QVector3D plumbAnchor(const Hoist &h, double height) const;
    // Where hoists are hung from unless said otherwise: a roof's beams, mm.
    static constexpr double kAnchorHeight = 10000;
    // Each structure on its hoists, worked out as a 3D frame (structure.h):
    // what each hoist holds, and how hard its trusses work.
    struct HoistLoad {
        QString uuid;
        double kg = 0;
        bool slack = false; // it would have to push: it holds nothing
        QVector3D at;       // where it holds the frame, mm
        double angle = 0;   // its chain off plumb, degrees
        double sideKg = 0;  // its pull sideways, kg (the chain's along it in kg)
        double chainKg = 0;  // its chain's own weight, up to its anchor
        // What its anchor takes: R, its chain, and its body unless it climbs;
        // down (R·cos θ, its chain, its body) and sideways (R·sin θ, toward the
        // truss), anchorKg the two together.
        double anchorKg = 0, anchorDownKg = 0, anchorSideKg = 0;
        int node = -1;      // its node in the frame worked out
        QVector3D anchor;   // where its chain is hung from, mm
        double chain = 0;   // its chain's length, hanging still, mm
    };
    // A piece of the frame as worked out, and what bends it.
    struct LoadSegment {
        QVector3D a, b;  // mm
        double moment = 0; // kN·m
        double ratio = -1; // of what its truss allows; -1 not published
        int na = -1, nb = -1; // its ends' nodes
    };
    struct PointLoad {
        QVector3D at; // mm
        double kg = 0;
        int node = -1; // the node it hangs at
    };
    struct StructureLoad {
        QString name;
        QStringList pipes;
        bool ok = false;
        QString error;        // why it could not be worked out, translated
        double kg = 0;        // all it weighs, what hangs on it included
        bool estimated = false; // something in it without a published weight
        QList<HoistLoad> hoists;
        double moment = 0;    // its largest bending moment, kN·m
        double momentRatio = -1; // of what its truss allows; -1 not published
        double shear = 0;     // kN
        double shearRatio = -1;
        double sag = 0;       // its largest deflection, mm
        double axial = 0;     // its largest pull (+) or push (−) along a piece, kN
        double settle = 0;    // how far it moves on its chains to hang still, mm
        int settlePasses = 0; // the moves it took to find where it hangs still
        // Its nodes: as drawn, as they hang still, and then bent by its load (mm).
        QList<QVector3D> drawnNodes, hungNodes, bend;
        int elements = 0;     // the pieces it was cut into
        QString truss;        // the series its largest moment is in
        // What makes up its weight, kg.
        double trussKg = 0, cornerKg = 0, couplingKg = 0, fixtureKg = 0;
        double hoistKg = 0; // climbing hoists' own weight, on the truss
        double arrayKg = 0; // line arrays hung from it, frames and cabinets
        int arrays = 0;
        int climbing = 0;
        int fixtures = 0, unweighed = 0; // fixtures with a weight; without one
        double allowMoment = 0, allowShear = 0; // the governing series', kN·m, kN
        QVector3D momentAt;   // where its largest moment is
        QList<LoadSegment> segments;
        QList<PointLoad> points; // the fixtures, where they hang
    };
    const QList<StructureLoad> &structureLoads() const;
    // The structures picked (by a pipe or a hoist of theirs), or all with
    // nothing picked, moved where they hang still on their chains: as a
    // whole, what hangs on them with them, their chains' anchors staying.
    // Whether any moved.
    Q_INVOKABLE bool letHang();
    // The structures picked kept where they hang still, from now on, after
    // every change (or not): their pipes' `hangs`.
    Q_INVOKABLE void setHangs(bool on);
    // The same for QML: a map a structure.
    Q_INVOKABLE QVariantList loadsInfo() const;
    // A hoist on the pipe nearest (x, y) within `tolerance`, at the point nearest it.
    Q_INVOKABLE QString addHoist(double x, double y, double tolerance = 600);
    const QList<Tape> &tapes() const { return m_tapes; }
    const QList<Fixture> &fixtures() const { return m_fixtures; }
    Library *library() const { return m_library; }
    bool isSelected(const QString &uuid) const { return m_selection.contains(uuid); }
    bool hasConflict(const QString &uuid) const { return m_conflicting.contains(uuid); }
    int footprint(const Fixture &f) const;
    const Pipe *pipe(const QString &uuid) const;
    // Everything drawn, in millimetres; a default stage when the plan is empty.
    Q_INVOKABLE QRectF extent() const;
    // The ways the rig is looked at: "top" from above; the elevations "front"
    // from the audience, "back" from upstage, "side" from the audience's right
    // (stage left, +X) and "sideLeft" from its left. A view's `right` and `up`
    // are its u and v on screen, `toward` points at the viewer.
    struct ViewAxes {
        QVector3D right, up, toward;
    };
    static ViewAxes viewAxes(const QString &view);
    static bool isElevation(const QString &view);
    // A point of the room in that view: (u, v), mm.
    static QPointF project(const QString &view, const QVector3D &p);
    // An elevation: what is in it, far to
    // near; what is at (u, v); a band's worth; and how far it all spreads.
    QList<ElevationItem> elevation(const QString &view) const;
    Q_INVOKABLE QString itemInView(const QString &view, double u, double v, double tolerance) const;
    // Drawn in an elevation, from (u1, v1) to (u2, v2): a box or a drape is
    // put in the room (across and up as drawn, 1 m deep, on the view's middle
    // line); a stand where clicked; any other shape belongs to the view.
    Q_INVOKABLE QString addShapeInView(const QString &view, const QString &kind, double u1, double v1, double u2, double v2);
    // Moves the selection across and up in an elevation (by beginMove's start), or nudges it.
    // A pipe drawn in an elevation, from (u1, v1) to (u2, v2): across and up as
    // drawn (sloping, or upright as a tower), on the view's middle line; of
    // `truss` when given.
    Q_INVOKABLE QString addPipeInView(const QString &view, double u1, double v1, double u2, double v2,
                                      const QString &truss = QString());
    Q_INVOKABLE void moveSelectionInView(const QString &view, double du, double dv);
    Q_INVOKABLE void nudgeSelectionInView(const QString &view, double du, double dv);
    // What an elevation's drawing holds on near (u, v): a corner of something
    // in it, else its outline, else the floor. { x, y } (u, v), or empty.
    Q_INVOKABLE QVariantMap objectSnapInView(const QString &view, double u, double v, double tolerance) const;
    Q_INVOKABLE void selectInView(const QString &view, double u1, double v1, double u2, double v2, bool additive = false);
    Q_INVOKABLE QRectF extentInView(const QString &view) const;
    // A pipe's outline as `view` ("top", "front" or "side") shows it, a
    // polygon a run (a corner has one a leg), with a truss's chords and lacing
    // in `lines` when seen side on, and how far its middle is from the viewer.
    // A fixture's outline as `view` ("top", "front", "side") shows it, a
    // polygon a part, the farthest first; with its beam from the lens out, and
    // the beam's half width at its end, when the type has one.
    QList<QPolygonF> fixtureOutline(const Fixture &f, const QString &view, QLineF *beam = nullptr,
                                    double *beamSpread = nullptr, QPainterPath *outline = nullptr) const;
    // Tipped off the vertical (tilted, rolled, or on a truss turned so): the
    // plan then draws it as it is seen from above, not by its flat symbol.
    static bool isTipped(const Fixture &f);
    // Where a fixture's parts are about its origin: all turned by `frame`,
    // and the body a hand tilts on its yoke (a fixture with no pan or tilt of
    // its own: GdtfType::tiltJoint) first turned by `body` about its pivot,
    // the yoke still hanging. Without such a body, the whole fixture tilts.
    struct FixturePose {
        QQuaternion frame;
        QMatrix4x4 body;      // in the fixture, meters
        int bodyJoint = -1;
        QMatrix4x4 of(int joint) const { return joint == bodyJoint ? body : QMatrix4x4(); }
    };
    static FixturePose poseOf(const Fixture &f, const GdtfType *type);
    // Which way its body points, as one turn of the whole fixture: for a
    // scene, which has no tilt of a body on its yoke. And back from it.
    static QQuaternion aimOf(const Fixture &f, const GdtfType *type);
    static void setAim(Fixture &f, const GdtfType *type, const QQuaternion &aim);
    // One tube of a truss as a view shows it: its line, how thick, how near the eye.
    struct TubeLine {
        QLineF line;
        double diameter;
        double height;
    };
    static QList<QPolygonF> pipeOutline(const Pipe &p, const QString &view, QList<QLineF> *lines = nullptr,
                                        double *depth = nullptr, QList<TubeLine> *tubes = nullptr);
    // The heights a pipe's fixtures hang at, one a rail (a pipe, or a truss's lowest chords).
    QList<double> railsOf(const QString &uuid) const;
    // One fixture or pipe for the 3D view. `revision` is only there so a
    // binding passing plan.revision is evaluated again on every change.
    Q_INVOKABLE QVariantMap fixtureAt(int index, int revision) const;
    Q_INVOKABLE QVariantMap pipeAt(int index, int revision) const;
    // The boxes and drapes, for the 3D view: [{ uuid, kind, x, y, z (middle, mm),
    // width, depth, height, rotation, color, selected }]; a drape is a box 0 deep.
    Q_INVOKABLE QVariantList boxes(int revision) const;
    // A wall's piece along its line (WallSpan): along its longer side, or, a
    // piece shorter than it is thick (a sliver by a door), along the rest of its wall.
    WallSpan wallSpan(const Tape &t) const;
    // The truss catalogue, for the inspector: [{ id, label, maker, series, detail }].
    Q_INVOKABLE QVariantList trussModels() const;
    // "2 × 3 m, 1 × 0.5 m": straight lengths in mm, each with how many.
    static QString describeParts(const QMap<int, int> &counts, const QMap<QString, int> &corners = {});
    // How many joints the truss among `pipes` takes, by series: between the
    // pieces of a run, and where an end of a run or of a corner's leg meets
    // another one.
    QHash<QString, int> trussJoints(const QList<const Pipe *> &pipes) const;
    // The outside size of `pipes` seen from above, along the longest run of
    // them and across it, in mm: { length, width }; empty for none.
    QVariantMap outsideSize(const QList<const Pipe *> &pipes) const;
    // "90° corner", "T", "cross".
    static QString cornerLabel(double angle, int ways);
    // A type's file name made readable: "Robe_Lighting@Robin_600@v2.gdtf" is "Robe Lighting Robin 600".
    static QString typeLabel(const QString &file);
    // A series' corners: [{ angle, ways, leg, weight, label }].
    Q_INVOKABLE QVariantList trussCorners(const QString &id) const;
    // Where a corner goes with the pointer at (x, y): on the end of a run of the
    // same series when near, its other legs turning toward the pointer; else its
    // node on the pointer, first leg at `angle`. { x1, y1 (node), x2, y2 (first
    // leg's end), corner, ways, height, snapped }.
    Q_INVOKABLE QVariantMap cornerSnap(double x, double y, const QString &id, double cornerAngle, int ways, double angle,
                                       double tolerance) const;
    Q_INVOKABLE QString addTrussCorner(double x1, double y1, double x2, double y2, const QString &id, double corner,
                                       int ways, double height = -1);
    // A series' straight lengths: [{ length, weight }].
    Q_INVOKABLE QVariantList trussLengths(const QString &id) const;
    // Where a section of `length` goes with the pointer at (x, y): on the end
    // of a truss of the same series when it is that close, else centred on the
    // pointer at `angle`. { x1, y1, x2, y2, angle, pipe, end } (pipe empty when free).
    // The point of something on the plan nearest (x, y), within `tolerance`:
    // a fixture, a pipe's or a truss's ends, legs and middle, a shape's corners
    // and ends; else the nearest point along a pipe. { x, y }, or empty.
    // `skipSelected`: not on what is selected (what a spread puts down).
    Q_INVOKABLE QVariantMap objectSnap(double x, double y, double tolerance, bool skipSelected = false) const;
    // While moving the selection by (dx, dy): that move changed so the nearest
    // point of what moves lands on a point of what stays, within `tolerance`.
    // { dx, dy, and x, y where they meet when they do }.
    Q_INVOKABLE QVariantMap moveSnap(double dx, double dy, double tolerance) const;
    Q_INVOKABLE QVariantMap trussSnap(double x, double y, const QString &id, double length, double angle,
                                      double tolerance) const;
    // Lays a section there: onto the end of `pipe` when given, else as a new truss.
    Q_INVOKABLE QString addTrussSection(double x1, double y1, double x2, double y2, const QString &id,
                                        const QString &pipe = QString(), const QString &end = QString(),
                                        double height = -1);

    // Editing. Positions are in millimetres.
    Q_INVOKABLE QString addPipe(double x1, double y1, double x2, double y2, double height = -1, const QString &name = QString());
    // A floor stand at (x, y): an ASD EX 50 tube on a round base, its top
    // `top` mm up (1.25 to 2.5 m); what is put on it stands on its top.
    Q_INVOKABLE QString addStand(double x, double y, double top = 2000);
    // With `anyChord`, on whichever chord of a truss is nearest (Alt), not only its lowest.
    Q_INVOKABLE QString addFixture(const QString &type, const QString &mode, double x, double y, bool anyChord = false);
    Q_INVOKABLE QString addTape(double x1, double y1, double x2, double y2);
    // A shape, "line", "arrow", "rect", "ellipse", "box" or "drape", from (x1, y1) to (x2, y2).
    // A drape hangs from the pipe it is drawn along, to the floor.
    Q_INVOKABLE QString addShape(const QString &kind, double x1, double y1, double x2, double y2);
    Q_INVOKABLE void deleteSelection();
    Q_INVOKABLE void duplicateSelection();
    // The clipboard: the selected pipes and fixtures (and the fixtures on
    // those pipes). Pasted copies go in the current layer, fixtures unnumbered and
    // unpatched, centered on `at` when given, else beside the originals.
    Q_INVOKABLE bool copySelection();
    Q_INVOKABLE bool cutSelection();
    Q_INVOKABLE bool paste(const QVariant &at = QVariant());
    // Turns the selection in a view's plane: "top" about the vertical,
    // "front" about the axis the audience looks along, "side" across the stage.
    // Loose fixtures turn each where it is; anything else (a group, a truss
    // and its fixtures, a mixed selection) turns as one about its middle.
    Q_INVOKABLE void rotateSelection(double degrees, const QString &view = QStringLiteral("top"));
    // The selection's slope read on one of its straight pipes (a truss), its
    // axis, as a view shows it: from the view's horizontal axis (X from above
    // and from the front, Y from the side), -90 to 90°, up (or, from above,
    // toward +Y) positive. The longest one in that view unless another is
    // picked. Setting it turns the whole selection as one in that view.
    Q_INVOKABLE void setAxisPipe(const QString &uuid);
    Q_INVOKABLE void setAxisAngle(double degrees, const QString &view = QStringLiteral("top"));
    // Its axis's slope in `view`, or nothing when it has none there (seen end on).
    QVariant axisAngle(const QString &view) const;
    // Turning by hand: begin once, turn by the total angle since then, end once.
    Q_INVOKABLE void beginTurn(const QString &view = QStringLiteral("top"));
    Q_INVOKABLE void turnBy(double degrees);
    Q_INVOKABLE void endTurn();
    Q_INVOKABLE void setSelected(const QString &key, const QVariant &value);
    // Spreads the selected fixtures evenly along their pipe.
    Q_INVOKABLE void distributeSelection();
    // Spreads the selected fixtures evenly from one point to another, the
    // first on the first point and the last on the second, in the order they
    // already come along that line. The points are in `view`'s millimetres:
    // on the plan ("top") they keep their heights and hang on a pipe under
    // them; in "front" or "side" they keep their depth and take the heights.
    Q_INVOKABLE void spreadSelection(double u1, double v1, double u2, double v2, const QString &view = QStringLiteral("top"));
    // Lines the selection up on one axis: "x" (across), "y" (up and down
    // stage) or "z" (height), on the middle of what is selected; fixtures,
    // pipes with what hangs on them, and shapes.
    Q_INVOKABLE void alignSelection(const QString &axis);
    // Numbers the selected fixtures (all when none are) from `first`: in the
    // order they were clicked, else downstage pipe first, then from stage left
    // to stage right as the plan reads.
    Q_INVOKABLE void autoNumber(int first);
    // The selected fixtures in the order they were clicked, when the selection
    // was made one click at a time; else nothing.
    QList<Fixture *> clickedFixtures();
    // Patches the selected fixtures (all when none are) in Fixture ID order,
    // from universe.address on, skipping addresses already taken and never
    // splitting a fixture across universes.
    Q_INVOKABLE void autoPatch(int universe, int address);
    // The first free address in `universe` for the selection (every fixture
    // when none is picked), the selection's own patch counted as free: where
    // it all fits one after another, else where its first fixture fits; 0
    // when the universe has no room.
    Q_INVOKABLE int nextFreeAddress(int universe) const;
    Q_INVOKABLE void unpatchSelection();
    // What a click on `uuid` can unpatch: the fixture itself, then each group
    // it is in, innermost first: [{ node, label, fixtures, patched }]
    // (fixtures: how many it holds, hidden ones too; patched: of them).
    Q_INVOKABLE QVariantList unpatchChoices(const QString &uuid) const;
    // A fixture, or every fixture in a group (at any depth), unpatched: how many were.
    Q_INVOKABLE int unpatchNode(const QString &node);
    // One fixture's "patch", "fixtureId", "unit", "name" or "gel", as typed
    // in the patch list. A patch reads "2.101" (universe.address), "101" (in
    // its universe, the first when unpatched), "1025" (counted on from 1.001)
    // or nothing ("", "0", "-": unpatched). False when it can't be read.
    Q_INVOKABLE bool setFixtureValue(const QString &uuid, const QString &key, const QString &text);
    // The patch typed, as {universe, address} (address 0: unpatched); empty when it can't be read.
    static QVariantMap readPatch(const QString &text, int universe);
    // The same, for QML: a patch typed to patch from ({} when it can't be read, or reads as none).
    Q_INVOKABLE QVariantMap patchFrom(const QString &text) const {
        const QVariantMap p = readPatch(text, 1);
        return p.value(QStringLiteral("address")).toInt() > 0 ? p : QVariantMap();
    }

    // Groups: the selection becomes one, picked and moved together; or comes apart.
    Q_INVOKABLE bool groupSelection();
    Q_INVOKABLE bool ungroupSelection();
    // Everything in the same group as `uuid`, itself included.
    QStringList groupOf(const QString &uuid) const;
    QString groupId(const QString &uuid) const; // its outermost group; empty when it is in none
    // Groups go in groups: the outermost one a group is in (itself when in none),
    // and the chain from it out (itself first).
    QString outerGroup(const QString &group) const;
    QStringList groupChain(const QString &group) const;
    // "Outer › Inner": the groups something is in, as lists show them.
    QString groupPath(const QString &group, const QHash<QString, QString> &labels) const;
    // Every group something is in, and the groups those are in.
    QSet<QString> liveGroups() const;
    // Through a group of groups: `up` false goes into the group picked (its
    // first member) or on to the next one, depth first, round its outermost
    // group; `up` true picks the group the selection is in, whole.
    Q_INVOKABLE void stepGroup(bool up);
    // Picks a group (whole, at any depth) or one thing, as the inspector lists
    // them; `additive` (Ctrl) adds it to the selection, or takes it out when it is in.
    Q_INVOKABLE void selectGroupNode(const QString &node, bool additive = false);
    // The group being looked through (Alt+G, Alt+click, the inspector's list),
    // while all of the selection is in it; else empty. Ctrl+click then adds
    // what is straight in it (a thing, or a group in it), not the whole group.
    QString groupFocus() const;
    // What straight in `group` holds `uuid`: itself, or the group in it it is in.
    QString memberHolding(const QString &group, const QString &uuid) const;
    // What the selection is, among groups: a group (at any depth) or one thing; empty otherwise.
    QString groupNode() const;
    // A group's members, in order: the groups straight in it and the things straight in it.
    QStringList groupMembers(const QString &group) const;
    // The things in a group at any depth (only those shown, as a click picks them), or the thing itself.
    QStringList nodeItems(const QString &node) const;
    // A group's name, given by the user; empty when it has none.
    QString groupName(const QString &group) const { return m_groupNames.value(group); }
    // Every group as lists show it: its name, or "Group 1", "Group 2"… in
    // the order they come, for those without one.
    QHash<QString, QString> groupLabels() const;
    // Names the one group the selection is (or is in); false when it is in none or several.
    Q_INVOKABLE bool setGroupName(const QString &name);
    // How many fixtures of the plan are of this type.
    Q_INVOKABLE int fixturesOfType(const QString &fileName) const;

    // Labels moved by hand: `part` is "name" (a pipe's), "id" or "patch" (a
    // fixture's). Begin once, move by the total offset since then, end once.
    // On the sheet (`sheet`), the labels move by their own offsets.
    // On the sheet, `view` says which of its views: "top", "front" or "side".
    Q_INVOKABLE void beginLabelMove(const QString &uuid, const QString &part, bool sheet = false,
                                    const QString &view = QStringLiteral("top"));
    // By plan millimetres; a label on the sheet by the paper's.
    Q_INVOKABLE void moveLabelBy(double dx, double dy);
    Q_INVOKABLE void endLabelMove();
    // The selection's labels back where they go.
    Q_INVOKABLE void resetLabels();
    // A label's text on the sheet made bigger (factor > 1), smaller, or back to
    // its size (factor 0); with the same label of everything else selected.
    Q_INVOKABLE void scaleLabel(const QString &uuid, const QString &part, double factor);

    // Dragging: begin once, move by the total offset since then, end once.
    Q_INVOKABLE void beginMove();
    Q_INVOKABLE void moveSelectionBy(double dx, double dy);
    Q_INVOKABLE void endMove(bool anyChord = false);
    // During a move, raises the selected fixtures by `dz` mm in all since it
    // began (the 3D view, Shift held); they stay where they are put, off any pipe.
    Q_INVOKABLE void liftSelectionBy(double dz);
    // A move in 3D, by the total since beginMove: pipes change trim,
    // boxes and drapes their base, fixtures their height with their pipe.
    Q_INVOKABLE void moveSelection3d(double dx, double dy, double dz);
    Q_INVOKABLE bool isFixture(const QString &uuid) const;
    // Arrow keys: one step, undoable.
    Q_INVOKABLE void nudgeSelection(double dx, double dy);
    Q_INVOKABLE void nudgeSelection3d(double dx, double dy, double dz);

    // Selection.
    Q_INVOKABLE QString itemAt(double x, double y, double tolerance) const;
    // Picks `uuid` and the rest of its group, or it alone when `alone` is set.
    Q_INVOKABLE void select(const QString &uuid, bool additive = false, bool alone = false);
    Q_INVOKABLE void selectIn(double x1, double y1, double x2, double y2, bool additive = false);
    // The patch list's: only the fixtures in the box (its plan's lasso), or
    // those named (a run of its rows), added to the selection or instead of it.
    Q_INVOKABLE void selectFixturesIn(double x1, double y1, double x2, double y2, bool additive = false);
    Q_INVOKABLE void selectFixtures(const QStringList &uuids, bool additive = false);
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE void selectSameType();

    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();

    // Files.
    Q_INVOKABLE void clear();
    Q_INVOKABLE bool save(const QString &path = QString());
    Q_INVOKABLE bool load(const QString &path);
    // Unsaved work brought back after a crash: `json` as toJson() wrote it,
    // belonging to `path` (empty for a plan never saved), and not saved yet.
    bool recover(const QJsonObject &json, const QString &path);
    Q_INVOKABLE bool exportMvr(const QString &path);
    // Fixtures of a type the library has replaced with a newer revision take
    // the new one; returns how many changed.
    Q_INVOKABLE int relinkTypes();
    // The selected fixtures become of `type`, in `mode` (its first when it
    // has no such mode), where they are and as they were otherwise: their
    // numbers, patch, gel, aim. A name that was the old type's own becomes
    // the new one's. Returns how many changed.
    Q_INVOKABLE int replaceSelectedType(const QString &type, const QString &mode);
    Q_INVOKABLE bool importMvr(const QString &path);
    Q_INVOKABLE bool exportCsv(const QString &path);
    // part: "" every page chosen; "lighting" or "structure" only that part's
    // (structure: laid flat, weights by position, loads; lighting: the rest).
    Q_INVOKABLE bool exportPdf(const QString &path, const QString &part = QString());
    // A page kind's part: "structure" or "lighting".
    static QString sheetPartOf(const QString &kind);
    // The pages of one part ("" all), in order; a part none of whose pages
    // is chosen takes its usual ones, so its PDF is never empty.
    QStringList sheetPageList(const QString &part) const;
    // The printed sheet: the drawing at a standard scale beside the title
    // block, inside `page` (the A3 landscape sheet within its margins), with
    // `dpmm` device pixels per millimetre of paper.
    // The sheet; `legend`, if given, gets each legend entry's key and box.
    // How a drawing page (or a copy) draws: its labels and line weights.
    PlanStyle sheetStyle(const QString &page, double dpmm) const;
    void paintSheet(QPainter &painter, const QRectF &page, double dpmm,
                    QList<QPair<QString, QRectF>> *legend = nullptr, const QString &view = QStringLiteral("top")) const;
    // The legend's entries (type, mode and color of the fixtures shown), in the
    // order the title block lists them.
    QStringList legendKeys() const;
    // A legend entry one place up (-1) or down (+1).
    Q_INVOKABLE void moveLegendEntry(const QString &key, int delta);
    // A legend entry's text, for its fixture type (whatever its mode or
    // color): what is written by hand ("name", "mode", "channels", "beam",
    // "note"; empty: the type's own) and the type's own ("ownName",
    // "ownMode", "ownChannels", "ownBeam"). For a type standing in for one
    // GDTF Share does not have: the legend says the one meant.
    Q_INVOKABLE QVariantMap legendText(const QString &key) const;
    // Those written by hand, all at once (one undo): a field empty goes
    // back to the type's own.
    Q_INVOKABLE void setLegendText(const QString &key, const QVariantMap &fields);
    Q_INVOKABLE void resetLegendText(const QString &key);
    // A legend entry's symbol turned, degrees counter-clockwise, for its
    // fixture type: by `degrees` more, or back upright (reset).
    Q_INVOKABLE double legendRotation(const QString &key) const { return m_legendRotations.value(key.section(QLatin1Char('\n'), 0, 0)); }
    Q_INVOKABLE void turnLegendSymbol(const QString &key, double degrees);
    Q_INVOKABLE void resetLegendRotation(const QString &key);
    // Notes written on a drawing page of the sheet (or a copy's), that page's
    // alone: the text at `at`, an arrow to `tip` unless it is where the text
    // is, both in the view's mm (plan x y, an elevation's across and up), so
    // they stay with what they point at; `size` times the notes' usual text.
    struct SheetNote { QString id, page; QPointF at, tip; QString text; double size = 1; };
    const QList<SheetNote> &sheetNotes() const { return m_sheetNotes; }
    // A new one (its id), one changed or taken out, as a step to undo each.
    Q_INVOKABLE QString addSheetNote(const QString &page, double x, double y, double tipX, double tipY, const QString &text);
    Q_INVOKABLE QVariantMap sheetNote(const QString &id) const;
    Q_INVOKABLE void setSheetNoteText(const QString &id, const QString &text);
    Q_INVOKABLE void scaleSheetNote(const QString &id, double factor);
    Q_INVOKABLE void removeSheetNote(const QString &id);
    // Moved by hand: its text ("text", the arrow staying on what it points
    // at) or its arrow's tip ("tip"), to (x, y) view mm; between
    // beginBlockMove and endBlockMove.
    Q_INVOKABLE void moveSheetNote(const QString &id, const QString &part, double x, double y);
    // Draws a page's notes with `t` (the page's sheetTransform); where each
    // went: its id, its frame and its arrow's tip, device pixels.
    struct NoteBox { QString id; QRectF frame; QPointF tip; bool arrow = false; };
    QList<NoteBox> paintSheetNotes(QPainter &painter, const QTransform &t, const PlanStyle &style, const QString &page) const;
    // Pictures put on a page of the sheet (any page, a report's too: `index`
    // says which of its kind), where they are on the paper: `rect` in mm
    // from the top left of the page's printed area, y down. `data` is a
    // SheetImage data URL (PNG, JPEG or SVG), kept in the plan.
    struct PageImage { QString id, page; int index = 0; QRectF rect; QString data; };
    const QList<PageImage> &pageImages() const { return m_pageImages; }
    // A new one centred on (x, y) mm, `width` mm wide (0: a third of the
    // page's width at most 60 mm), its proportions kept; its id.
    Q_INVOKABLE QString addPageImage(const QString &page, int index, const QString &data, double x, double y, double width = 0);
    Q_INVOKABLE QVariantMap pageImage(const QString &id) const;
    // Its top left moved to (x, y) mm; between beginBlockMove and endBlockMove.
    Q_INVOKABLE void movePageImage(const QString &id, double x, double y);
    // As wide as `width` mm (its height follows); between beginBlockMove and endBlockMove.
    Q_INVOKABLE void resizePageImage(const QString &id, double width);
    Q_INVOKABLE void removePageImage(const QString &id);
    // Put over the others of its page, or under them.
    Q_INVOKABLE void stackPageImage(const QString &id, bool front);
    // Draws a page's pictures over it, `page` being its printed area.
    void paintPageImages(QPainter &painter, const QRectF &page, double dpmm, const QString &kind, int index) const;
    // Where the plan goes on the sheet's `page` (inside its margins): the
    // drawing's frame, plan mm to device pixels, and the scale (1:scale).
    // The sheet's scale bar and its ruler of distances upstage, on `drawing`.
    QTransform sheetTransform(const QRectF &page, double dpmm, int *scale = nullptr, QRectF *drawing = nullptr,
                              const QString &view = QStringLiteral("top")) const;
    // Structures: truss pieces that meet, end to end or at a corner, and
    // pipes grouped together. Each is one position, named by its first run
    // (its head), unless one of its pipes is named on its own. Every pipe's
    // uuid, to the index of the pipe whose name it goes by; `joined` taken
    // as not named on its own.
    QHash<QString, int> structureHeads(const QString &joined = QString()) const;
    // The pipes of the structure `uuid` is part of, itself included (indices).
    QList<int> structureOf(const QString &uuid) const;
    // The name of the position a pipe is part of.
    QString positionName(const Pipe &p) const;
    // The rig by position: each structure, then the floor (what stands on it
    // and the stands), what hangs there and what it is built of, weighed.
    struct PositionItem {
        QString label;
        int count = 0;
        double each = 0; // kg, < 0 unknown
    };
    struct Position {
        QString name;
        QString trim; // its height, or the heights it spans; empty on the floor
        QString reach; // its outside's lowest and highest points, from the stage when there is one
        bool floor = false;
        QList<PositionItem> fixtures, structure;
        double fixtureWeight = 0, structureWeight = 0;
        bool unknown = false; // something in it without a weight
    };
    QList<Position> positions() const;
    int positionReportPageCount() const;
    // The fixture report after the sheet: a table of every fixture shown, its
    // ID, type, mode, patch, position and layer, as many pages as it takes.
    // Fixtures of a type together, a blank line between types, and a type
    // kept on one page when it fits on one.
    int reportPageCount() const;
    // The report's columns across a page `width` wide, from its left: each
    // one's key and its left and right edges; and its heading row, top and
    // bottom, on a page `top`, in the same units as dpmm.
    struct ReportColumnEdge { QString key; double left, right; };
    QList<ReportColumnEdge> reportColumnEdges(double width) const;
    static QPair<double, double> reportHeading(double top, double dpmm);
    // The rig drawn in 3D as a line drawing, in perspective from the house
    // (flat shaded faces with black outlines, white truss), filling `area`.
    // In perspective from its camera; or, `view` "front" or "side", square on
    // as an elevation, `t` mapping that view's (u, v) to the page.
    // `sketch` is which of the 3D views.
    // On the screen, kept once drawn as an image: a page panned, or a label
    // dragged over it, shows it again at once.
    void paintSketch3d(QPainter &painter, const QRectF &area, double dpmm, const QString &view = QStringLiteral("3d"),
                       const QTransform &t = QTransform(), int sketch = 0) const;
    // A page of the sheet with one 3D view on it, a small title in its corner.
    void paintSketchPage(QPainter &painter, const QRectF &page, double dpmm, int sketch = 0) const;
    // The 3D views, a page each: the drawing looks from here (plan mm)
    // toward `look`; a null look goes back to the view from the house.
    Q_INVOKABLE void setSketchCamera(const QVector3D &eye, const QVector3D &look, int sketch = 0);
    Q_INVOKABLE bool hasSketchCamera(int sketch = 0) const { return !m_sketchViews.value(sketch).look.isNull(); }
    Q_INVOKABLE int sketchViewCount() const { return int(m_sketchViews.size()); }
    // Where one looks from and which way (a null look: from the house).
    struct SketchView { QVector3D eye, look; bool portrait = false; };
    // Another view, after the others (its number); one gone, the first one staying.
    Q_INVOKABLE int addSketchView(const QVector3D &eye, const QVector3D &look);
    Q_INVOKABLE void removeSketchView(int sketch);
    // Pictures of the 3D view taken for the PDF, a "shot" page each: as it is
    // lit ("normal") or in the sketch look ("sketch", strength 0.5 very light
    // to 4 very strong, 2 medium). The picture is kept in the plan's file; the undo steps carry
    // only its id.
    struct Shot { QString id, style; double strength = 2; QVector3D eye, look; };
    Q_INVOKABLE int addShot(const QImage &image, const QString &style, double strength,
                            const QVector3D &eye = {}, const QVector3D &look = {});
    Q_INVOKABLE int shotCount() const { return int(m_shots.size()); }
    Q_INVOKABLE QString shotStyle(int shot) const { return m_shots.value(shot).style; }
    QImage shotImage(int shot) const;
    void paintShotPage(QPainter &painter, const QRectF &page, double dpmm, int shot) const;
    // What the plan's file holds: toJson() and the shots' pictures.
    QJsonObject toFile() const;
    // The part of the plan the sheet shows, corner to corner in plan mm, at the
    // largest scale it fits at; none (a zero size) shows it all.
    // The part of a view printed (on the plan x and y, on an elevation across
    // and up), each view its own; empty the whole of it.
    Q_INVOKABLE void setSheetArea(double x1, double y1, double x2, double y2, const QString &view = QStringLiteral("top"));
    // Where the title block is on the plan: its share of the room left
    // across and down (0 0 the top left corner, 1 1 the bottom right).
    QPointF blockPlace(const QString &view = QStringLiteral("top")) const { return m_blockPlaces.value(view, QPointF(1, 1)); }
    // Moving it by hand: one undo step from begin to end.
    Q_INVOKABLE void beginBlockMove();
    void moveBlock(const QPointF &place, const QString &view = QStringLiteral("top"));
    Q_INVOKABLE void endBlockMove();
    // How big the title block of that view is, 1 its usual size, from
    // kMinBlockSize to kMaxBlockSize: its width and its text together. Beside
    // the drawing, a smaller one leaves the drawing more of the sheet.
    static constexpr double kMinBlockSize = 0.5, kMaxBlockSize = 1.5;
    Q_INVOKABLE double blockSize(const QString &view = QStringLiteral("top")) const { return m_blockSizes.value(view, 1.0); }
    Q_INVOKABLE void setBlockSize(double size, const QString &view = QStringLiteral("top"));
    // Resizing it by hand, between beginBlockMove and endBlockMove.
    void resizeBlock(double size, const QString &view = QStringLiteral("top"));
    // Its width alone, times its usual one at its text's size (0.5 to 2.5),
    // and its height alone, paper mm (0: as tall as what is in it).
    Q_INVOKABLE double blockWidth(const QString &view = QStringLiteral("top")) const { return m_blockWidths.value(view, 1.0); }
    Q_INVOKABLE double blockHeight(const QString &view = QStringLiteral("top")) const { return m_blockHeights.value(view, 0.0); }
    void resizeBlockWidth(double width, const QString &view = QStringLiteral("top"));
    void resizeBlockHeight(double heightMm, const QString &view = QStringLiteral("top"));
    // Back to its usual size, width and height.
    Q_INVOKABLE void resetBlockSize(const QString &view = QStringLiteral("top"));
    // The title block's frame as drawn: as tall as what is in it, or as set.
    QRectF sheetBlockFrame(const QRectF &page, double dpmm, const QString &view = QStringLiteral("top")) const;
    // The title block's frame on the sheet's `page`.
    // `room` gets the height it may take.
    QRectF sheetBlock(const QRectF &page, double dpmm, double *room = nullptr, const QString &view = QStringLiteral("top")) const;
    // That view fills the drawing at whatever scale fits it, not a standard one.
    Q_INVOKABLE bool freeScale(const QString &view = QStringLiteral("top")) const { return m_freeScales.contains(view); }
    Q_INVOKABLE void setFreeScale(bool on, const QString &view = QStringLiteral("top"));
    Q_INVOKABLE bool hasSheetArea(const QString &view = QStringLiteral("top")) const { return m_sheetAreas.contains(view); }
    // How far the view has been moved in its frame by hand, in the view's mm
    // (on the plan x and y, on an elevation across and up); undone by a new
    // area or the whole view again.
    QPointF sheetOffset(const QString &view = QStringLiteral("top")) const { return m_sheetOffsets.value(view); }
    Q_INVOKABLE bool hasSheetOffset(const QString &view = QStringLiteral("top")) const { return m_sheetOffsets.contains(view); }
    // Moving it by hand: one undo step from begin to end.
    Q_INVOKABLE void beginSheetMove() { beginBlockMove(); }
    void moveSheetBy(const QPointF &by, const QString &view = QStringLiteral("top"));
    Q_INVOKABLE void endSheetMove() { endBlockMove(); }
    // Moves the whole plan so (x, y) becomes its 0: the middle of the stage, say.
    Q_INVOKABLE void setOrigin(double x, double y);
    // Where it looks from now, for moving it on the preview: {eye, look, middle}
    // (middle is the rig's, to turn about); moved live between begin and end.
    Q_INVOKABLE QVariantMap sketchCamera(int sketch = 0) const;
    Q_INVOKABLE void beginSketchMove();
    Q_INVOKABLE void moveSketchCamera(const QVector3D &eye, const QVector3D &look, int sketch = 0);
    Q_INVOKABLE void endSketchMove();
    void sketchCameraFor(double aspect, QVector3D *eye, QVector3D *forward, int sketch = 0) const;
    void sketchBounds(QVector3D *lo, QVector3D *hi, QList<QVector3D> *points = nullptr) const;
    QList<const Fixture *> reportFixtures() const;
    // Each report page's lines: an index in reportFixtures(), or -1 for a blank line.
    QList<QList<int>> reportLayout(double pageHeightMm) const;
    // Blocks of `sizes` lines in pages of `rows`: a blank line (-1) between
    // two on a page, and a block kept on one page when it fits on one; the
    // lines numbered on from 0.
    static QList<QList<int>> layoutBlocks(const QList<int> &sizes, int rows);
    // The position report's lines, and its pages of them.
    struct PositionLine {
        enum Kind { Heading, Item, Total } kind = Item;
        QStringList texts; // item, quantity, each, fixtures, structure, total
    };
    QList<QList<PositionLine>> positionBlocks() const;
    void paintPositionReport(QPainter &painter, const QRectF &page, double dpmm, int index) const;
    // The load calculation: a page a structure on hoists.
    int loadSheetCount() const;
    void paintLoadSheet(QPainter &painter, const QRectF &page, double dpmm, int sheet) const;
    // Whether the French copies are printed: asked, and not French already.
    bool loadsFrenchCopies() const;
    // A structure's method page: its steps, its chains and series figure by figure.
    void paintLoadMethod(QPainter &painter, const QRectF &page, double dpmm, const StructureLoad &s, bool french) const;
    void paintReport(QPainter &painter, const QRectF &page, double dpmm, int index) const;

    QJsonObject toJson() const;
    bool fromJson(const QJsonObject &json, QString *error = nullptr);

    // Where a point lands on the nearest pipe within `tolerance` mm, for
    // snapping; returns an empty uuid when no pipe is close enough. On a truss
    // it lands on one of its bottom chords; `z` is where its clamp hangs it.
    QString snapToPipe(const QPointF &p, double tolerance, QPointF *onPipe, double *z = nullptr) const;
    // How high the floor is at `p`: the top of the highest stage box over
    // it, else 0.
    double floorAt(const QPointF &p) const;
    // What heights of these pipes are measured from: the stage under them,
    // else the highest one; 0 (the floor) without a stage.
    double stageTopFor(const QList<const Pipe *> &pipes) const;
    // How low and how high they reach, their outside (stands left out);
    // false when nothing does.
    bool reachOf(const QList<const Pipe *> &pipes, double *low, double *high) const;
    // The stand whose base `p` is on, if any.
    const Pipe *standAt(const QPointF &p, double tolerance) const;

    // What a fixture can hang from: a pipe, or each bottom chord of a truss,
    // with the height a clamp under it holds the fixture at.
    struct Rail {
        QPointF a, b;
        double z;      // at a
        double zb = 0; // at b
        double zAt(const QPointF &p) const;
        // An upper chord: what is put on it stands on its top, `top` over z.
        bool upper = false;
        double top = 0;
    };
    // Its lowest chords, what fixtures hang from; with `every`, all its chords,
    // the lowest first (laid flat, any chord may take one, as on the ground).
    static QList<Rail> rails(const Pipe &p, bool every = false);
    // snapToPipe on every chord, not only the lowest; where one is straight over
    // another (a square truss seen from above), the lower, or with `high` the higher.
    // `upper` says it is an upper chord, `standZ` where a fixture stands on its top.
    QString snapToChord(const QPointF &p, double tolerance, QPointF *onPipe, double *z, bool high = false, bool *upper = nullptr,
                        double *standZ = nullptr) const;
    // From the underside of the tube to where the fixture hangs: a hook clamp.
    static constexpr double kClampDrop = 80;

    // MVR reading and writing live in mvr.cpp; they work on the plan directly.
    friend class Mvr;

signals:
    void changed();
    void propModelsChanged();
    // A preview's 3D camera moved, nothing else: only the pages showing it are drawn again.
    void sketchCameraMoved();
    void filePathChanged();
    void selectionChanged();
    void selectionInfoChanged();
    void failed(const QString &message);
    void notice(const QString &message);
    // A drawing was just laid under the plan: the view fits it in.
    void drawingLaid(const QString &uuid);

private:
    void checkpoint();
    void commit();
    void restore(const QByteArray &state);
    void updateSelectionInfo();
    const Pipe *axisPipe(const QString &view = QStringLiteral("top")) const; // the selection's axis, or null
    QString m_axisPipe;           // the one picked for it
    // Fixtures' outlines in a view from their 3D models, by type, view and
    // orientation: each part's polygons about the fixture (mm) and its depth.
    struct ModelOutline {
        QList<QPair<double, QList<QPolygonF>>> parts;
        QPainterPath outline; // round all of them, traced once
    };
    mutable QHash<QString, ModelOutline> m_modelOutlines;
    void updateRows();
    Fixture *fixture(const QString &uuid);
    Pipe *pipeMut(const QString &uuid);
    QList<Fixture *> selectedFixtures();
    QList<Fixture *> fixturesInScope(); // selected ones, or all when none are
    void attachToPipe(Fixture &f, double tolerance, bool anyChord = false);
    // Onto the nearest rail of its own pipe again, after the pipe changed.
    void rehang(Fixture &f, const Pipe &p);
    void setStandTop(Pipe &p, double top);
    void fail(const QString &message);
    // At least one layer, every fixture in one of them, and a current one.
    void ensureLayers();
    void dropHiddenFromSelection();

    Library *m_library;
    QString m_title;
    QString m_venue;
    QList<Contact> m_contacts;
    bool m_contactsShown = false;
    bool m_dateShown = true;
    QString m_paper = QStringLiteral("A3");
    bool m_loadsInFrench = false;
    int m_sketchDetail = 0;
    bool m_sketchMono = false;
    QJsonArray m_snapshots;
    QHash<QString, QString> m_groupNames; // group id -> its name
    QHash<QString, QString> m_groupParents; // group id -> the group it is in
    QString m_groupCursor; // the group (or thing) last stepped to, while the selection is it
    QString m_groupFocus;  // the group looked through (see groupFocus)
    QString m_filePath;
    // A tilted structure laid level: its pipes, turned by `turn` about `about`;
    // `flat` what it covers from above once laid flat, and a margin.
    struct Leveling {
        QSet<QString> pipes;
        QQuaternion turn;
        QVector3D about;
        QRectF flat;
    };
    QList<Leveling> levelings() const;
    void level(const Leveling &l);
    const Leveling *levelingOf(const QString &pipe) const;
    bool hangFromFlat(Fixture &f, const QPointF &flatAt, bool high = false);
    QHash<QString, QString> m_movePipe; // each moving fixture's pipe when it set off
    QSet<QString> m_hungFlat;           // fixtures hung by a laid-flat drag: left as they are
    mutable std::unique_ptr<Plan> m_flat;
    mutable QList<Leveling> m_levelings;
    mutable int m_flatFor = -1;
    bool m_isLaidFlat = false; // this is such a copy: its sheet says so
    QList<Pipe> m_pipes;
    QList<Hoist> m_hoists;
    // Those structures (by their head pipe; all when null) moved where they
    // hang still, what hangs on them with them; whether any moved.
    bool moveToHangStill(const QSet<int> *heads);
    // The fixtures among `uuids` put in the order of their fixture IDs (those
    // with none after, as they were), in the places fixtures had; the rest stay.
    QStringList byFixtureId(QStringList uuids) const;
    // The structures' loads, worked out again after any change.
    mutable QList<StructureLoad> m_loads;
    mutable int m_loadsFor = -1;
    int m_content = 0;
    QList<Fixture> m_fixtures;
    QList<Tape> m_tapes;
    int m_batch = 0;
    bool m_batchSaved = false;
    QList<Underlay> m_underlays;
    // The drawings' contents by id, packed (CadDrawing::pack), kept through
    // undo and redo as the shots' pictures are; and read.
    QHash<QString, QByteArray> m_underlayData;
    mutable QHash<QString, std::shared_ptr<const CadDrawing>> m_underlayDrawings;
    // Their points on the plan for the magnet, sorted across, made again when they move.
    mutable QList<QPointF> m_underlayPoints;
    mutable QByteArray m_underlayPointsFor;
    // The standing sections' points in each elevation, (u, v) sorted by u, and what they were made from.
    mutable QHash<QString, QList<QPointF>> m_sectionPoints;
    mutable QHash<QString, QByteArray> m_sectionPointsFor;
    QList<Layer> m_layers;
    QString m_currentLayer;
    QStringList m_selection;
    QVariantMap m_selectionInfo;
    QVariantList m_rows;
    QSet<QString> m_conflicting;
    int m_conflicts = 0;
    int m_revision = 0;
    QByteArray m_saved;
    QList<QByteArray> m_undo, m_redo;
    // What stood on the floor at the last checkpoint, and the stage boxes
    // then: what still does is set on the floor under it when committed.
    struct Grounded {
        QHash<QString, double> fixtures; // free standing fixtures on the floor, at what height
        QHash<QString, double> stands;   // stands with their base on the floor, at what height
        bool valid = false;
    } m_grounded;
    void ground();
    void settle();
    // The state when a drag began, to move by the total offset.
    QHash<QString, QPair<QPointF, QPointF>> m_moveStart;
    // While moveSelectionInView moves: its view and how far across and up, for the shapes drawn in it.
    QString m_moveView;
    QPointF m_moveViewDelta;
    // The 3D drawings last drawn, by what they were drawn from (Plan::paintSketch3d).
    mutable QList<QPair<QByteArray, QImage>> m_sketchCache;
    // What the drawings are made of, in the room: built once for where things
    // are, whatever the camera (sketch3d.cpp).
    struct SketchScene;
    mutable QList<QPair<QByteArray, std::shared_ptr<const SketchScene>>> m_sketchScenes;
    // Where things are and what they are, as a key: not their labels, the page or the cameras.
    QByteArray sketchGeometryKey() const;
    // Drawn with `painter`; or, `target` given, painted into it in bands at
    // once, `scale` device pixels a unit of `area`.
    void drawSketch3d(QPainter *painter, const QRectF &area, double dpmm, const QString &view, const QTransform &t,
                      int sketch, QImage *target = nullptr, double scale = 1) const;
    bool m_moving = false;
    QHash<QString, double> m_moveZ;
    // Where the 3D drawing on the sheet looks from: degrees round from the
    // house (toward stage left, the audience's right) and up; or from where
    // the 3D view's camera was when it was taken for it (plan mm).
    double m_sketchYaw = 22, m_sketchPitch = 18;
    QHash<QString, QRectF> m_sheetAreas;
    QSet<QString> m_freeScales;
    QSet<QString> m_portraitPages; // "top", "front", "side", "flat" (the 3D views: SketchView::portrait)
    QSet<QString> m_sheetLabels{QStringLiteral("top:id"), QStringLiteral("top:patch"), QStringLiteral("front:id"),
                                QStringLiteral("side:id")};
    QStringList m_reportColumns{QStringLiteral("id"), QStringLiteral("type"), QStringLiteral("mode"), QStringLiteral("channels"),
                                QStringLiteral("patch"), QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("z")};
    QStringList m_sheetPages{QStringLiteral("top"), QStringLiteral("report"), QStringLiteral("positions")};
    QHash<QString, QPointF> m_blockPlaces;
    QHash<QString, double> m_blockSizes; // only those not 1
    QHash<QString, double> m_blockWidths; // only those not 1
    QHash<QString, double> m_blockHeights; // paper mm, only those set
    QHash<QString, QPointF> m_sheetOffsets;
    // Each drawing page's own name, line weights and what it hides; only those set.
    QHash<QString, PageLook> m_pageLooks;
    mutable const PageLook *m_page = nullptr;
    bool hiddenOnPage(const QString &uuid, const QString &layer) const {
        return m_page && (m_page->items.contains(uuid) || m_page->layers.contains(layer));
    }
    // A copy's settings all gone with it.
    void forgetPage(const QString &page);
    // Writes the title block from `at`, `width` wide and at most `room` high,
    // `k` times the usual size; draws it only when `draw`. Its height.
    double titleBlock(QPainter &painter, const QPointF &at, double width, double room, double dpmm, double k, int scale,
                      bool draw, QList<QPair<QString, QRectF>> *legend, const QString &view) const;
    // The selection as clicks (and Shift+clicks) made it, in their order; while
    // it is still the selection, numbering and patching follow that order.
    QStringList m_clicked;
    QStringList m_legendOrder; // legend keys as put in order by hand
    QHash<QString, QVariantMap> m_legendTexts; // by fixture type file: its legend's fields written by hand
    QHash<QString, double> m_legendRotations; // by fixture type file: its symbol turned, degrees; only those turned
    QList<SheetNote> m_sheetNotes;
    QList<PageImage> m_pageImages;
    QList<SketchView> m_sketchViews{SketchView{}}; // one at least
    QList<Shot> m_shots;
    // The shots' pictures by id, PNG or JPEG, kept through undo and redo.
    QHash<QString, QByteArray> m_shotData;
    mutable QHash<QString, QImage> m_shotImages;
    void fitSketchPages();
    void insertSheetKind(const QString &kind);
    QString m_labelUuid, m_labelPart;
    bool m_labelSheet = false;
    QString m_labelView;
    QPointF m_labelStart;
    bool m_lifted = false;
    // The pipes, fixtures and tapes as they were when a turn began.
    bool m_turning = false;
    QList<Pipe> m_turnPipes;
    QList<Fixture> m_turnFixtures;
    QList<Tape> m_turnTapes;
    QString m_turnView;
    void applyTurn(double degrees, const QString &view);
    // The middle of what is selected, with what hangs on it, in 3D (mm).
    QVector3D selectionPivot() const;
    QHash<QString, double> m_movePipeZ, m_moveBase;
    // How many times the clipboard has been pasted beside its originals.
    int m_pastes = 0;
};
