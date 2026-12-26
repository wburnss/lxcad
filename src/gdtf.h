#pragma once

#include <QByteArray>
#include <QList>
#include <QMatrix4x4>
#include <QVector3D>
#include <QMetaType>
#include <QPointF>
#include <QPainterPath>
#include <QPolygonF>
#include <QRectF>
#include <QColor>
#include <QHash>
#include <QString>

#include <algorithm>

class QDomElement;

// What the plan needs from one .gdtf file: who makes it, its DMX modes and
// their footprints, its physical data, and a top view drawn from the
// bounding boxes of its parts, so even files with only .3ds models have a
// symbol. Lengths are in meters, as GDTF writes them.
// One step of a channel function: a named value ("Shutter open", a wheel's
// "Deep red") from `from` on, in the channel's own resolution.
struct GdtfChannelSet {
    qint64 from = 0;
    QString name;
    int wheelSlot = 0;     // 1 on: the wheel's slot it shows, 0 for none
    bool hasPhysical = false;
    double physical = 0;
};

// What a channel does over a range of its values: an attribute ("Dimmer",
// "Pan", "ColorAdd_R"...), from `from` (in the channel's resolution) up to
// the next function's start, scaled from physicalFrom to physicalTo.
struct GdtfFunction {
    QString attribute;
    QString name;
    qint64 from = 0;
    double physicalFrom = 0, physicalTo = 1;
    qint64 defaultValue = 0;
    QString wheel;         // a wheel's name, for a color or gobo wheel
    QString emitter;       // an LED's name, for additive color
    QList<GdtfChannelSet> sets;
};

// One DMX channel of a mode: its bytes (coarse first, 1 for the fixture's
// first address), the geometry it acts on, and its functions in order.
struct GdtfChannel {
    QString geometry;
    QList<int> offsets;
    QList<GdtfFunction> functions;
    qint64 initial = 0;    // its value at rest, in its own resolution
    int bytes() const { return int(offsets.size()); }
    qint64 maximum() const { return (qint64(1) << (8 * std::max(1, bytes()))) - 1; }
    // The function that `value` falls in, and where it ends.
    int functionAt(qint64 value) const;
    qint64 functionEnd(int index) const;
};

struct GdtfMode {
    QString name;
    int footprint = 0;
    QList<GdtfChannel> channels; // on the first DMX break
};

// A geometry that turns (a yoke, a head): where it sits at rest in the
// fixture, and the one it turns with.
struct GdtfJoint {
    QString geometry;
    int parent = -1;        // its joint, -1 for the fixture's body
    QMatrix4x4 rest;        // in the fixture, meters
    // Inside a geometry reference (one head of several): its channels are
    // counted from the reference's offset.
    int referenceOffset = 0;
    bool inReference = false;
};

// One part of the fixture in 3D: where it sits in the fixture (GDTF's
// axes: Z up, the beam leaving along -Z), how big its model is, and the
// model file inside the .gdtf when there is a glTF one.
struct GdtfPart {
    QString model;      // the model's name
    QString file;       // its file name without extension, or empty
    QString gltfEntry;  // "models/gltf/<file>.glb" when the archive has it
    QString entry3ds;   // else "models/3ds/<file>.3ds", as the archive spells it, when it has that
    QVector3D size;     // length (X), width (Y), height (Z), in meters
    QMatrix4x4 world;   // in the fixture, meters
    // The same with the body level: a body tipped on its yoke (a profile
    // focused down, say) set straight, as a plan draws it.
    QMatrix4x4 plan;
    int joint = 0;      // the joint it turns with (0: the body)
    // Its 3D model's triangles, three corners each, in its own frame (meters,
    // Z up) as `world` places it: empty without one, or when off in size.
    QVector<QVector3D> mesh;
    // Its glTF model's units to metres: 1, or 0.001 for one drawn in millimetres.
    double modelScale = 1;
};

struct GdtfBeam {
    QMatrix4x4 world;
    double angle = 25;  // the beam angle, degrees
    double radius = 0.05;
    int joint = 0;
    // The geometries it is in, itself first: a channel on any of them acts
    // on it. Those before `referenceFrom` come from a referenced geometry,
    // their channels counted from `referenceOffset`.
    QStringList chain;
    int referenceFrom = 0;
    int referenceOffset = 0;
};

