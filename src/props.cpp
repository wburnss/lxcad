// Props: people, musicians and furniture, modelled as a sculptor's mannequin
// or a model set is: limbs turned to a calf's and a forearm's shape, a body
// that narrows at the waist, a head with its jaw, nose, ears and hair; seats
// and tops with rounded edges; drums with their hoops, cymbals with their
// bell. Smooth: each point has its normal. Drawn the same in the 3D view, the
// sketch, the plan (from above) and the MVR scene.
#include "props.h"

#include "glb.h"
#include "modelimport.h"
#include "plan.h"

#include <QCoreApplication>
#include <QDataStream>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QHash>
#include <QImage>
#include <QMutex>
#include <QUuid>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <functional>

namespace {

using Props::Accent;
using Props::Body;
using Props::Dark;
using Props::Metal;
using Props::Skin;

struct Texts {
    Q_DECLARE_TR_FUNCTIONS(Props)
};

// A smooth radius along a limb or a shell: knots (t, r), eased between.
std::function<double(double)> profile(std::initializer_list<std::pair<double, double>> knots) {
    const std::vector<std::pair<double, double>> k(knots);
    return [k](double t) {
        if (t <= k.front().first)
            return k.front().second;
        for (size_t i = 1; i < k.size(); ++i)
            if (t <= k[i].first) {
                const double s = (t - k[i - 1].first) / std::max(1e-9, k[i].first - k[i - 1].first);
                const double e = s * s * (3 - 2 * s);
                return k[i - 1].second + (k[i].second - k[i - 1].second) * e;
            }
        return k.back().second;
    };
}

std::function<double(double)> constant(double r) {
    return [r](double) { return r; };
}

// The outline of points seen from above: their convex hull.
QPainterPath hull(QList<QPointF> p) {
    std::sort(p.begin(), p.end(), [](const QPointF &a, const QPointF &b) { return a.x() < b.x() || (a.x() == b.x() && a.y() < b.y()); });
    const auto cross = [](const QPointF &o, const QPointF &a, const QPointF &b) {
        return (a.x() - o.x()) * (b.y() - o.y()) - (a.y() - o.y()) * (b.x() - o.x());
    };
    QList<QPointF> h;
    for (int pass = 0; pass < 2; ++pass) {
        const qsizetype start = h.size();
        for (qsizetype i = 0; i < p.size(); ++i) {
            const QPointF q = pass == 0 ? p[i] : p[p.size() - 1 - i];
            while (h.size() >= start + 2 && cross(h[h.size() - 2], h.last(), q) <= 0)
                h.removeLast();
            h.append(q);
        }
        h.removeLast();
    }
    QPainterPath path;
    if (h.size() >= 3) {
        path.addPolygon(QPolygonF(h));
        path.closeSubpath();
    }
    return path;
}

// Volumes into a shape, each wound outward, smooth or flat, its outline from above kept.
struct Builder {
    PropShape &s;
    int part = Body;

    PropShape::Mesh &mesh() { return s.parts[size_t(part)]; }
    quint32 vertex(const QVector3D &p, const QVector3D &n) {
        PropShape::Mesh &m = mesh();
        m.points.append(p);
        m.normals.append(n);
        return quint32(m.points.size() - 1);
    }
    // A triangle of three vertices, wound to face the way their normals do.
    void tri(quint32 a, quint32 b, quint32 c) {
        PropShape::Mesh &m = mesh();
        const QVector3D &pa = m.points[a], &pb = m.points[b], &pc = m.points[c];
        const QVector3D face = QVector3D::crossProduct(pb - pa, pc - pa);
        if (face.lengthSquared() < 1e-6f)
            return;
        if (QVector3D::dotProduct(face, m.normals[a] + m.normals[b] + m.normals[c]) < 0)
            std::swap(b, c);
        m.triangles << a << b << c;
    }
    void outline(const QList<QVector3D> &points) {
        QList<QPointF> flat;
        double top = -1e9;
        for (const QVector3D &p : points) {
            flat << QPointF(p.x(), p.y());
            top = std::max(top, double(p.z()));
        }
        const QPainterPath path = hull(flat);
        if (!path.isEmpty())
            s.plan.append({path, top, part});
    }

    // A surface through rings of points, each a closed loop of as many, from
    // one end to the other; their normals from how it bends, the ends shut
    // flat when asked (a ring of one point is a pole).
    void rings(const QList<QList<QVector3D>> &r, bool capStart, bool capEnd, const QVector3D *inside = nullptr) {
        const qsizetype n = r.first().size(), rows = r.size();
        QList<QVector3D> centres;
        for (const QList<QVector3D> &ring : r) {
            QVector3D c;
            for (const QVector3D &p : ring)
                c += p / float(n);
            centres << c;
        }
        QList<quint32> index;
        QList<QVector3D> all;
        for (qsizetype i = 0; i < rows; ++i)
            for (qsizetype j = 0; j < n; ++j) {
                const QVector3D &p = r[i][j];
                const QVector3D du = r[i][(j + 1) % n] - r[i][(j + n - 1) % n];
                const QVector3D dv = r[std::min(rows - 1, i + 1)][j] - r[std::max<qsizetype>(0, i - 1)][j];
                QVector3D normal = QVector3D::crossProduct(du, dv);
                // Out from its middle (a closed volume's), else from its ring's.
                QVector3D out = inside ? p - *inside : p - centres[i];
                if (out.lengthSquared() < 1e-4f) // a pole: out along the axis
                    out = p - centres[i == 0 ? 1 : i - 1];
                if (normal.lengthSquared() < 1e-8f)
                    normal = out;
                normal.normalize();
                if (QVector3D::dotProduct(normal, out) < 0)
                    normal = -normal;
                index << vertex(p, normal);
                all << p;
            }
        for (qsizetype i = 0; i + 1 < rows; ++i)
            for (qsizetype j = 0; j < n; ++j) {
                const quint32 a = index[i * n + j], b = index[i * n + (j + 1) % n];
                const quint32 c = index[(i + 1) * n + (j + 1) % n], d = index[(i + 1) * n + j];
                tri(a, b, c);
                tri(a, c, d);
            }
        for (const auto &[at, next, cap] : {std::tuple{qsizetype(0), qsizetype(1), capStart}, std::tuple{rows - 1, rows - 2, capEnd}}) {
            if (!cap || rows < 2)
                continue;
            const QVector3D normal = (centres[at] - centres[next]).normalized();
            const quint32 middle = vertex(centres[at], normal);
            QList<quint32> rim;
            for (const QVector3D &p : r[at])
                rim << vertex(p, normal);
            for (qsizetype j = 0; j < n; ++j)
                tri(middle, rim[j], rim[(j + 1) % n]);
        }
        outline(all);
    }

