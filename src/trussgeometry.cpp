#include "trussgeometry.h"

#include <QVector3D>
#include <cmath>

#include "truss.h"

TrussGeometry::TrussGeometry(QQuick3DObject *parent) : QQuick3DGeometry(parent) {}

void TrussGeometry::setTruss(const QString &id) {
    if (id == m_truss)
        return;
    m_truss = id;
    rebuild();
}

void TrussGeometry::setLength(double mm) {
    if (std::abs(mm - m_length) < 0.01)
        return;
    m_length = mm;
    rebuild();
}

void TrussGeometry::setParts(const QVariantList &parts) {
    if (parts == m_parts)
        return;
    m_parts = parts;
    rebuild();
}

void TrussGeometry::setStartPlate(bool on) {
    if (on == m_startPlate)
        return;
    m_startPlate = on;
    rebuild();
}

void TrussGeometry::rebuild() {
    clear();
    m_barCount = 0;
    const TrussModel *model = TrussModel::find(m_truss);
    QByteArray vertices;
    QVector3D lo(1e9f, 1e9f, 1e9f), hi(-1e9f, -1e9f, -1e9f);
    if (model && m_length > 0) {
        QList<double> parts;
        for (const QVariant &p : std::as_const(m_parts))
            parts.append(p.toDouble());
        const QList<TrussModel::Bar> bars = TrussModel::clipped(model->bars(m_length, parts, m_startPlate), m_clipAt, m_clipSlope);
        m_barCount = int(bars.size());
        const float half = float(m_length / 2);
        // Plan mm (x along, y across, z up) to scene units (x along, y up, z across).
        auto scene = [half](const QVector3D &p) { return QVector3D((p.x() - half) / 10, p.z() / 10, p.y() / 10); };
        auto put = [&vertices, &lo, &hi](const QVector3D &p, const QVector3D &n) {
            const float v[6] = {p.x(), p.y(), p.z(), n.x(), n.y(), n.z()};
            vertices.append(reinterpret_cast<const char *>(v), sizeof v);
            lo = QVector3D(std::min(lo.x(), p.x()), std::min(lo.y(), p.y()), std::min(lo.z(), p.z()));
            hi = QVector3D(std::max(hi.x(), p.x()), std::max(hi.y(), p.y()), std::max(hi.z(), p.z()));
        };
        vertices.reserve(qsizetype(bars.size()) * 8 * 6 * 24);
        for (const TrussModel::Bar &bar : bars) {
            const QVector3D a = scene(bar.a), b = scene(bar.b), axis = b - a;
            if (axis.lengthSquared() < 1e-8f)
                continue;
            const QVector3D d = axis.normalized();
            const QVector3D other = std::abs(d.y()) < 0.9f ? QVector3D(0, 1, 0) : QVector3D(1, 0, 0);
            const QVector3D u = QVector3D::crossProduct(d, other).normalized(), v = QVector3D::crossProduct(d, u);
            const float r = bar.diameter / 20;
            // Thick tubes rounder than thin ones.
            const int sides = bar.diameter >= model->chord * 0.9 ? 10 : 6;
            for (int i = 0; i < sides; ++i) {
                const double t0 = 2 * M_PI * i / sides, t1 = 2 * M_PI * (i + 1) / sides;
                const QVector3D n0 = u * float(std::cos(t0)) + v * float(std::sin(t0));
                const QVector3D n1 = u * float(std::cos(t1)) + v * float(std::sin(t1));
                put(a + n0 * r, n0);
                put(b + n0 * r, n0);
                put(b + n1 * r, n1);
                put(a + n0 * r, n0);
                put(b + n1 * r, n1);
                put(a + n1 * r, n1);
            }
        }
    }
    if (!vertices.isEmpty()) {
        setStride(6 * sizeof(float));
        setPrimitiveType(PrimitiveType::Triangles);
        addAttribute(Attribute::PositionSemantic, 0, Attribute::F32Type);
        addAttribute(Attribute::NormalSemantic, 3 * sizeof(float), Attribute::F32Type);
        setVertexData(vertices);
        setBounds(lo, hi);
    }
    update();
    emit changed();
}
