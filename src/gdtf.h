#pragma once

#include <QByteArray>
#include <QList>
#include <QMetaType>
#include <QPointF>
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
    QList<QRectF> outline; // the parts as seen from above, in meters around the fixture's origin
    QList<QPointF> emitters; // where the beams leave, in the same coordinates
    double emitterRadius = 0;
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