    // Turned along a→b: its section an ellipse, rx across (toward `across`)
    // and ry the other way, each as wide as its profile at that point.
    void lathe(const QVector3D &a, const QVector3D &b, const std::function<double(double)> &rx, const std::function<double(double)> &ry,
               bool caps = true, int steps = 10, int sides = 18, QVector3D across = QVector3D(1, 0, 0)) {
        const QVector3D axis = b - a;
        if (axis.lengthSquared() < 1e-6f)
            return;
        const QVector3D d = axis.normalized();
        QVector3D u = across - d * QVector3D::dotProduct(across, d);
        if (u.lengthSquared() < 1e-6f)
            u = QVector3D::crossProduct(d, std::abs(d.z()) < 0.9f ? QVector3D(0, 0, 1) : QVector3D(0, 1, 0));
        u.normalize();
        const QVector3D v = QVector3D::crossProduct(d, u);
        QList<QList<QVector3D>> r;
        for (int i = 0; i <= steps; ++i) {
            const double t = double(i) / steps;
            const QVector3D c = a + axis * float(t);
            QList<QVector3D> ring;
            for (int j = 0; j < sides; ++j) {
                const double k = 2 * M_PI * j / sides;
                ring << c + u * float(std::cos(k) * rx(t)) + v * float(std::sin(k) * ry(t));
            }
            r << ring;
        }
        rings(r, caps, caps);
    }
    void lathe(const QVector3D &a, const QVector3D &b, const std::function<double(double)> &radius, bool caps = true, int steps = 10, int sides = 18) {
        lathe(a, b, radius, radius, caps, steps, sides);
    }
    // A ball stretched along three half-axes; from latitude `from` up when
    // only its top is wanted (hair), shut there.
    void ellipsoid(const QVector3D &c, const QVector3D &ex, const QVector3D &ey, const QVector3D &ez, int lats = 10, int sides = 18,
                   double from = -M_PI / 2, double to = M_PI / 2) {
        QList<QList<QVector3D>> r;
        for (int i = 0; i <= lats; ++i) {
            const double lat = from + (to - from) * i / lats;
            QList<QVector3D> ring;
            for (int j = 0; j < sides; ++j) {
                const double lon = 2 * M_PI * j / sides;
                ring << c + ez * float(std::sin(lat)) + (ex * float(std::cos(lon)) + ey * float(std::sin(lon))) * float(std::cos(lat));
            }
            r << ring;
        }
        rings(r, from > -M_PI / 2 + 1e-3, to < M_PI / 2 - 1e-3, &c);
    }
    void ball(const QVector3D &c, double rx, double ry, double rz, int lats = 10, int sides = 18) {
        ellipsoid(c, QVector3D(float(rx), 0, 0), QVector3D(0, float(ry), 0), QVector3D(0, 0, float(rz)), lats, sides);
    }
    void ball(const QVector3D &c, double r) { ball(c, r, r, r, 8, 14); }
    // A block with rounded edges and corners (a superellipsoid: `e` 1 a
    // ball, near 0 a box), along three half-axes, which may lean.
    void rounded(const QVector3D &c, const QVector3D &ex, const QVector3D &ey, const QVector3D &ez, double e = 0.25) {
        const auto f = [e](double x) { return std::copysign(std::pow(std::abs(x), e), x); };
        QList<QList<QVector3D>> r;
        const int lats = 14, sides = 28;
        for (int i = 0; i <= lats; ++i) {
            const double lat = -M_PI / 2 + M_PI * i / lats;
            QList<QVector3D> ring;
            for (int j = 0; j < sides; ++j) {
                const double lon = 2 * M_PI * j / sides + M_PI / sides;
                ring << c + ex * float(f(std::cos(lat)) * f(std::cos(lon))) + ey * float(f(std::cos(lat)) * f(std::sin(lon))) + ez * float(f(std::sin(lat)));
            }
            r << ring;
        }
        rings(r, false, false, &c);
    }
    void rounded(const QVector3D &lo, const QVector3D &hi, double e = 0.25) {
        const QVector3D h = (hi - lo) / 2;
        rounded((lo + hi) / 2, QVector3D(h.x(), 0, 0), QVector3D(0, h.y(), 0), QVector3D(0, 0, h.z()), e);
    }
    // Eight corners, the four of its underside then the four over them: flat faces.
    void hexahedron(const std::array<QVector3D, 8> &k) {
        QVector3D inside;
        for (const QVector3D &p : k)
            inside += p / 8;
        const auto face = [&](int a, int b, int c, int d) {
            QVector3D n = QVector3D::crossProduct(k[b] - k[a], k[c] - k[a]).normalized();
            if (QVector3D::dotProduct(n, k[a] - inside) < 0)
                n = -n;
            const quint32 i = vertex(k[a], n), j = vertex(k[b], n), l = vertex(k[c], n), m = vertex(k[d], n);
            tri(i, j, l);
            tri(i, l, m);
        };
        face(0, 1, 2, 3);
        face(4, 5, 6, 7);
        for (int i = 0; i < 4; ++i)
            face(i, (i + 1) % 4, (i + 1) % 4 + 4, i + 4);
        outline({k.begin(), k.end()});
    }
    void block(const QVector3D &lo, const QVector3D &hi) {
        hexahedron({QVector3D(lo.x(), lo.y(), lo.z()), QVector3D(hi.x(), lo.y(), lo.z()), QVector3D(hi.x(), hi.y(), lo.z()), QVector3D(lo.x(), hi.y(), lo.z()),
                    QVector3D(lo.x(), lo.y(), hi.z()), QVector3D(hi.x(), lo.y(), hi.z()), QVector3D(hi.x(), hi.y(), hi.z()), QVector3D(lo.x(), hi.y(), hi.z())});
    }
    // A thin rod (a stand's tube, a stick).
    void rod(const QVector3D &a, const QVector3D &b, double r) { lathe(a, b, constant(r), true, 1, 10); }
    // Three feet spread round a stand's foot, up to its tube.
    void tripod(const QVector3D &foot, double spread, double height, double r = 9, double turn = M_PI / 2) {
        for (int i = 0; i < 3; ++i) {
            const double t = turn + 2 * M_PI * i / 3;
            rod(foot + QVector3D(float(std::cos(t) * spread), float(std::sin(t) * spread), 0), foot + QVector3D(0, 0, float(height)), r);
        }
    }
};

// Someone, facing -Y (their right at -X), standing or seated, their hands
// where they are given (else down their sides): the arms bent to reach them.
struct Figure {
    bool seated = false;
    QVector3D right{-225, 25, 835}, left{225, 25, 835};
};

// The elbow of an arm from the shoulder `s` to the wrist `w`, bent out and down.
QVector3D elbow(const QVector3D &s, QVector3D w, double side, double upper = 285, double fore = 255) {
    QVector3D sw = w - s;
    double dist = sw.length();
    if (dist > upper + fore - 1) {
        w = s + sw.normalized() * float(upper + fore - 1);
        sw = w - s;
        dist = sw.length();
    }
    const QVector3D d = sw / float(dist);
    QVector3D pole = QVector3D(float(side), 0.35f, -0.55f);
    pole = (pole - d * QVector3D::dotProduct(pole, d)).normalized();
    const double cosA = std::clamp((upper * upper + dist * dist - fore * fore) / (2 * upper * dist), -1.0, 1.0);
    return s + d * float(upper * cosA) + pole * float(upper * std::sqrt(1 - cosA * cosA));
}

void figure(Builder &b, const Figure &f) {
    const float hip = f.seated ? 530.0f : 925.0f;
    const float y = f.seated ? 60.0f : 10.0f;
    // Legs: thighs and shins turned to their shape, knees, shoes.
    for (const float side : {-1.0f, 1.0f}) {
        const QVector3D h(side * 92, y, hip);
        const QVector3D knee = f.seated ? QVector3D(side * 100, -390, 520) : QVector3D(side * 96, y + 5, 505);
        const QVector3D ankle = f.seated ? QVector3D(side * 104, -420, 95) : QVector3D(side * 100, y + 15, 95);
        b.part = Body;
        b.lathe(knee, h, profile({{0, 50}, {0.35, 60}, {0.8, 76}, {1, 80}}), profile({{0, 52}, {0.35, 64}, {0.8, 80}, {1, 84}}));
        b.ball(knee, 52, 54, 52, 8, 14);
        b.lathe(ankle, knee, profile({{0, 37}, {0.2, 40}, {0.62, 55}, {1, 49}}), profile({{0, 40}, {0.2, 44}, {0.62, 60}, {1, 52}}));
        b.part = Dark;
        b.rounded(QVector3D(ankle.x(), ankle.y() - 55, 45), QVector3D(52, 0, 0), QVector3D(0, 128, 0), QVector3D(0, 0, 45), 0.45);
    }
    // The pelvis and the body: narrow at the waist, broad at the chest.
    b.part = Body;
    b.rounded(QVector3D(0, y, hip + 15), QVector3D(158, 0, 0), QVector3D(0, 100, 0), QVector3D(0, 0, 95), 0.7);
    b.lathe(QVector3D(0, y, hip + 40), QVector3D(0, y + 5, hip + 520),
            profile({{0, 148}, {0.2, 136}, {0.55, 160}, {0.82, 178}, {0.95, 165}, {1, 110}}),
            profile({{0, 98}, {0.2, 90}, {0.55, 108}, {0.82, 104}, {0.95, 84}, {1, 58}}), true, 14, 22);
    // Arms: shoulders, upper arms, elbows, forearms, hands.
    const float shoulderZ = hip + 462;
    for (const auto &[side, hand] : {std::pair{-1.0f, f.right}, std::pair{1.0f, f.left}}) {
        const QVector3D s(side * 178, y + 5, shoulderZ);
        const QVector3D w = hand - (hand - s).normalized() * 50;
        const QVector3D e = elbow(s, w, side);
        b.part = Body;
        b.ball(s, 62);
        b.lathe(s, e, profile({{0, 54}, {0.35, 51}, {1, 40}}));
        b.ball(e, 41);
        b.lathe(e, w, profile({{0, 40}, {0.3, 44}, {1, 29}}));
        // The hand along the forearm, flat across it.
        b.part = Skin;
        const QVector3D along = (w - e).normalized();
        QVector3D flat = QVector3D::crossProduct(along, QVector3D(0, 0, 1));
        if (flat.lengthSquared() < 1e-4f)
            flat = QVector3D(1, 0, 0);
        flat.normalize();
        const QVector3D thick = QVector3D::crossProduct(along, flat).normalized();
        b.lathe(w - along * 10, w + along * 12, constant(27), true, 1, 12);
        b.ellipsoid(w + along * 62, flat * 40, thick * 21, along * 58, 8, 14);
    }
    // Neck and head: jaw, nose, ears; the hair over its top and back.
    b.part = Skin;
    b.lathe(QVector3D(0, y + 10, hip + 500), QVector3D(0, y + 16, hip + 612), profile({{0, 50}, {1, 44}}));
    const QVector3D head(0, y + 4, hip + 715);
    b.ball(head, 76, 94, 110, 12, 20);
    b.ball(head + QVector3D(0, -26, -52), 61, 62, 60, 8, 16);
    b.ellipsoid(head + QVector3D(0, -90, -8), QVector3D(13, 0, 0), QVector3D(0, 16, 0), QVector3D(0, -6, 26), 6, 10);
    for (const float side : {-1.0f, 1.0f})
        b.ball(head + QVector3D(side * 74, 8, -6), 12, 22, 30, 6, 10);
    b.part = Dark;
    b.ellipsoid(head + QVector3D(0, 12, 10), QVector3D(81, 0, 0), QVector3D(0, 99, 0), QVector3D(0, 0, 108), 8, 20, -0.2, M_PI / 2);
    b.part = Body;
}

// A chair: its seat and back rounded, its legs and back posts.
void chair(Builder &b, float y, int seatPart, int legPart) {
    const float seat = 465;
    b.part = seatPart;
    b.rounded(QVector3D(0, y, seat - 18), QVector3D(228, 0, 0), QVector3D(0, 225, 0), QVector3D(0, 0, 18), 0.22);
    b.rounded(QVector3D(0, y + 236, seat + 300), QVector3D(222, 0, 0), QVector3D(0, 15, -2), QVector3D(0, 22, 125), 0.25);
    b.part = legPart;
    for (const float sx : {-1.0f, 1.0f}) {
        for (const float sy : {-1.0f, 1.0f})
            b.lathe(QVector3D(sx * 200, y + sy * 200, 0), QVector3D(sx * 196, y + sy * 196, seat - 36), profile({{0, 13}, {1, 16}}), true, 1, 12);
        b.lathe(QVector3D(sx * 196, y + 210, seat - 36), QVector3D(sx * 200, y + 252, seat + 420), constant(14), true, 1, 12);
    }
}

// A drum: its shell, a hoop round each end.
void drum(Builder &b, const QVector3D &bottom, const QVector3D &top, double r) {
    b.part = Accent;
    b.lathe(bottom, top, constant(r), true, 1, 28);
    b.part = Metal;
    const QVector3D d = (top - bottom).normalized();
    for (const QVector3D &end : {bottom, top})
        b.lathe(end - d * 6, end + d * 10, constant(r + 7), true, 1, 28);
}

// A cymbal on its stand: the tube, three feet, the disc with its bell.
void cymbal(Builder &b, const QVector3D &foot, double height, double radius) {
    b.part = Dark;
    b.tripod(foot, 280, 320);
    b.part = Metal;
    b.rod(foot + QVector3D(0, 0, 320), foot + QVector3D(0, 0, float(height)), 11);
    b.lathe(foot + QVector3D(0, 0, float(height)), foot + QVector3D(0, 0, float(height + 30)),
            profile({{0, radius}, {0.55, radius * 0.33}, {0.7, radius * 0.22}, {1, 0}}), true, 6, 32);
}

void build(const QString &id, Builder &b) {
    if (id == QLatin1String("person")) {
        figure(b, {});
    } else if (id == QLatin1String("person-seated")) {
        figure(b, {true, QVector3D(-150, -240, 620), QVector3D(150, -240, 620)});
        chair(b, 40, Accent, Dark);
    } else if (id == QLatin1String("person-mic")) {
        figure(b, {false, QVector3D(-55, -165, 1480), QVector3D(225, 25, 835)});
        b.part = Dark;
        b.lathe(QVector3D(-58, -168, 1430), QVector3D(-40, -132, 1580), profile({{0, 15}, {1, 21}}), true, 4, 14);
        b.part = Metal;
        b.ball(QVector3D(-37, -126, 1600), 27);
    } else if (id == QLatin1String("singer")) {
        figure(b, {false, QVector3D(-40, -300, 1450), QVector3D(225, 25, 835)});
        b.part = Dark;
        b.lathe(QVector3D(0, -430, 0), QVector3D(0, -430, 24), profile({{0, 140}, {1, 128}}), true, 2, 32);
        b.part = Metal;
        b.rod(QVector3D(0, -430, 24), QVector3D(0, -430, 1330), 12);
        b.rod(QVector3D(0, -430, 1330), QVector3D(0, -300, 1470), 9);
        b.part = Dark;
        b.lathe(QVector3D(0, -305, 1455), QVector3D(0, -255, 1515), profile({{0, 15}, {1, 21}}), true, 4, 14);
        b.part = Metal;
        b.ball(QVector3D(0, -249, 1527), 27);
    } else if (id == QLatin1String("guitarist")) {
        // The guitar across the body, its neck up to the left hand.
        const QVector3D body(-20, -150, 1030), neck = QVector3D(1, 0, 0.45f).normalized(), across = QVector3D(-0.45f, 0, 1).normalized();
        const QVector3D thick(0, 48, 0);
        figure(b, {false, body + QVector3D(-30, -70, 10), body + neck * 470 + QVector3D(0, -40, -20)});
        b.part = Accent;
        b.ellipsoid(body - neck * 70, neck * 150, thick, across * 168, 10, 20);
        b.ellipsoid(body + neck * 95, neck * 112, thick * 0.96f, across * 128, 10, 20);
        b.part = Dark;
        b.ellipsoid(body + QVector3D(0, -48, 0) + neck * 40, neck * 42, QVector3D(0, 3, 0), across * 42, 4, 16);
        b.lathe(body + neck * 190, body + neck * 620, profile({{0, 26}, {1, 21}}), profile({{0, 16}, {1, 14}}), true, 4, 12, across);
        b.rounded(body + neck * 690, neck * 70, QVector3D(0, 14, 0), across * 40, 0.4);
    } else if (id == QLatin1String("keyboardist")) {
        figure(b, {false, QVector3D(-230, -590, 1020), QVector3D(230, -590, 1020)});
        // The X stand, the keyboard, its white keys and the black ones over them.
        b.part = Metal;
        for (const float x : {-450.0f, 450.0f}) {
            b.rod(QVector3D(x, -650, 0), QVector3D(x, -340, 900), 14);
            b.rod(QVector3D(x, -340, 0), QVector3D(x, -650, 900), 14);
        }
        b.part = Dark;
        b.rounded(QVector3D(0, -495, 945), QVector3D(610, 0, 0), QVector3D(0, 168, 0), QVector3D(0, 0, 46), 0.25);
        b.part = Accent;
        b.block(QVector3D(-560, -655, 985), QVector3D(560, -535, 1000));
        b.part = Dark;
        const double white = 1120.0 / 52;
        for (int k = 0; k < 51; ++k) {
            const int note = k % 7; // C D E F G A B: a black key after C, D, F, G, A
            if (note == 2 || note == 6)
                continue;
            const double x = -560 + (k + 1) * white;
            b.block(QVector3D(float(x - 6), -640, 1000), QVector3D(float(x + 6), -585, 1010));
        }
    } else if (id == QLatin1String("drummer")) {
        figure(b, {true, QVector3D(-110, -420, 790), QVector3D(170, -420, 790)});
        // Sticks in the hands, down to the snare.
        b.part = Skin;
        b.rod(QVector3D(-110, -400, 800), QVector3D(90, -470, 750), 7);
        b.rod(QVector3D(170, -400, 800), QVector3D(240, -520, 745), 7);
        // The throne.
        b.part = Dark;
        b.tripod(QVector3D(0, 60, 0), 230, 200, 12, M_PI / 6);
        b.rod(QVector3D(0, 60, 0), QVector3D(0, 60, 440), 22);
        b.part = Accent;
        b.lathe(QVector3D(0, 60, 440), QVector3D(0, 60, 488), profile({{0, 165}, {0.6, 172}, {1, 150}}), true, 4, 28);
        // Kick, snare, toms, floor tom.
        drum(b, QVector3D(0, -1110, 280), QVector3D(0, -700, 280), 270);
        b.part = Metal;
        b.tripod(QVector3D(230, -440, 0), 240, 300);
        b.rod(QVector3D(230, -440, 300), QVector3D(230, -440, 600), 11);
        drum(b, QVector3D(230, -440, 600), QVector3D(230, -440, 740), 175);
        b.part = Metal;
        b.rod(QVector3D(0, -900, 550), QVector3D(0, -880, 660), 14);
        drum(b, QVector3D(-170, -860, 650), QVector3D(-170, -860, 870), 150);
        drum(b, QVector3D(170, -860, 660), QVector3D(170, -860, 850), 130);
        drum(b, QVector3D(-480, -390, 170), QVector3D(-480, -390, 560), 200);
        b.part = Metal;
        for (int i = 0; i < 3; ++i) {
            const double t = 2 * M_PI * i / 3;
            const QVector3D leg(float(-480 + std::cos(t) * 215), float(-390 + std::sin(t) * 215), 0);
            b.rod(leg, leg + QVector3D(0, 0, 420), 10);
        }
        // Hi-hat, crashes and ride.
        b.part = Dark;
        b.tripod(QVector3D(560, -440, 0), 260, 300);
        b.part = Metal;
        b.rod(QVector3D(560, -440, 300), QVector3D(560, -440, 950), 11);
        for (const float z : {900.0f, 924.0f})
            b.lathe(QVector3D(560, -440, z), QVector3D(560, -440, z + 18), profile({{0, 180}, {0.6, 60}, {1, 0}}), true, 4, 32);
        cymbal(b, QVector3D(480, -1010, 0), 1320, 230);
        cymbal(b, QVector3D(-520, -1010, 0), 1380, 230);
        cymbal(b, QVector3D(-770, -650, 0), 1180, 265);
    } else if (id == QLatin1String("chair")) {
        chair(b, 0, Body, Dark);
    } else if (id == QLatin1String("armchair")) {
        b.part = Dark;
        b.rounded(QVector3D(-380, -330, 0), QVector3D(380, 330, 90), 0.3);
        b.part = Body;
        b.rounded(QVector3D(-410, -360, 80), QVector3D(410, 360, 400), 0.3);
        b.part = Accent;
        b.rounded(QVector3D(-300, -350, 380), QVector3D(300, 190, 470), 0.35);
        b.part = Body;
        b.rounded(QVector3D(0, 280, 640), QVector3D(410, 0, 0), QVector3D(0, 80, 0), QVector3D(0, 30, 250), 0.3);
        for (const float x : {-355.0f, 355.0f})
            b.rounded(QVector3D(x, -80, 520), QVector3D(58, 0, 0), QVector3D(0, 280, 0), QVector3D(0, 0, 125), 0.35);
    } else if (id == QLatin1String("stool")) {
        b.part = Body;
        b.lathe(QVector3D(0, 0, 715), QVector3D(0, 0, 770), profile({{0, 175}, {0.5, 192}, {1, 175}}), true, 4, 32);
        b.part = Dark;
        for (int i = 0; i < 4; ++i) {
            const double t = M_PI / 4 + M_PI / 2 * i;
            b.lathe(QVector3D(float(std::cos(t) * 235), float(std::sin(t) * 235), 0), QVector3D(float(std::cos(t) * 135), float(std::sin(t) * 135), 718),
                    profile({{0, 12}, {1, 15}}), true, 1, 12);
        }
        b.part = Metal;
        for (int i = 0; i < 4; ++i) {
            const double t0 = M_PI / 4 + M_PI / 2 * i, t1 = t0 + M_PI / 2;
            b.rod(QVector3D(float(std::cos(t0) * 196), float(std::sin(t0) * 196), 300), QVector3D(float(std::cos(t1) * 196), float(std::sin(t1) * 196), 300), 9);
        }
    } else if (id == QLatin1String("table")) {
        b.part = Body;
        b.rounded(QVector3D(0, 0, 726), QVector3D(800, 0, 0), QVector3D(0, 400, 0), QVector3D(0, 0, 16), 0.15);
        b.block(QVector3D(-720, -330, 650), QVector3D(720, -312, 710));
        b.block(QVector3D(-720, 312, 650), QVector3D(720, 330, 710));
        for (const float x : {-735.0f, 735.0f})
            for (const float y : {-335.0f, 335.0f})
                b.lathe(QVector3D(x, y, 0), QVector3D(x, y, 712), profile({{0, 18}, {1, 27}}), true, 2, 14);
    } else if (id == QLatin1String("round-table")) {
        b.part = Body;
        b.lathe(QVector3D(0, 0, 710), QVector3D(0, 0, 742), profile({{0, 732}, {0.5, 750}, {1, 738}}), true, 4, 48);
        b.part = Dark;
        b.lathe(QVector3D(0, 0, 40), QVector3D(0, 0, 712), constant(45), true, 1, 18);
        b.lathe(QVector3D(0, 0, 0), QVector3D(0, 0, 45), profile({{0, 330}, {0.6, 300}, {1, 70}}), true, 4, 36);
    } else if (id == QLatin1String("high-table")) {
        b.part = Body;
        b.lathe(QVector3D(0, 0, 1078), QVector3D(0, 0, 1105), profile({{0, 292}, {0.5, 302}, {1, 295}}), true, 4, 40);
        b.part = Metal;
        b.lathe(QVector3D(0, 0, 35), QVector3D(0, 0, 1080), constant(36), true, 1, 18);
        b.part = Dark;
        b.lathe(QVector3D(0, 0, 0), QVector3D(0, 0, 38), profile({{0, 260}, {0.6, 240}, {1, 60}}), true, 4, 36);
    } else if (id == QLatin1String("lectern")) {
        b.part = Dark;
        b.rounded(QVector3D(-290, -220, 0), QVector3D(290, 220, 42), 0.25);
        b.part = Body;
        b.rounded(QVector3D(-185, -105, 30), QVector3D(185, 120, 1020), 0.18);
        // Its desk, sloped down toward the one who speaks (+Y), a lip at its foot.
        b.hexahedron({QVector3D(-300, -230, 1010), QVector3D(300, -230, 1010), QVector3D(300, 230, 1010), QVector3D(-300, 230, 1010),
                      QVector3D(-300, -230, 1200), QVector3D(300, -230, 1200), QVector3D(300, 230, 1060), QVector3D(-300, 230, 1060)});
        b.part = Dark;
        b.block(QVector3D(-300, 222, 1055), QVector3D(300, 240, 1085));
        // A gooseneck microphone.
        b.rod(QVector3D(120, -150, 1185), QVector3D(120, -60, 1330), 6);
        b.rod(QVector3D(120, -60, 1330), QVector3D(110, 40, 1400), 6);
        b.lathe(QVector3D(110, 40, 1400), QVector3D(105, 90, 1415), profile({{0, 9}, {1, 12}}), true, 2, 12);
    } else if (id == QLatin1String("music-stand")) {
        b.part = Dark;
        b.tripod(QVector3D(0, 0, 0), 290, 420, 9);
        b.rod(QVector3D(0, 0, 0), QVector3D(0, 0, 1000), 12);
        // Its desk, leaning back from the one who plays (+Y), a lip at its foot.
        b.hexahedron({QVector3D(-250, -50, 960), QVector3D(250, -50, 960), QVector3D(250, -42, 960), QVector3D(-250, -42, 960),
                      QVector3D(-250, -170, 1290), QVector3D(250, -170, 1290), QVector3D(250, -162, 1290), QVector3D(-250, -162, 1290)});
        b.block(QVector3D(-250, -70, 940), QVector3D(250, 10, 962));
    }
}

PropShape make(const QString &id) {
    PropShape s;
    Builder b{s};
    build(id, b);
    // About its middle across and back to front, from its lowest point up.
    QVector3D lo(1e9f, 1e9f, 1e9f), hi(-1e9f, -1e9f, -1e9f);
    for (const PropShape::Mesh &m : s.parts)
        for (const QVector3D &p : m.points) {
            lo = QVector3D(std::min(lo.x(), p.x()), std::min(lo.y(), p.y()), std::min(lo.z(), p.z()));
            hi = QVector3D(std::max(hi.x(), p.x()), std::max(hi.y(), p.y()), std::max(hi.z(), p.z()));
        }
    if (lo.x() > hi.x())
        return s;
    const QVector3D shift(-(lo.x() + hi.x()) / 2, -(lo.y() + hi.y()) / 2, -lo.z());
    for (PropShape::Mesh &m : s.parts)
        for (QVector3D &p : m.points)
            p += shift;
    for (PropShape::Outline &o : s.plan) {
        o.path.translate(shift.x(), shift.y());
        o.top += shift.z();
    }
    // Lowest first: what is higher is drawn over it.
    std::stable_sort(s.plan.begin(), s.plan.end(), [](const auto &a, const auto &b) { return a.top < b.top; });
    s.size = hi - lo;
    return s;
}

QColor rgb(int v) { return QColor((v >> 16) & 255, (v >> 8) & 255, v & 255); }

// The 3D view reads pictures off the main thread: the models are added under this.
QMutex &lookLock() {
    static QMutex lock;
    return lock;
}

// What a 5.2 imported model's kept data starts with ("LXM2"); 5.1's started with its points.
constexpr quint32 kImportedV2 = 0x4C584D32;

// Models read from files: their shapes and names, by id.
QHash<QString, PropShape> &imported() {
    static QHash<QString, PropShape> shapes;
    return shapes;
}
QHash<QString, PropModel> &importedModels() {
    static QHash<QString, PropModel> models;
    return models;
}
QHash<QString, QString> &importedNames() {
    static QHash<QString, QString> names;
    return names;
}
QHash<QString, QByteArray> &importedBytes() {
    static QHash<QString, QByteArray> bytes;
    return bytes;
}
QStringList &importedOrder() {
    static QStringList order;
    return order;
}

} // namespace

