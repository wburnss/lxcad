#include "gobodata.h"

#include <QByteArray>

GoboData::GoboData(QQuick3DObject *parent) : QQuick3DTextureData(parent) {
    setFormat(QQuick3DTextureData::RGBA32F);
    setBeams({});
}

void GoboData::setBeams(const QList<Beam> &beams) {
    const int rows = std::max<int>(1, int(beams.size()));
    QByteArray bytes(rows * 5 * 4 * int(sizeof(float)), 0);
    auto *f = reinterpret_cast<float *>(bytes.data());
    for (const Beam &b : beams) {
        const float row[20] = {b.origin.x(),    b.origin.y(),    b.origin.z(),    b.tanHalf,
                               b.direction.x(), b.direction.y(), b.direction.z(), b.lensRadius,
                               b.across.x(),    b.across.y(),    b.across.z(),    b.reach,
                               b.tint.x(),      b.tint.y(),      b.tint.z(),      b.tint.w(),
                               b.shadowTan,     b.shadowTile,    0,               0};
        std::copy(row, row + 20, f);
        f += 20;
    }
    setSize(QSize(5, rows));
    setTextureData(bytes);
}
