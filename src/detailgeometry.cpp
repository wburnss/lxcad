#include "detailgeometry.h"

#include "linearray.h"
#include "subwoofer.h"
#include "barrier.h"
#include "props.h"
#include "plan.h"

#include <QtMath>
#include <cmath>

DetailGeometry::DetailGeometry(QQuick3DObject *parent) : QQuick3DGeometry(parent) {}

void DetailGeometry::setPlan(Plan *plan) {
    if (plan == m_plan)
        return;
    m_plan = plan;
    rebuild();
}

void DetailGeometry::setUuid(const QString &uuid) {
    if (uuid == m_uuid)
        return;
    m_uuid = uuid;
    rebuild();
}

void DetailGeometry::setPart(const QString &part) {
    if (part == m_part)
        return;
    m_part = part;
    rebuild();
}

void DetailGeometry::setRevision(int revision) {
    if (revision == m_revision)
        return;
    m_revision = revision;
    rebuild();
}

namespace {

QVector3D scene(const QVector3D &p) { return QVector3D(p.x() / 10, p.z() / 10, -p.y() / 10); }

struct Mesh {
    QByteArray vertices;
    QVector3D lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    void tri(const QVector3D &a, const QVector3D &b, const QVector3D &c) {
        const QVector3D n = QVector3D::crossProduct(b - a, c - a).normalized();
        for (const QVector3D &p : {a, b, c}) {
            const float v[6] = {p.x(), p.y(), p.z(), n.x(), n.y(), n.z()};
            vertices.append(reinterpret_cast<const char *>(v), sizeof v);
            lo = QVector3D(std::min(lo.x(), p.x()), std::min(lo.y(), p.y()), std::min(lo.z(), p.z()));
            hi = QVector3D(std::max(hi.x(), p.x()), std::max(hi.y(), p.y()), std::max(hi.z(), p.z()));
        }
    }
    void quad(const QVector3D &a, const QVector3D &b, const QVector3D &c, const QVector3D &d) {
        tri(a, b, c);
        tri(a, c, d);
    }
    // A triangle wound to face away from `inside`.
    void triOut(const QVector3D &a, QVector3D b, QVector3D c, const QVector3D &inside) {
        if (QVector3D::dotProduct(QVector3D::crossProduct(b - a, c - a), a - inside) < 0)
            std::swap(b, c);
        tri(a, b, c);
    }
    // A short cylinder in plan mm: the middle of its front face, a unit out of
    // that face, its radius and depth (a driver's surround, a dust cap).
    void cylinder(const QVector3D &front, const QVector3D &out, double r, double depth, int n = 24) {
        QVector3D u = QVector3D::crossProduct(out, QVector3D(0, 0, 1));
        if (u.length() < 1e-3f)
            u = QVector3D::crossProduct(out, QVector3D(1, 0, 0));
        u.normalize();
        const QVector3D v = QVector3D::crossProduct(out, u).normalized();
        const QVector3D f = scene(front), bk = scene(front - out * float(depth)), inside = (f + bk) / 2;
        auto rim = [&](int i, const QVector3D &c) {
            const double a = 2 * M_PI * i / n;
            return scene(c + (u * float(std::cos(a)) + v * float(std::sin(a))) * float(r));
        };
        for (int i = 0; i < n; ++i) {
            const QVector3D f0 = rim(i, front), f1 = rim(i + 1, front);
            const QVector3D b0 = rim(i, front - out * float(depth)), b1 = rim(i + 1, front - out * float(depth));
            triOut(f0, f1, b1, inside);
            triOut(f0, b1, b0, inside);
            triOut(f, f0, f1, inside);
        }
    }
    // A hexahedron from its corners in plan mm, as ArrayShape::Box orders them:
    // top-front-left, top-front-right, bottom-front-right, bottom-front-left, then the back.
    void block(const ArrayShape::Box &b) {
        QVector3D s[8];
        for (int i = 0; i < 8; ++i)
            s[i] = scene(b[i]);
        // Each face wound so its normal points out, whichever way the box is turned.
        const QVector3D middle = (s[0] + s[6]) / 2;
        auto face = [&](int i, int j, int k, int l) {
            const QVector3D n = QVector3D::crossProduct(s[j] - s[i], s[k] - s[i]);
            if (QVector3D::dotProduct(n, (s[i] + s[k]) / 2 - middle) >= 0)
                quad(s[i], s[j], s[k], s[l]);
            else
                quad(s[l], s[k], s[j], s[i]);
        };
        face(0, 1, 2, 3); // front
        face(5, 4, 7, 6); // back
        face(4, 5, 1, 0); // top
        face(3, 2, 6, 7); // bottom
        face(4, 0, 3, 7); // left
        face(1, 5, 6, 2); // right
    }
};

// A box between corners given as a point plus offsets along the cabinet's own axes (mm).
ArrayShape::Box boxAlong(const QVector3D &origin, const QVector3D &across, const QVector3D &down, const QVector3D &back,
                         double x0, double x1, double z0, double z1, double y0, double y1) {
    auto at = [&](double x, double z, double y) { return origin + across * float(x) + down * float(z) + back * float(y); };
    return {at(x0, z0, y0), at(x1, z0, y0), at(x1, z1, y0), at(x0, z1, y0), at(x0, z0, y1), at(x1, z0, y1), at(x1, z1, y1), at(x0, z1, y1)};
}

// A cabinet's own axes and size, from its box.
struct Cabinet {
    QVector3D o, across, down, back;
    double w, h, d;
    explicit Cabinet(const ArrayShape::Box &b)
        : o(b[0]), across((b[1] - b[0]).normalized()), down((b[3] - b[0]).normalized()), back((b[4] - b[0]).normalized()),
          w((b[1] - b[0]).length()), h((b[3] - b[0]).length()), d((b[4] - b[0]).length()) {}
    ArrayShape::Box box(double x0, double x1, double z0, double z1, double y0, double y1) const {
        return boxAlong(o, across, down, back, x0, x1, z0, z1, y0, y1);
    }
    QVector3D at(double x, double z, double y) const { return o + across * float(x) + down * float(z) + back * float(y); }
};

// How far its front is set back behind its grille, where its drivers are.
constexpr double recess = 50;

// A cabinet's front, inside a frame `side` wide at its sides and `rim` at its
// top and bottom: its grille in slats across, seen between them its drivers
// on the face recess back.
void front(Mesh &mesh, const QString &part, const Cabinet &c, double side, double rim) {
    if (part == QLatin1String("body")) {
        mesh.block(c.box(side - 25, side, rim - 25 > 0 ? rim - 25 : 0, c.h - std::max(0.0, rim - 25), 12, recess));
        mesh.block(c.box(c.w - side, c.w - side + 25, rim - 25 > 0 ? rim - 25 : 0, c.h - std::max(0.0, rim - 25), 12, recess));
        mesh.block(c.box(side, c.w - side, std::max(0.0, rim - 25), rim, 12, recess));
        mesh.block(c.box(side, c.w - side, c.h - rim, c.h - std::max(0.0, rim - 25), 12, recess));
    } else if (part == QLatin1String("grille")) {
        // Slats 9 mm high, 9 apart: the drivers show between them.
        for (double z = rim + 4; z + 9 <= c.h - rim - 2; z += 18)
            mesh.block(c.box(side + 2, c.w - side - 2, z, z + 9, 10, 16));
    } else if (part == QLatin1String("plate")) {
        // The grille as one plate, for a sketch.
        mesh.block(c.box(side + 2, c.w - side - 2, rim + 2, c.h - rim - 2, 10, 16));
    }
}

// A driver on a cabinet's recessed face: its surround and cone dark, its dust cap a shade lighter.
void driver(Mesh &mesh, const QString &part, const Cabinet &c, double x, double z, double r) {
    const QVector3D face = c.at(x, z, recess), out = -c.back;
    if (part == QLatin1String("driver")) {
        mesh.cylinder(face + out * 8.0f, out, r, 10);
        mesh.cylinder(face + out * 14.0f, out, r * 0.82, 6);
    } else if (part == QLatin1String("grille")) {
        mesh.cylinder(face + out * 22.0f, out, r * 0.24, 10, 16);
    }
}

// The frame an array hangs from.
void flyingFrame(Mesh &mesh, const ArrayShape &s) {
    // The frame: two side rails, cross bars at the front and the back, its pickup bar on top.
    const ArrayShape::Box &f = s.frame;
    const QVector3D across = (f[1] - f[0]).normalized(), down = (f[3] - f[0]).normalized(), back = (f[4] - f[0]).normalized();
    const double w = (f[1] - f[0]).length(), h = (f[3] - f[0]).length(), d = (f[4] - f[0]).length();
    const double bar = std::clamp(h * 0.5, 40.0, 80.0);
    mesh.block(boxAlong(f[0], across, down, back, 0, 40, h - bar, h, 0, d));
    mesh.block(boxAlong(f[0], across, down, back, w - 40, w, h - bar, h, 0, d));
    mesh.block(boxAlong(f[0], across, down, back, 0, w, h - bar, h, 0, 40));
    mesh.block(boxAlong(f[0], across, down, back, 0, w, h - bar, h, d - 40, d));
    mesh.block(boxAlong(f[0], across, down, back, w / 2 - 10, w / 2 + 10, (h - bar) * 0.3, h - bar, d * 0.2, d * 0.8));
}

} // namespace

