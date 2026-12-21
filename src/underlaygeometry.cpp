#include "underlaygeometry.h"

#include <QVector3D>

#include "plan.h"

UnderlayGeometry::UnderlayGeometry(QQuick3DObject *parent) : QQuick3DGeometry(parent) {}

void UnderlayGeometry::setPlan(Plan *plan) {
    if (plan == m_plan)
        return;
    m_plan = plan;
    rebuild();
}

void UnderlayGeometry::setRevision(int revision) {
    if (revision == m_revision)
        return;
    m_revision = revision;
    rebuild();
}

void UnderlayGeometry::rebuild() {
    // Made again only when a drawing changed, not on every change to the plan.
    QByteArray key;
    if (m_plan)
        for (const Underlay &u : m_plan->underlays())
            if (u.visible)
                key += u.key();
    if (key == m_builtFor && !m_builtFor.isNull())
        return;
    m_builtFor = key.isNull() ? QByteArray("") : key;
    clear();
    const QList<QPair<QVector3D, QVector3D>> lines = m_plan ? m_plan->underlayLines() : QList<QPair<QVector3D, QVector3D>>();
    m_empty = lines.isEmpty();
    if (!m_empty) {
        QByteArray vertices;
        vertices.resize(lines.size() * 2 * 3 * qsizetype(sizeof(float)));
        float *v = reinterpret_cast<float *>(vertices.data());
        QVector3D lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
        // The room's mm (z up) to the scene's cm (y up, z toward the audience).
        for (const auto &l : lines)
            for (const QVector3D &p : {l.first, l.second}) {
                const QVector3D q(p.x() / 10, p.z() / 10, -p.y() / 10);
                *v++ = q.x();
                *v++ = q.y();
                *v++ = q.z();
                lo = QVector3D(std::min(lo.x(), q.x()), std::min(lo.y(), q.y()), std::min(lo.z(), q.z()));
                hi = QVector3D(std::max(hi.x(), q.x()), std::max(hi.y(), q.y()), std::max(hi.z(), q.z()));
            }
        setStride(3 * sizeof(float));
        setPrimitiveType(PrimitiveType::Lines);
        addAttribute(Attribute::PositionSemantic, 0, Attribute::F32Type);
        setVertexData(vertices);
        setBounds(lo, hi);
    }
    update();
    emit changed();
}
