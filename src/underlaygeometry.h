#pragma once

#include <QPointer>
#include <QQuick3DGeometry>

class Plan;

// The CAD drawings under the plan as lines on the 3D view's floor, in scene
// units (10 mm), a little over it so they never flicker into it.
class UnderlayGeometry : public QQuick3DGeometry {
    Q_OBJECT
    Q_PROPERTY(Plan *plan READ plan WRITE setPlan NOTIFY changed)
    // Only there so a binding to plan.revision makes it again on every change.
    Q_PROPERTY(int revision READ revision WRITE setRevision NOTIFY changed)
    // Whether there is anything to draw.
    Q_PROPERTY(bool empty READ empty NOTIFY changed)

public:
    explicit UnderlayGeometry(QQuick3DObject *parent = nullptr);

    Plan *plan() const { return m_plan; }
    void setPlan(Plan *plan);
    int revision() const { return m_revision; }
    void setRevision(int revision);
    bool empty() const { return m_empty; }

signals:
    void changed();

private:
    void rebuild();

    QPointer<Plan> m_plan;
    int m_revision = -1;
    bool m_empty = true;
    QByteArray m_builtFor;
};