void DetailGeometry::rebuild() {
    const Tape *tape = nullptr;
    if (m_plan)
        for (const Tape &t : m_plan->tapes())
            if (t.uuid == m_uuid && (m_part == QLatin1String("wall") ? t.isWall() : t.isDetailed()))
                tape = &t;
    const QByteArray key = tape ? (m_part + QString::number(m_revision)).toUtf8() : QByteArray("-");
    if (key == m_builtFor)
        return;
    m_builtFor = key;
    clear();
    if (tape && m_part == QLatin1String("wall")) {
        buildWall(*tape);
        return;
    }
    if (tape && (tape->isSubBlock() || (tape->isLineArray() && SubModel::find(tape->arrayModel)))) {
        buildSubs(*tape);
        return;
    }
    if (tape && tape->isBarrier()) {
        buildBarrier(*tape);
        return;
    }
    if (tape && tape->isProp()) {
        // A prop: its volumes of this part, where its box puts them, smooth.
        const PropShape &shape = Props::shape(tape->propModel);
        // A look of an imported one ("look3"), with its places on its picture; else a part.
        const int look = m_part.startsWith(QLatin1String("look")) ? m_part.mid(4).toInt() : -1;
        const int part = look >= 0 ? -1 : Props::partIndex(m_part);
        const PropShape::Mesh *m = look >= 0 && look < shape.surfaces.size() ? &shape.surfaces[look]
                                 : part >= 0 ? &shape.parts[size_t(part)] : nullptr;
        const bool uv = look >= 0 && m && !shape.looks[look].image.isEmpty();
        Mesh mesh;
        if (m) {
            for (const quint32 i : m->triangles) {
                const QVector3D p = scene(Props::place(*tape, m->points[i]));
                const QVector3D w = Props::placeNormal(*tape, m->normals[i]);
                const QVector3D n(w.x(), w.z(), -w.y());
                const QVector2D t = m->uvs.value(i);
                const float v[8] = {p.x(), p.y(), p.z(), n.x(), n.y(), n.z(), t.x(), t.y()};
                mesh.vertices.append(reinterpret_cast<const char *>(v), uv ? sizeof v : 6 * sizeof(float));
                mesh.lo = QVector3D(std::min(mesh.lo.x(), p.x()), std::min(mesh.lo.y(), p.y()), std::min(mesh.lo.z(), p.z()));
                mesh.hi = QVector3D(std::max(mesh.hi.x(), p.x()), std::max(mesh.hi.y(), p.y()), std::max(mesh.hi.z(), p.z()));
            }
        }
        finish(mesh.vertices, mesh.lo, mesh.hi, uv);
        return;
    }
    const ArrayModel *m = tape ? ArrayModel::find(tape->arrayModel) : nullptr;
    if (!tape || !m) {
        update();
        emit changed();
        return;
    }
    const ArrayShape s = LineArray::shape(*tape);
    Mesh mesh;
    // A cabinet is a wedge: as tall as it is at its front, its back narrowed so
    // the widest angle its rigging allows closes the gap between two at the back.
    const double halfAngle = qDegreesToRadians(std::max(1.0, m->angles.last()) / 2);
    const double taper = std::min(m->height * 0.3, m->depth * std::tan(halfAngle));
    for (const ArrayShape::Box &b : s.cabinets) {
        const Cabinet c(b);
        const QVector3D across = c.across, down = c.down, back = c.back;
        const double w = c.w, h = c.h, d = c.d;
        if (m_part == QLatin1String("body")) {
            // Its body: behind its recessed front, inside the rigging down its sides, narrowed at the back.
            const QVector3D in = across * 25.0f, set = back * float(recess), t = down * float(taper);
            const ArrayShape::Box body{b[0] + in + set, b[1] - in + set, b[2] - in + set, b[3] + in + set,
                                       b[4] + in + t, b[5] - in + t, b[6] - in - t, b[7] + in - t};
            mesh.block(body);
            // The walls of its horn, flaring to the middle of its front.
            for (double x : {w / 2 - w * 0.07, w / 2 + w * 0.07 - 6})
                mesh.block(c.box(x, x + 6, 14, h - 14, 16, recess));
        }
        front(mesh, m_part, c, 50, 14);
        // Its low drivers either side of its horn, as big as its height lets them be.
        const double r = std::min(h * 0.4, w * 0.15);
        for (double x : {w * 0.24, w * 0.76})
            driver(mesh, m_part, c, x, h / 2, r);
        if (m_part == QLatin1String("driver")) {
            // The horn's throat, a dark slot down its middle.
            mesh.block(c.box(w / 2 - w * 0.07 + 6, w / 2 + w * 0.07 - 6, 14, h - 14, recess - 4, recess + 2));
        } else if (m_part == QLatin1String("metal")) {
            // The rigging down each side: a plate at the front, a link at the back.
            for (double x : {0.0, w - 25}) {
                mesh.block(c.box(x, x + 25, 0, h, 10, 90));
                mesh.block(c.box(x, x + 25, taper + 10, h - taper - 10, d - 70, d - 10));
            }
            // At its back, its connector plate and two handles.
            mesh.block(c.box(w / 2 - 70, w / 2 + 70, h / 2 - 40, h / 2 + 40, d - 2, d + 5));
            for (double x : {w * 0.25, w * 0.75})
                mesh.block(c.box(x - 45, x + 45, h / 2 - 10, h / 2 + 10, d, d + 28));
        }
    }
    if (m_part == QLatin1String("metal"))
        flyingFrame(mesh, s);
    finish(mesh.vertices, mesh.lo, mesh.hi);
}