const QList<PropModel> &PropModel::all() {
    // Clothes or wood, skin, black, an instrument's or a cushion's color, metal.
    const auto colors = [](int body, int accent = 0x7a624a, int metal = 0xb7babf) {
        return std::array<QColor, Props::PartCount>{rgb(body), rgb(0xc9b29c), rgb(0x232427), rgb(accent), rgb(metal)};
    };
    static const QList<PropModel> models{
        {QStringLiteral("person"), QStringLiteral("people"), colors(0x3f4a5c)},
        {QStringLiteral("person-seated"), QStringLiteral("people"), colors(0x4c5a4a, 0x7a624a)},
        {QStringLiteral("person-mic"), QStringLiteral("people"), colors(0x5a4652)},
        {QStringLiteral("singer"), QStringLiteral("musicians"), colors(0x6b2e3a)},
        {QStringLiteral("guitarist"), QStringLiteral("musicians"), colors(0x2f3d55, 0xb06d32)},
        {QStringLiteral("keyboardist"), QStringLiteral("musicians"), colors(0x4b4b53, 0xeeeeea)},
        {QStringLiteral("drummer"), QStringLiteral("musicians"), colors(0x383a40, 0x7d1d27, 0xc2a24f)},
        {QStringLiteral("chair"), QStringLiteral("furniture"), colors(0x7a5c40)},
        {QStringLiteral("armchair"), QStringLiteral("furniture"), colors(0x7b3a3a, 0x8c4a48)},
        {QStringLiteral("stool"), QStringLiteral("furniture"), colors(0x2f2f33)},
        {QStringLiteral("table"), QStringLiteral("furniture"), colors(0x8a6a4c)},
        {QStringLiteral("round-table"), QStringLiteral("furniture"), colors(0x8a6a4c)},
        {QStringLiteral("high-table"), QStringLiteral("furniture"), colors(0xe6e2da)},
        {QStringLiteral("lectern"), QStringLiteral("furniture"), colors(0x8a6a4c)},
        {QStringLiteral("music-stand"), QStringLiteral("furniture"), colors(0x2f2f33)},
    };
    return models;
}

