#pragma once

#include <QQuick3DTextureData>
#include <QVector3D>
#include <QVector4D>

// The beams that cast a gobo, for the 3D view's gobo effect (gobolight.frag)
// and their cones (gobobeam.frag): five RGBA float texels a beam, a row each,
// in the scene's centimetres.
//   0: origin (the lens), tan of the half angle
//   1: direction, radius at the lens
//   2: across (the gobo's own x), how far along it still lights
//   3: color × strength, which gobo picture (Simulator::goboImages)
//   4: tan of its shadow camera's half angle, its tile in the shadow atlas
//      (-1: none, it casts no shadows), 0, 0
class GoboData : public QQuick3DTextureData {
    Q_OBJECT
public:
    struct Beam {
        QVector3D origin, direction, across;
        float tanHalf = 0, lensRadius = 0, reach = 0;
        QVector4D tint; // rgb × strength, and the picture's slot in w
        float shadowTan = 1, shadowTile = -1;
    };
    explicit GoboData(QQuick3DObject *parent = nullptr);
    void setBeams(const QList<Beam> &beams);
};
