#pragma once

#include <QColor>
#include <QList>
#include <QString>
#include <QVector2D>
#include <QVector3D>

// Just enough of glTF's binary form (.glb) to draw a fixture's models: their
// triangles, with each node's transform applied, in the file's own axes
// (metres, Y up). No textures, materials, skins or compressed meshes.
namespace Glb {

// What a surface is made of: its colour, and the picture on it (a JPEG or
// PNG, its UVs glTF's: from the picture's top left), if it has one.
struct Material {
    QColor color = Qt::white;
    QByteArray image;
};

struct Mesh {
    QList<QVector3D> points;
    QList<quint32> triangles; // three indices into points a triangle
    // parse() only, when the file has them: each point's place on its
    // picture, each triangle's material (an index into materials, -1 none).
    QList<QVector2D> uvs;
    QList<int> materialOf;
    QList<Material> materials;
    bool isEmpty() const { return triangles.isEmpty(); }
};

// A mesh with its materials as a .glb (glTF's axes and metres): a primitive
// for each material, its picture in the file, seen from both sides.
QByteArray writeMaterials(const Mesh &mesh);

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

// Fewer triangles, the same shape at a distance: the points within one cube
// of `cell` (metres) on a grid become one, at their middle, and the
// triangles that fold to a line or repeat another are left out.
Mesh simplify(const Mesh &mesh, float cell);
// load(path) simplified, kept too.
const Mesh &loadSimplified(const QString &path, float cell);
Mesh parse(const QByteArray &data);
// What a .glb drawn in other units than glTF's metres (some makers' are in
// millimetres) is multiplied by to be the size the description gives it:
// 1, 0.001, 0.01 or 0.0254 when that brings it within a fifth of it; else
// stretched to that size (a disc drawn 685 mm across for 410).
double unitScale(const Mesh &mesh, const QVector3D &size);

} // namespace Glb
