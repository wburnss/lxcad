#pragma once

#include <QQuick3DGeometry>

// A drape as cloth: a sheet `width` across and `height` tall (mm), in folds,
// centred on its middle, in scene units (10 mm), x across it, y up, z the
// way its folds swing.
class DrapeGeometry : public QQuick3DGeometry {
    Q_OBJECT
    Q_PROPERTY(double width READ width WRITE setWidth NOTIFY changed)
    Q_PROPERTY(double height READ height WRITE setHeight NOTIFY changed)

public:
    explicit DrapeGeometry(QQuick3DObject *parent = nullptr);

    double width() const { return m_width; }
    void setWidth(double mm);
    double height() const { return m_height; }
    void setHeight(double mm);

    // How far a fold swings out (mm) at a point `x` mm along a drape: a full
    // fold every kFold mm.
    static constexpr double kFold = 300, kSwing = 45;
    static double swing(double x);

signals:
    void changed();

private:
    void rebuild();

    double m_width = 0, m_height = 0;
};
