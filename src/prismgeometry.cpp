#include "prismgeometry.h"

#include <QVector3D>
#include <cmath>

namespace {
double cross(const QPointF &o, const QPointF &a, const QPointF &b) {
    return (a.x() - o.x()) * (b.y() - o.y()) - (a.y() - o.y()) * (b.x() - o.x());
}
double signedArea(const QPolygonF &p) {
    double s = 0;
    for (qsizetype i = 0; i < p.size(); ++i)
        s += p[i].x() * p[(i + 1) % p.size()].y() - p[(i + 1) % p.size()].x() * p[i].y();
    return s / 2;
}
bool inTriangle(const QPointF &p, const QPointF &a, const QPointF &b, const QPointF &c) {
    return cross(a, b, p) >= 0 && cross(b, c, p) >= 0 && cross(c, a, p) >= 0;
}
} // namespace

PrismGeometry::PrismGeometry(QQuick3DObject *parent) : QQuick3DGeometry(parent) {}

void PrismGeometry::setPoints(const QVariantList &points) {
    if (points == m_points)
        return;
    m_points = points;
    rebuild();
}

void PrismGeometry::setHeight(double mm) {
    if (mm == m_height)
        return;
    m_height = mm;
    rebuild();
}

QList<int> PrismGeometry::triangulate(const QPolygonF &outline) {
    // Ear by ear: a corner whose triangle with its neighbours is inside the
    // outline and holds no other corner is cut off, until three are left.
    QList<int> order;
    for (int i = 0; i < outline.size(); ++i)
        order.append(i);
    if (signedArea(outline) < 0)
        std::reverse(order.begin(), order.end());
    QList<int> out;
    int guard = 0;
    while (order.size() > 3 && guard++ < 100000) {
        bool cut = false;
        const int n = int(order.size());
        for (int k = 0; k < n; ++k) {
            const int ia = order[(k + n - 1) % n], ib = order[k], ic = order[(k + 1) % n];
            const QPointF a = outline[ia], b = outline[ib], c = outline[ic];
            if (cross(a, b, c) <= 1e-12)
                continue; // a reflex (or flat) corner
            bool empty = true;
            for (int j : std::as_const(order))
                if (j != ia && j != ib && j != ic && outline[j] != a && outline[j] != b && outline[j] != c
                    && inTriangle(outline[j], a, b, c)) {
                    empty = false;
                    break;
                }
            if (!empty)
                continue;
            out << ia << ib << ic;
            order.removeAt(k);
            cut = true;
            break;
        }
        if (!cut) {
            // Crossing itself or flat throughout: the rest as a fan.
            for (int k = 1; k + 1 < order.size(); ++k)
                out << order[0] << order[k] << order[k + 1];
            return out;
        }
    }
    if (order.size() == 3)
        out << order[0] << order[1] << order[2];
    return out;
}

void PrismGeometry::rebuild() {
    clear();
    QPolygonF outline;
    for (const QVariant &v : std::as_const(m_points))
        outline.append(v.toPointF());
    if (outline.size() > 1 && outline.first() == outline.last())
        outline.removeLast();
    if (outline.size() >= 3 && m_height > 0) {
        if (signedArea(outline) < 0)
            std::reverse(outline.begin(), outline.end());
        const float top = float(m_height / 20), bottom = -top;
        auto at = [](const QPointF &p, float y) { return QVector3D(float(p.x() / 10), y, float(-p.y() / 10)); };
        QByteArray vertices;
        auto put = [&](const QVector3D &p, const QVector3D &n) {
            const float v[6] = {p.x(), p.y(), p.z(), n.x(), n.y(), n.z()};
            vertices.append(reinterpret_cast<const char *>(v), sizeof v);
        };
        const QList<int> tris = triangulate(outline);
        for (qsizetype i = 0; i + 2 < tris.size(); i += 3) {
            const QPointF a = outline[tris[i]], b = outline[tris[i + 1]], c = outline[tris[i + 2]];
            put(at(a, top), {0, 1, 0});
            put(at(b, top), {0, 1, 0});
            put(at(c, top), {0, 1, 0});
            put(at(a, bottom), {0, -1, 0});
            put(at(c, bottom), {0, -1, 0});
            put(at(b, bottom), {0, -1, 0});
        }
        for (qsizetype i = 0; i < outline.size(); ++i) {
            const QPointF p = outline[i], q = outline[(i + 1) % outline.size()];
            const QPointF e = q - p;
            const double len = std::hypot(e.x(), e.y());
            if (len <= 0)
                continue;
            // Outward, to the right of an anticlockwise outline.
            const QVector3D n(float(e.y() / len), 0, float(e.x() / len));
            put(at(p, bottom), n);
            put(at(q, bottom), n);
            put(at(q, top), n);
            put(at(p, bottom), n);
            put(at(q, top), n);
            put(at(p, top), n);
        }
        setStride(6 * sizeof(float));
        setPrimitiveType(PrimitiveType::Triangles);
        addAttribute(Attribute::PositionSemantic, 0, Attribute::F32Type);
        addAttribute(Attribute::NormalSemantic, 3 * sizeof(float), Attribute::F32Type);
        setVertexData(vertices);
        const QRectF r = outline.boundingRect();
        setBounds(QVector3D(float(r.left() / 10), bottom, float(-r.bottom() / 10)),
                  QVector3D(float(r.right() / 10), top, float(-r.top() / 10)));
    }
    update();
    emit changed();
}