void DetailGeometry::finish(const QByteArray &vertices, const QVector3D &lo, const QVector3D &hi, bool uv) {
    if (!vertices.isEmpty()) {
        setStride((uv ? 8 : 6) * sizeof(float));
        setPrimitiveType(PrimitiveType::Triangles);
        addAttribute(Attribute::PositionSemantic, 0, Attribute::F32Type);
        addAttribute(Attribute::NormalSemantic, 3 * sizeof(float), Attribute::F32Type);
        if (uv)
            addAttribute(Attribute::TexCoord0Semantic, 6 * sizeof(float), Attribute::F32Type);
        setVertexData(vertices);
        setBounds(lo, hi);
    }
    update();
    emit changed();
}

void DetailGeometry::buildWall(const Tape &tape) {
    const WallSpan w = m_plan->wallSpan(tape);
    // The pieces in line with it, end to end: a door's sides and lintel, a wall laid in pieces.
    QList<WallSpan> before, after; // against its start, against its end
    for (const Tape &o : m_plan->tapes()) {
        if (&o == &tape || !o.isWall() || !o.onPlan() || !m_plan->isVisible(o) || !o.points.isEmpty())
            continue;
        const WallSpan v = m_plan->wallSpan(o);
        if (v.plane != w.plane || v.z1 <= w.z0 || v.z0 >= w.z1)
            continue;
        if (std::abs(v.u1 - w.u0) < 5)
            before << v;
        else if (std::abs(v.u0 - w.u1) < 5)
            after << v;
    }
    // Up to the next piece when it is a hair away: one wall, not a slit.
    const double u0 = w.u0;
    double u1 = w.u1;
    for (const WallSpan &v : std::as_const(after))
        u1 = v.u0;
    // Each end's heights: its own, and where the pieces against it start and stop.
    auto heights = [&](const QList<WallSpan> &against) {
        QList<double> z{w.z0, w.z1};
        for (const WallSpan &v : against)
            for (const double h : {v.z0, v.z1})
                if (h > w.z0 + 0.5 && h < w.z1 - 0.5)
                    z << h;
        std::sort(z.begin(), z.end());
        z.erase(std::unique(z.begin(), z.end(), [](double a, double b) { return std::abs(a - b) < 0.5; }), z.end());
        return z;
    };
    const QList<double> zStart = heights(before), zEnd = heights(after);
    auto at = [&](double u, double n, double z) {
        const QPointF p = w.along * u + w.across * n;
        return scene(QVector3D(float(p.x()), float(p.y()), float(z)));
    };
    const QVector3D inside = at((u0 + u1) / 2, (w.n0 + w.n1) / 2, (w.z0 + w.z1) / 2);
    Mesh mesh;
    // Its two faces: round its outline through every corner on its ends, in a fan from its middle.
    for (const double n : {w.n0, w.n1}) {
        QList<QVector3D> ring;
        for (const double z : zEnd)
            ring << at(u1, n, z);
        for (qsizetype i = zStart.size() - 1; i >= 0; --i)
            ring << at(u0, n, zStart[i]);
        const QVector3D middle = at((u0 + u1) / 2, n, (w.z0 + w.z1) / 2);
        for (qsizetype i = 0; i < ring.size(); ++i)
            mesh.triOut(middle, ring[i], ring[(i + 1) % ring.size()], inside);
    }
    // Its top, and its underside off the floor (a lintel's).
    mesh.triOut(at(u0, w.n0, w.z1), at(u1, w.n0, w.z1), at(u1, w.n1, w.z1), inside);
    mesh.triOut(at(u0, w.n0, w.z1), at(u1, w.n1, w.z1), at(u0, w.n1, w.z1), inside);
    if (w.z0 > 1) {
        mesh.triOut(at(u0, w.n0, w.z0), at(u1, w.n0, w.z0), at(u1, w.n1, w.z0), inside);
        mesh.triOut(at(u0, w.n0, w.z0), at(u1, w.n1, w.z0), at(u0, w.n1, w.z0), inside);
    }
    // Its ends, in the bands no piece stands against: a door's jamb, the wall's end.
    for (const auto &[u, zs, against] : {std::tuple(u0, zStart, before), std::tuple(u1, zEnd, after)})
        for (qsizetype i = 0; i + 1 < zs.size(); ++i) {
            const double mid = (zs[i] + zs[i + 1]) / 2;
            if (std::any_of(against.cbegin(), against.cend(), [&](const WallSpan &v) { return v.z0 < mid && v.z1 > mid; }))
                continue;
            mesh.triOut(at(u, w.n0, zs[i]), at(u, w.n1, zs[i]), at(u, w.n1, zs[i + 1]), inside);
            mesh.triOut(at(u, w.n0, zs[i]), at(u, w.n1, zs[i + 1]), at(u, w.n0, zs[i + 1]), inside);
        }
    finish(mesh.vertices, mesh.lo, mesh.hi);
}

