#pragma once

#include <QQuick3DGeometry>

class Plan;

// One part of a line array, a block of subs or a crash barrier as it looks, in the 3D scene's units (10 mm), x
// across, y up, z toward the audience: "body" its cabinets' wedge-shaped
// boxes, "grille" their fronts, "metal" their rigging and its frame. Part
// "wall": a wall's piece, only its faces that show, its edges through the
// corners of the pieces in line with it, so no seam opens between them.
class DetailGeometry : public QQuick3DGeometry {
    Q_OBJECT
    Q_PROPERTY(Plan *plan READ plan WRITE setPlan NOTIFY changed)
    Q_PROPERTY(QString uuid READ uuid WRITE setUuid NOTIFY changed)
    Q_PROPERTY(QString part READ part WRITE setPart NOTIFY changed)
    Q_PROPERTY(int revision READ revision WRITE setRevision NOTIFY changed)

public:
    explicit DetailGeometry(QQuick3DObject *parent = nullptr);
    Plan *plan() const { return m_plan; }
    void setPlan(Plan *plan);
    QString uuid() const { return m_uuid; }
    void setUuid(const QString &uuid);
    QString part() const { return m_part; }
    void setPart(const QString &part);
    int revision() const { return m_revision; }
    void setRevision(int revision);

signals:
    void changed();

private:
    void rebuild();
    void buildSubs(const struct Tape &tape);
    void buildBarrier(const struct Tape &tape);
    void buildWall(const struct Tape &tape);
    void finish(const QByteArray &vertices, const QVector3D &lo, const QVector3D &hi, bool uv = false);
    Plan *m_plan = nullptr;
    QString m_uuid, m_part;
    int m_revision = 0;
    QByteArray m_builtFor;
};
