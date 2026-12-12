#pragma once

#include <QColor>
#include <QList>
#include <QString>
#include <QVector3D>

// Just enough of glTF's binary form (.glb) to draw a fixture's models: their
// triangles, with each node's transform applied, in the file's own axes
// (metres, Y up). No textures, materials, skins or compressed meshes.
namespace Glb {

struct Mesh {
    QList<QVector3D> points;
    QList<quint32> triangles; // three indices into points a triangle
    bool isEmpty() const { return triangles.isEmpty(); }
};

// A mesh as a .glb, in glTF's axes and metres: one colour, seen from both
// sides; `flat` gives each triangle its own corners and their normal, so it
// is lit facet by facet even by a reader that works out no normals itself.
QByteArray write(const Mesh &mesh, const QColor &color, bool flat = false);

// The triangles of a .3ds file, every object of it, in its own axes and
// units (whatever its maker drew in: millimetres, inches...).
Mesh parse3ds(const QByteArray &data);

// A part's .3ds model in metres and glTF's axes (GDTF's Z up is glTF's Y), at
// the size the description gives the part (`size`: length, width, height,
// metres): the middle one of the three axes' ratios, so one size given wrong
// does not stretch it. Makers draw in mm, inches or metres.
Mesh from3ds(const QByteArray &data, const QVector3D &size);

// Read once, then kept; an empty mesh for a file it cannot read.
const Mesh &load(const QString &path);
Mesh parse(const QByteArray &data);

} // namespace Glb