void DetailGeometry::buildSubs(const Tape &tape) {
    // On the floor, or flown under their frame.
    const bool flown = tape.isLineArray();
    const SubModel *m = SubModel::find(flown ? tape.arrayModel : tape.subModel);
    Mesh mesh;
    QList<ArrayShape::Box> boxes;
    if (flown) {
        const ArrayShape s = LineArray::shape(tape);
        boxes = s.cabinets;
        if (m_part == QLatin1String("metal"))
            flyingFrame(mesh, s);
    } else {
        for (const SubShape::Cabinet &cab : Subwoofer::shape(tape).cabinets)
            boxes << cab.box;
    }
    for (const ArrayShape::Box &box : std::as_const(boxes)) {
        const Cabinet c(box);
        const double w = c.w, h = c.h, d = c.d;
        if (m_part == QLatin1String("body")) {
            // Its body behind its recessed front, a hair apart from the ones round it.
            mesh.block(c.box(3, w - 3, 3, h - 3, recess, d - 2));
        }
        front(mesh, m_part, c, 32, 32);
        // Its drivers side by side, as big as they are, or as the cabinet lets them be.
        const int n = m ? std::max(1, m->drivers) : 1;
        const double r = std::min({(m ? m->inches : 18) * 25.4 / 2 * 0.96, (h - 70) / 2, (w - 70) / n / 2 - 10});
        for (int i = 0; i < n; ++i)
            driver(mesh, m_part, c, w * (i + 0.5) / n, h / 2, r);
        if (m && m->cardioid) {
            // Its rear driver behind a grille of its own, at its back.
            if (m_part == QLatin1String("driver"))
                mesh.block(c.box(w * 0.3, w * 0.7, 45, h - 45, d - 3, d + 1));
            else if (m_part == QLatin1String("grille"))
                for (double z = 50; z + 9 <= h - 50; z += 18)
                    mesh.block(c.box(w * 0.3 + 4, w * 0.7 - 4, z, z + 9, d + 1, d + 6));
            else if (m_part == QLatin1String("plate"))
                mesh.block(c.box(w * 0.3 + 4, w * 0.7 - 4, 50, h - 50, d + 1, d + 6));
        }
        if (m_part == QLatin1String("metal")) {
            // A handle in each side, two runners under it, its connector plate
            // at its back and its maker's badge on its front.
            for (double x : {0.0, w - 3}) {
                const double out = x == 0 ? -12 : 12;
                mesh.block(c.box(std::min(x, x + out), std::max(x + 3, x + 3 + out), h * 0.3, h * 0.3 + 30, d * 0.3, d * 0.7));
            }
            for (double x : {w * 0.12, w * 0.88 - 60})
                mesh.block(c.box(x, x + 60, h - 3, h, 40, d - 40));
            if (!(m && m->cardioid))
                mesh.block(c.box(w / 2 - 80, w / 2 + 80, h / 2 - 45, h / 2 + 45, d - 2, d + 5));
            mesh.block(c.box(w - 32 - 140, w - 32 - 20, h - 26, h - 10, 8, 12));
        }
    }
    finish(mesh.vertices, mesh.lo, mesh.hi);
}