const PropModel *PropModel::find(const QString &id) {
    for (const PropModel &m : all())
        if (m.id == id)
            return &m;
    const auto it = importedModels().constFind(id);
    return it != importedModels().constEnd() ? &*it : nullptr;
}

namespace Props {

void addImported(const QString &id, const QString &name, const ModelImport::Model &model) {
    if (imported().contains(id))
        return;
    const QList<QVector3D> &points = model.points;
    const QList<quint32> &triangles = model.triangles;
    PropShape s;
    QVector3D lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
    for (const QVector3D &p : points) {
        lo = QVector3D(std::min(lo.x(), p.x()), std::min(lo.y(), p.y()), std::min(lo.z(), p.z()));
        hi = QVector3D(std::max(hi.x(), p.x()), std::max(hi.y(), p.y()), std::max(hi.z(), p.z()));
    }
    if (lo.x() > hi.x())
        return;
    // Its looks: each material, and one more, plain, for what has none.
    for (const Glb::Material &m : model.materials) {
        PropShape::Look look{m.color.isValid() ? m.color : rgb(0x8c8f96), m.image, m.color};
        if (!m.image.isEmpty()) {
            const QImage image = QImage::fromData(m.image);
            if (image.isNull()) {
                look.image.clear();
            } else {
                const QColor mean = QColor(image.scaled(1, 1, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).pixel(0, 0));
                look.average = QColor::fromRgbF(mean.redF() * look.color.redF(), mean.greenF() * look.color.greenF(), mean.blueF() * look.color.blueF());
            }
        }
        s.looks << look;
    }
    const int plain = int(s.looks.size());
    s.looks << PropShape::Look{rgb(0x8c8f96), {}, rgb(0x8c8f96)};
    s.surfaces.resize(s.looks.size());
    const bool hasUv = model.uvs.size() == triangles.size();
    // Flat, each triangle its own normal: drawn as its maker made it, its faces' edges sharp.
    const QVector3D shift(-(lo.x() + hi.x()) / 2, -(lo.y() + hi.y()) / 2, -lo.z());
    PropShape::Mesh &all = s.parts[Body];
    for (qsizetype i = 0; i + 2 < triangles.size(); i += 3) {
        const QVector3D a = points[triangles[i]] + shift, b = points[triangles[i + 1]] + shift, c = points[triangles[i + 2]] + shift;
        const QVector3D n = QVector3D::crossProduct(b - a, c - a);
        if (n.lengthSquared() < 1e-12f)
            continue;
        const int of = model.materialOf.value(i / 3, -1);
        PropShape::Mesh &surface = s.surfaces[of >= 0 && of < plain ? of : plain];
        for (int k = 0; k < 3; ++k) {
            const QVector3D &p = k == 0 ? a : k == 1 ? b : c;
            all.triangles << quint32(all.points.size());
            all.points << p;
            all.normals << n.normalized();
            surface.triangles << quint32(surface.points.size());
            surface.points << p;
            surface.normals << n.normalized();
            surface.uvs << (hasUv ? model.uvs[i + k] : QVector2D());
        }
    }
    // A look with no picture, or no places on it, needs none.
    for (qsizetype l = 0; l < s.looks.size(); ++l)
        if (!hasUv)
            s.looks[l].image.clear();
    // From above: each part's outline, at most some hundreds of them.
    const QList<qsizetype> starts = model.groups.isEmpty() ? QList<qsizetype>{0} : model.groups;
    const qsizetype count = triangles.size() / 3;
    const qsizetype every = std::max<qsizetype>(1, (starts.size() + 299) / 300);
    for (qsizetype g = 0; g < starts.size(); g += every) {
        const qsizetype from = starts[g], to = g + every < starts.size() ? starts[g + every] : count;
        QList<QPointF> flat;
        double top = 0;
        for (qsizetype t = from; t < to && t < count; ++t)
            for (int k = 0; k < 3; ++k) {
                const QVector3D p = points[triangles[t * 3 + k]] + shift;
                flat << QPointF(p.x(), p.y());
                top = std::max(top, double(p.z()));
            }
        if (flat.size() >= 3)
            if (const QPainterPath path = hull(flat); !path.isEmpty())
                s.plan.append({path, top, Body});
    }
    std::stable_sort(s.plan.begin(), s.plan.end(), [](const auto &a, const auto &b) { return a.top < b.top; });
    s.size = hi - lo;
    {
        const QMutexLocker held(&lookLock());
        imported().insert(id, s);
    }
    importedNames().insert(id, name);
    importedOrder().append(id);
    // Kept as it came, materials and pictures too.
    QByteArray raw;
    {
        QDataStream out(&raw, QIODevice::WriteOnly);
        out.setFloatingPointPrecision(QDataStream::SinglePrecision);
        out << kImportedV2 << points << triangles << QList<qint64>(model.groups.begin(), model.groups.end()) << model.uvs
            << QList<qint32>(model.materialOf.begin(), model.materialOf.end()) << qint32(model.materials.size());
        for (const Glb::Material &m : model.materials)
            out << m.color << m.image;
    }
    importedBytes().insert(id, qCompress(raw, 9));
    PropModel entry{id, QStringLiteral("imported"), {}};
    entry.colors = {rgb(0x8c8f96), rgb(0xc9b29c), rgb(0x232427), rgb(0x7a624a), rgb(0xb7babf)};
    importedModels().insert(id, entry);
}

bool isImported(const QString &id) { return imported().contains(id); }

QImage lookImage(const QString &id, int look) {
    const QMutexLocker held(&lookLock());
    const auto it = imported().constFind(id);
    if (it == imported().constEnd() || look < 0 || look >= it->looks.size())
        return {};
    return QImage::fromData(it->looks[look].image);
}

QByteArray importedData(const QString &id) { return importedBytes().value(id); }

bool addImportedData(const QString &id, const QString &name, const QByteArray &data) {
    if (imported().contains(id))
        return true;
    QDataStream in(qUncompress(data));
    in.setFloatingPointPrecision(QDataStream::SinglePrecision);
    ModelImport::Model model;
    QList<qint64> groups;
    // Since 5.2 with its materials; in 5.1 its triangles alone.
    quint32 version = 0;
    in >> version;
    if (version != kImportedV2)
        in.device()->seek(0);
    in >> model.points >> model.triangles >> groups;
    if (version == kImportedV2) {
        QList<qint32> materialOf;
        qint32 materials = 0;
        in >> model.uvs >> materialOf >> materials;
        model.materialOf = QList<int>(materialOf.begin(), materialOf.end());
        for (qint32 i = 0; i < materials && in.status() == QDataStream::Ok; ++i) {
            Glb::Material m;
            in >> m.color >> m.image;
            model.materials << m;
        }
    }
    if (in.status() != QDataStream::Ok || model.triangles.isEmpty())
        return false;
    for (const quint32 i : std::as_const(model.triangles))
        if (i >= quint32(model.points.size()))
            return false;
    model.groups = QList<qsizetype>(groups.begin(), groups.end());
    addImported(id, name, model);
    return imported().contains(id);
}

QStringList importedIds() { return importedOrder(); }

const PropShape &shape(const QString &id) {
    if (const auto it = imported().constFind(id); it != imported().constEnd())
        return *it;
    static QHash<QString, PropShape> made;
    auto it = made.find(id);
    if (it == made.end())
        it = made.insert(id, make(id));
    return *it;
}

QVector3D size(const QString &id) { return shape(id).size; }

QString name(const QString &id) {
    if (id == QLatin1String("person")) return Texts::tr("Standing person");
    if (id == QLatin1String("person-seated")) return Texts::tr("Seated person");
    if (id == QLatin1String("person-mic")) return Texts::tr("Person with a microphone");
    if (id == QLatin1String("singer")) return Texts::tr("Singer");
    if (id == QLatin1String("guitarist")) return Texts::tr("Guitarist");
    if (id == QLatin1String("keyboardist")) return Texts::tr("Keyboard player");
    if (id == QLatin1String("drummer")) return Texts::tr("Drummer");
    if (id == QLatin1String("chair")) return Texts::tr("Chair");
    if (id == QLatin1String("armchair")) return Texts::tr("Armchair");
    if (id == QLatin1String("stool")) return Texts::tr("Bar stool");
    if (id == QLatin1String("table")) return Texts::tr("Table");
    if (id == QLatin1String("round-table")) return Texts::tr("Round table");
    if (id == QLatin1String("high-table")) return Texts::tr("High table");
    if (id == QLatin1String("lectern")) return Texts::tr("Lectern");
    if (id == QLatin1String("music-stand")) return Texts::tr("Music stand");
    return importedNames().value(id, id);
}

QString categoryName(const QString &category) {
    if (category == QLatin1String("people")) return Texts::tr("People");
    if (category == QLatin1String("musicians")) return Texts::tr("Musicians");
    if (category == QLatin1String("imported")) return Texts::tr("Imported");
    return Texts::tr("Furniture");
}

QString partName(int part) {
    static const char *names[] = {"body", "skin", "dark", "accent", "metal"};
    return part >= 0 && part < PartCount ? QString::fromLatin1(names[part]) : QString();
}

int partIndex(const QString &name) {
    for (int i = 0; i < PartCount; ++i)
        if (partName(i) == name)
            return i;
    return -1;
}

std::pair<double, double> finish(int part) {
    switch (part) {
    case Skin: return {0.6, 0};
    case Dark: return {0.55, 0.1};
    case Accent: return {0.4, 0};
    case Metal: return {0.4, 0.35};
    default: return {0.85, 0};
    }
}

QVector3D place(const Tape &t, const QVector3D &p) {
    const QVector3D s = size(t.propModel);
    const QSizeF box = t.size();
    const double sx = s.x() > 0 ? box.width() / s.x() : 1, sy = s.y() > 0 ? box.height() / s.y() : 1, sz = s.z() > 0 ? t.tall / s.z() : 1;
    const double x = p.x() * sx, y = p.y() * sy;
    const double r = qDegreesToRadians(t.rotation);
    const QPointF c = t.middle();
    return QVector3D(float(c.x() + x * std::cos(r) - y * std::sin(r)), float(c.y() + x * std::sin(r) + y * std::cos(r)), float(t.base + p.z() * sz));
}

QVector3D placeNormal(const Tape &t, const QVector3D &n) {
    // Stretched as the box is: a normal by the inverse of each stretch.
    const QVector3D s = size(t.propModel);
    const QSizeF box = t.size();
    const double sx = s.x() > 0 && box.width() > 0 ? box.width() / s.x() : 1, sy = s.y() > 0 && box.height() > 0 ? box.height() / s.y() : 1;
    const double sz = s.z() > 0 && t.tall > 0 ? t.tall / s.z() : 1;
    const double x = n.x() / sx, y = n.y() / sy;
    const double r = qDegreesToRadians(t.rotation);
    return QVector3D(float(x * std::cos(r) - y * std::sin(r)), float(x * std::sin(r) + y * std::cos(r)), float(n.z() / sz)).normalized();
}

} // namespace Props

