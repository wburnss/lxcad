#pragma once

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

// Read once, then kept; an empty mesh for a file it cannot read.
const Mesh &load(const QString &path);
Mesh parse(const QByteArray &data);

} // namespace Glb
