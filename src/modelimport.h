#pragma once

#include "glb.h"

#include <QList>
#include <QString>
#include <QVector3D>

// 3D models from other programs, to stand on a plan as props: glTF (.glb,
// .gltf), Wavefront .obj, .stl, Collada .dae (SketchUp's, among others), .3ds.
namespace ModelImport {

struct Model {
    QList<QVector3D> points;   // in the file's own units and axes
    QList<quint32> triangles;  // three indices into points a triangle
    QList<qsizetype> groups;   // where each part starts (an object, a node), in triangles
    // What its surfaces are made of: each triangle's material (an index into
    // materials, -1 none), each triangle corner's place on that material's
    // picture (glTF's way: from the picture's top left), when it has pictures.
    QList<int> materialOf;
    QList<Glb::Material> materials;
    QList<QVector2D> uvs;
    double unitMm = 0;         // what one of its units is in mm, when the file says (0: it doesn't)
    bool yUp = false;          // its up is Y (glTF, most .obj), not Z
    QString error;             // why it can't be read, in the app's language
};

// The file's triangles, every part of it.
Model read(const QString &path);
// Its units in mm when the file doesn't say, from how big it is: metres when
// it is 20 units at most, centimetres when 300 at most, else millimetres.
double guessUnit(const Model &model);
// The file types it reads, as a file picker's patterns.
QStringList patterns();

} // namespace ModelImport
