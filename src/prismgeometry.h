#pragma once

#include <QPolygonF>
#include <QQuick3DGeometry>
#include <QVariantList>

// A block of any outline standing up: `points` its corners seen from above
// (plan mm, about its middle), `height` how tall (mm); centred on its middle
// in scene units (10 mm), x across, y up, z toward the audience (-plan y).
class PrismGeometry : public QQuick3DGeometry {
    Q_OBJECT
    Q_PROPERTY(QVariantList points READ points WRITE setPoints NOTIFY changed)
    Q_PROPERTY(double height READ height WRITE setHeight NOTIFY changed)

public:
    explicit PrismGeometry(QQuick3DObject *parent = nullptr);

    QVariantList points() const { return m_points; }
    void setPoints(const QVariantList &points);
    double height() const { return m_height; }
    void setHeight(double mm);

    // The triangles that fill an outline (any simple polygon), as indices of
    // its corners, each anticlockwise; the outline turned anticlockwise first.
    static QList<int> triangulate(const QPolygonF &outline);

signals:
    void changed();

private:
    void rebuild();

    QVariantList m_points;
    double m_height = 0;
};
