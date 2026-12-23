#pragma once

#include <QList>
#include <QQuick3DGeometry>

// A drape as cloth: a sheet `width` across and `height` tall (mm), in folds,
// centred on its middle, in scene units (10 mm), x across it, y up, z the
// way its folds swing.
class DrapeGeometry : public QQuick3DGeometry {
    Q_OBJECT
    Q_PROPERTY(double width READ width WRITE setWidth NOTIFY changed)
    Q_PROPERTY(double height READ height WRITE setHeight NOTIFY changed)
    // 0: the cloth. +1 or -1: instead, a line down the hollow of each fold as
    // seen from that side of it (+z or -z), just in front of the cloth.
    Q_PROPERTY(int hollows READ hollows WRITE setHollows NOTIFY changed)

public:
    explicit DrapeGeometry(QQuick3DObject *parent = nullptr);

    double width() const { return m_width; }
    void setWidth(double mm);
    double height() const { return m_height; }
    void setHeight(double mm);
    int hollows() const { return m_hollows; }
    void setHollows(int side);

    // How far a fold swings out (mm) at a point `x` mm along a drape: a full
    // fold every kFold mm.
    static constexpr double kFold = 300, kSwing = 45;
    static double swing(double x);
    // Where, along a drape `width` mm wide, its folds are hollowest seen from
    // `side` (+1 from +z, -1 from -z).
    static QList<double> hollowsAt(double width, int side);

signals:
    void changed();

private:
    void rebuild();

    double m_width = 0, m_height = 0;
    int m_hollows = 0;
};