void DetailGeometry::buildBarrier(const Tape &tape) {
    const Barrier::Layout l = Barrier::layout(tape);
    Mesh mesh;
    const double D = l.depth, H = l.tall, L = l.length;
    if (D < 50 || H < 50 || L < 50) {
        finish({}, {}, {});
        return;
    }
    const QVector3D along(l.along.x(), l.along.y(), 0), toStage(-l.audience.x(), -l.audience.y(), 0), up(0, 0, 1);
    // Its audience edge's middle, on its floor: x along it, s toward the stage, z up.
    const QVector3D edge = QVector3D(l.middle.x(), l.middle.y(), l.base) - toStage * float(D / 2);
    auto at = [&](double x, double s, double z) { return edge + along * float(x) + toStage * float(s) + up * float(z); };
    auto box = [&](double x0, double x1, double s0, double s1, double z0, double z1) {
        mesh.block({at(x0, s0, z1), at(x1, s0, z1), at(x1, s0, z0), at(x0, s0, z0), at(x0, s1, z1), at(x1, s1, z1), at(x1, s1, z0), at(x0, s1, z0)});
    };
    // A bar from (s, z) to (s, z), `thick` across, from x0 to x1 along.
    auto beam = [&](double x0, double x1, double sa, double za, double sb, double zb, double thick) {
        const double len = std::hypot(sb - sa, zb - za);
        const double ns = -(zb - za) / len * thick / 2, nz = (sb - sa) / len * thick / 2;
        mesh.block({at(x0, sa + ns, za + nz), at(x0, sb + ns, zb + nz), at(x0, sb - ns, zb - nz), at(x0, sa - ns, za - nz),
                    at(x1, sa + ns, za + nz), at(x1, sb + ns, zb + nz), at(x1, sb - ns, zb - nz), at(x1, sa - ns, za - nz)});
    };
    const double panel = std::clamp(D * 0.5, 150.0, D - 100), rail = std::min(70.0, H * 0.1);
    const double step = L / l.sections;
    if (m_part == QLatin1String("metal")) {
        // The foot plate under the crowd, the top rail, the security step behind.
        box(-L / 2, L / 2, 0, panel, 0, 8);
        box(-L / 2, L / 2, panel - 15, panel + 45, H - rail, H);
        if (H > 700 && D - panel > 300)
            box(-L / 2, L / 2, panel + (D - panel) * 0.25, panel + (D - panel) * 0.7, 360, 390);
    } else if (m_part == QLatin1String("grille")) {
        // Each section's panel, a gap at the joints.
        for (int i = 0; i < l.sections; ++i)
            box(-L / 2 + i * step + 20, -L / 2 + (i + 1) * step - 20, panel, panel + 22, 110, H - rail);
    } else if (m_part == QLatin1String("body")) {
        // At each joint: a post, a brace down to its back, a bar along its floor.
        for (int i = 0; i <= l.sections; ++i) {
            const double x = std::clamp(-L / 2 + i * step, -L / 2 + 25, L / 2 - 25);
            box(x - 25, x + 25, panel, panel + 50, 0, H - rail);
            beam(x - 20, x + 20, panel + 50, H - rail - 120, D - 20, 20, 45);
            box(x - 25, x + 25, 0, D, 0, 40);
        }
    }
    finish(mesh.vertices, mesh.lo, mesh.hi);
}
