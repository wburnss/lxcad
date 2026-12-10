#pragma once

#include <QQuick3DGeometry>
#include <QVariantList>

// One straight run of truss as a single mesh: every tube TrussModel::bars()
// lists, centred on the run's middle, in scene units (10 mm), x along it,
// y up and z across.
class TrussGeometry : public QQuick3DGeometry {
    Q_OBJECT
    Q_PROPERTY(QString truss READ truss WRITE setTruss NOTIFY changed)
    Q_PROPERTY(double length READ length WRITE setLength NOTIFY changed)
    Q_PROPERTY(QVariantList parts READ parts WRITE setParts NOTIFY changed)
    Q_PROPERTY(bool startPlate READ startPlate WRITE setStartPlate NOTIFY changed)
    Q_PROPERTY(int barCount READ barCount NOTIFY changed)

public:
    explicit TrussGeometry(QQuick3DObject *parent = nullptr);

    QString truss() const { return m_truss; }
    void setTruss(const QString &id);
    double length() const { return m_length; }
    void setLength(double mm);
    QVariantList parts() const { return m_parts; }
    void setParts(const QVariantList &parts);
    bool startPlate() const { return m_startPlate; }
    void setStartPlate(bool on);
    int barCount() const { return m_barCount; }

signals:
    void changed();

private:
    void rebuild();

    QString m_truss;
    double m_length = 0;
    QVariantList m_parts;
    bool m_startPlate = true;
    int m_barCount = 0;
};