struct GdtfType {
    QString fileName;      // the .gdtf file's name, as MVR refers to it
    QString path;          // where it is on disk
    QString manufacturer;
    QString name;
    QString shortName;
    QString longName;
    QString description;
    QString fixtureTypeId; // GDTF's own UUID for the type
    QList<GdtfMode> modes;
    double weight = 0;     // kg
    bool sizeGuessed = false; // a part had no size nor 3D file: drawn at a small moving head's
    double power = 0;      // W
    double beamAngle = 0;  // degrees
    double fieldAngle = 0;
    // Its zoom's reach, degrees, from its Zoom channel (the widest of its
    // modes); both 0 when it has no zoom.
    double zoomFrom = 0, zoomTo = 0;
    bool hasZoom() const { return zoomTo - zoomFrom > 0.5; }
    // Its beam for a legend, in degrees, without the sign: "10–53" for a zoom,
    // else "25"; empty when the file gives none.
    QString beamText() const;
    QString beamType;
    double luminousFlux = 0;
    bool moving = false;   // has a pan or tilt axis
    QList<QRectF> outline; // the parts as seen from above, level, in meters around the fixture's origin
    // The same drawn from its 3D models: each part's outline seen from above,
    // level, its pieces' shapes joined; empty when its models are missing or
    // off in size.
    QList<QPainterPath> silhouette;
    // Round all of them together: the symbol's own outline.
    QPainterPath silhouetteOutline;
    QList<QPointF> emitters; // where the beams leave, in the same coordinates
    QList<GdtfPart> parts;
    QList<GdtfBeam> beams;
    // Joint 0 is the body; the others turn on pan and tilt.
    QList<GdtfJoint> joints;
    // A fixture with no pan or tilt of its own, its body on a yoke (a PAR, a
    // profile, an LED wash on its bracket): the body's joint, which a hand
    // tilts about its origin (a pivot geometry on the knobs' axis, or the body
    // itself) while the yoke still hangs; 0 for any other, tilted whole.
    int tiltJoint = 0;
    // One LXCAD made up to 6.0.2, its geometries' axes down the columns of
    // their Position: read as such, and set right in the scenes it goes in.
    bool axesInColumns = false;
    // That body tilted `degrees` (about its X, as a fixture's tilt), in the
    // fixture, meters: the identity for a fixture without one.
    QMatrix4x4 tiltTurn(double degrees) const;
    // Color wheels' slots (1 on) and LEDs, as sRGB.
    QHash<QString, QList<QColor>> wheels;
    // The same slots' names and images (wheels/<media>.png in the file; empty
    // for an open slot or a filter).
    QHash<QString, QStringList> wheelNames, wheelMedia;
    QHash<QString, QColor> emitterColors;
    double emitterRadius = 0;
    // Its plugs and sockets as the file names them: "POWER IN: PowerconTRUE1".
    // GDTF says what they are, not where on the body they sit.
    QStringList connectors;
    QString thumbnailName; // the archive entry, without its extension
    QByteArray thumbnail;  // PNG or SVG bytes
    QString thumbnailFormat;

    bool isValid() const { return !name.isEmpty(); }
    QString label() const { return manufacturer.isEmpty() ? name : manufacturer + QLatin1Char(' ') + name; }
    int modeIndex(const QString &mode) const;
    QRectF bounds() const;
};
Q_DECLARE_METATYPE(GdtfType)

namespace Gdtf {
// Reads a .gdtf file. On failure, the returned type is not valid and
// `error` says why.
GdtfType load(const QString &path, QString *error = nullptr);
// The same as a list shows it (name, modes and their footprints, whether it
// has a 3D shape, where its thumbnail is), from its description.xml alone:
// no model read. For a whole catalogue looked at.
GdtfType loadLight(const QString &path, QString *error = nullptr);
// A type trimmed down to what loadLight keeps.
GdtfType light(const GdtfType &type);
// The same from its description.xml alone, for tests and for files inside an MVR.
GdtfType parseDescription(const QByteArray &xml, QString *error = nullptr);
// Whether a file's Positions have their axes down the columns: the ones LXPlot
// made up to 6.0.2 (GDTF has them in rows).
bool axesInColumns(const QString &description, const QDomElement &geometries);
// Such a description.xml with every Position's axes in rows.
QByteArray axesInRows(const QByteArray &xml);
// A description.xml LXCAD made up to 6.0.2 with its shutters open where they
// are: a Shutter1 goes from 0 (closed) to 1 (open), and those files had that
// whole range on every step, so that an "Open" at a single value was closed.
QByteArray shuttersOpen(const QByteArray &xml);
// "128/1" in a channel `bytes` wide.
qint64 dmxValue(const QString &text, int bytes);
// CIE "x,y,Y" as an sRGB color at full brightness.
QColor cieColor(const QString &xyY);
// The outline of triangles laid flat (three corners each, in meters): what
// they cover, traced as a path in the same units.
QPainterPath outlineOf(const QList<QPointF> &corners);
}
