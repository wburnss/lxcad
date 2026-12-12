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
#include <QString>

// What the plan needs from one .gdtf file: who makes it, its DMX modes and
// their footprints, its physical data, and a top view drawn from the
// bounding boxes of its parts, so even files with only .3ds models have a
// symbol. Lengths are in meters, as GDTF writes them.
struct GdtfMode {
    QString name;
    int footprint = 0;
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
};

struct GdtfBeam {
    QMatrix4x4 world;
    double angle = 25;  // the beam angle, degrees
    double radius = 0.05;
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
    double power = 0;      // W
    double beamAngle = 0;  // degrees
    double fieldAngle = 0;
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
// The same from its description.xml alone, for tests and for files inside an MVR.
GdtfType parseDescription(const QByteArray &xml, QString *error = nullptr);
}