QVariantList Plan::propModels() const {
    QVariantList out;
    QList<PropModel> models = PropModel::all();
    for (const QString &id : Props::importedIds())
        if (const PropModel *m = PropModel::find(id))
            models << *m;
    for (const PropModel &m : std::as_const(models)) {
        const QVector3D s = Props::size(m.id);
        out << QVariantMap{{QStringLiteral("id"), m.id}, {QStringLiteral("category"), m.category},
                           {QStringLiteral("categoryName"), Props::categoryName(m.category)}, {QStringLiteral("name"), Props::name(m.id)},
                           {QStringLiteral("width"), s.x()}, {QStringLiteral("depth"), s.y()}, {QStringLiteral("height"), s.z()}};
    }
    return out;
}
QString Plan::addProp(const QString &model, double x, double y, double rotation) {
    if (!PropModel::find(model))
        return {};
    const QVector3D s = Props::size(model);
    checkpoint();
    Tape t;
    t.uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
    t.kind = QStringLiteral("box");
    t.role = QStringLiteral("prop");
    t.propModel = model;
    t.layer = currentLayer();
    t.a = QPointF(x - s.x() / 2, y - s.y() / 2);
    t.b = QPointF(x + s.x() / 2, y + s.y() / 2);
    t.tall = s.z();
    // On the stage there, if it is put on one.
    t.base = floorAt(QPointF(x, y));
    t.heightHidden = true;
    if (rotation != 0) {
        m_tapes.append(t);
        Tape &added = m_tapes.last();
        added.rotation = 0;
        const QPointF z = added.zero();
        const double r = qDegreesToRadians(rotation);
        const auto turn = [&](const QPointF &p) {
            const QPointF d = p - z;
            return z + QPointF(d.x() * std::cos(r) - d.y() * std::sin(r), d.x() * std::sin(r) + d.y() * std::cos(r));
        };
        added.a = turn(added.a);
        added.b = turn(added.b);
        added.rotation = rotation;
    } else {
        m_tapes.append(t);
    }
    m_selection = {t.uuid};
    emit selectionChanged();
    commit();
    return t.uuid;
}

