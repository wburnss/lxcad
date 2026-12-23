#include "drapegeometry.h"

#include <QVector3D>
#include <cmath>

DrapeGeometry::DrapeGeometry(QQuick3DObject *parent) : QQuick3DGeometry(parent) {}

void DrapeGeometry::setWidth(double mm) {
    if (mm == m_width)
        return;
    m_width = mm;
    rebuild();
}

void DrapeGeometry::setHeight(double mm) {
    if (mm == m_height)
        return;
    m_height = mm;
    rebuild();
}

void DrapeGeometry::setHollows(int side) {
    side = side > 0 ? 1 : side < 0 ? -1 : 0;
    if (side == m_hollows)
        return;
    m_hollows = side;
    rebuild();
}

QList<double> DrapeGeometry::hollowsAt(double width, int side) {
    // Farthest from the viewer: swing at -side * kSwing.
    QList<double> at;
    for (double x = side > 0 ? kFold * 0.75 : kFold * 0.25; x < width - 1; x += kFold)
        at.append(x);
    return at;
}

double DrapeGeometry::swing(double x) { return kSwing * std::sin(2 * M_PI * x / kFold); }

void DrapeGeometry::rebuild() {
    clear();
    if (m_width > 0 && m_height > 0 && m_hollows != 0) {
        // Lines top to bottom, a centimetre on the viewer's side of the cloth (nearer, the depth
        // buffer mixes them with it into dots).
        const float top = float(m_height / 20), bottom = -top;
        QByteArray vertices;
        for (double x : hollowsAt(m_width, m_hollows)) {
            const float px = float((x - m_width / 2) / 10), pz = float((swing(x) + 10 * m_hollows) / 10);
            const float v[6] = {px, bottom, pz, px, top, pz};
            vertices.append(reinterpret_cast<const char *>(v), sizeof v);
        }
        setStride(3 * sizeof(float));
        setPrimitiveType(PrimitiveType::Lines);
        addAttribute(Attribute::PositionSemantic, 0, Attribute::F32Type);
        setVertexData(vertices);
        const float half = float(m_width / 20), out = float(kSwing / 10);
        setBounds(QVector3D(-half, bottom, -out), QVector3D(half, top, out));
    } else if (m_width > 0 && m_height > 0) {
        // Eight strips a fold, each straight top to bottom.
        const int strips = std::max(2, int(std::ceil(m_width / kFold * 8)));
        const float top = float(m_height / 20), bottom = -top;
        QByteArray vertices;
        vertices.reserve(strips * 6 * 6 * int(sizeof(float)));
        auto at = [&](int i, float y) {
            const double x = m_width * i / strips;
            return QVector3D(float((x - m_width / 2) / 10), y, float(swing(x) / 10));
        };
        auto normal = [&](int i) {
            const double x = m_width * i / strips;
            const double slope = kSwing * 2 * M_PI / kFold * std::cos(2 * M_PI * x / kFold);
            return QVector3D(float(-slope), 0, 1).normalized();
        };
        auto put = [&](const QVector3D &p, const QVector3D &n) {
            const float v[6] = {p.x(), p.y(), p.z(), n.x(), n.y(), n.z()};
            vertices.append(reinterpret_cast<const char *>(v), sizeof v);
        };
        for (int i = 0; i < strips; ++i) {
            const QVector3D n0 = normal(i), n1 = normal(i + 1);
            put(at(i, bottom), n0);
            put(at(i + 1, bottom), n1);
            put(at(i + 1, top), n1);
            put(at(i, bottom), n0);
            put(at(i + 1, top), n1);
            put(at(i, top), n0);
        }
        setStride(6 * sizeof(float));
        setPrimitiveType(PrimitiveType::Triangles);
        addAttribute(Attribute::PositionSemantic, 0, Attribute::F32Type);
        addAttribute(Attribute::NormalSemantic, 3 * sizeof(float), Attribute::F32Type);
        setVertexData(vertices);
        const float half = float(m_width / 20), out = float(kSwing / 10);
        setBounds(QVector3D(-half, bottom, -out), QVector3D(half, top, out));
    }
    update();
    emit changed();
}