void Plan::setPropModel(const QString &uuid, const QString &model) {
    auto it = std::find_if(m_tapes.begin(), m_tapes.end(), [&](const Tape &t) { return t.uuid == uuid; });
    if (it == m_tapes.end() || !it->isBox() || it->role != QLatin1String("prop") || it->propModel == model
        || (!model.isEmpty() && !PropModel::find(model)))
        return;
    checkpoint();
    it->propModel = model;
    if (!model.isEmpty()) {
        // At its own size, where it stood.
        const QVector3D s = Props::size(model);
        it->setSize(s.x(), s.y());
        it->tall = s.z();
    }
    commit();
}

QString Plan::importModel(const QString &path, double unitMm) {
    ModelImport::Model model = ModelImport::read(path);
    if (!model.error.isEmpty()) {
        fail(model.error);
        return {};
    }
    // In mm, Z up.
    const double unit = unitMm > 0 ? unitMm : model.unitMm > 0 ? model.unitMm : ModelImport::guessUnit(model);
    for (QVector3D &p : model.points) {
        if (model.yUp)
            p = QVector3D(p.x(), -p.z(), p.y());
        p *= float(unit);
    }
    // A very fine one made lighter: a plan, a sketch and the 3D view draw it many times.
    if (model.triangles.size() / 3 > 150000) {
        QVector3D lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
        for (const QVector3D &p : std::as_const(model.points)) {
            lo = QVector3D(std::min(lo.x(), p.x()), std::min(lo.y(), p.y()), std::min(lo.z(), p.z()));
            hi = QVector3D(std::max(hi.x(), p.x()), std::max(hi.y(), p.y()), std::max(hi.z(), p.z()));
        }
        const QVector3D e = hi - lo;
        // Material by material, each picture its average colour: the places on it don't survive.
        ModelImport::Model coarse;
        coarse.groups = {0};
        for (int of = -1; of < int(model.materials.size()); ++of) {
            Glb::Mesh mesh;
            mesh.points = model.points;
            for (qsizetype t = 0; t + 2 < model.triangles.size(); t += 3)
                if (model.materialOf.value(t / 3, -1) == of)
                    mesh.triangles << model.triangles[t] << model.triangles[t + 1] << model.triangles[t + 2];
            if (mesh.triangles.isEmpty())
                continue;
            mesh = Glb::simplify(mesh, std::max({e.x(), e.y(), e.z()}) / 400);
            const quint32 first = quint32(coarse.points.size());
            coarse.points += mesh.points;
            for (const quint32 i : std::as_const(mesh.triangles))
                coarse.triangles << first + i;
            for (qsizetype t = 0; t < mesh.triangles.size() / 3; ++t)
                coarse.materialOf << of;
        }
        for (Glb::Material m : std::as_const(model.materials)) {
            if (const QImage image = QImage::fromData(m.image); !image.isNull()) {
                const QColor mean(image.scaled(1, 1, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).pixel(0, 0));
                m.color = QColor::fromRgbF(mean.redF() * m.color.redF(), mean.greenF() * m.color.greenF(), mean.blueF() * m.color.blueF());
            }
            m.image.clear();
            coarse.materials << m;
        }
        coarse.unitMm = model.unitMm;
        model = coarse;
    }
    QByteArray key;
    {
        QDataStream out(&key, QIODevice::WriteOnly);
        out << model.points << model.triangles << model.uvs << QList<qint32>(model.materialOf.begin(), model.materialOf.end());
        for (const Glb::Material &m : std::as_const(model.materials))
            out << m.color << m.image;
    }
    const QString id = QStringLiteral("imported-") + QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex().left(10));
    Props::addImported(id, QFileInfo(path).completeBaseName(), model);
    if (!PropModel::find(id)) {
        fail(tr("There is nothing to draw in %1").arg(QFileInfo(path).fileName()));
        return {};
    }
    emit propModelsChanged();
    return id;
}
