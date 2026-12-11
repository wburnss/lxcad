// The rig as a 3D line drawing for the PDF: every fixture's parts as shaded
// boxes, every truss tube by tube, drapes and decks, in perspective from the
// house, drawn far to near with black outlines, so it prints as vectors.

#include <QDate>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QHash>
#include <QUrl>

#include <algorithm>
#include <functional>
#include <cmath>

#include "glb.h"
#include "library.h"
#include "plan.h"
#include "truss.h"

namespace {

// One thing to draw: a face (filled, outlined) or a tube (a thick line,
// outlined), in plan millimetres until it is projected.
struct Prim {
    QList<QVector3D> points;
    QColor fill;
    bool tube = false;
    double diameter = 0; // a tube's, mm
    QVector3D inside;    // a closed solid's middle: its far faces never show
    bool closed = false;
    bool facet = false;  // a model's triangle: filled, outlined only where its edges show
    bool edge = false;   // a model's outline: a black line, drawn over its faces
    // Filled in by the projection.
    QPolygonF shape;
    double depth = 0;
    double width = 0;    // a tube's on paper, device pixels
};

QColor shade(const QColor &base, const QVector3D &normal) {
    // Light from above, over the house's left shoulder; never darker than half.
    static const QVector3D light = QVector3D(-0.35f, -0.55f, 0.75f).normalized();
    const double lambert = std::max(0.0, double(QVector3D::dotProduct(normal.normalized(), light)));
    const double k = 0.55 + 0.45 * lambert;
    return QColor::fromRgbF(float(base.redF() * k), float(base.greenF() * k), float(base.blueF() * k));
}

} // namespace

void Plan::paintSketch3d(QPainter &painter, const QRectF &area, double dpmm) const {
    QList<Prim> prims;
    QList<QVector3D> all; // for the framing
    auto face = [&](const QList<QVector3D> &points, const QColor &fill, const QVector3D *inside = nullptr) {
        Prim prim{points, fill};
        if (inside) {
            prim.inside = *inside;
            prim.closed = true;
        }
        prims.append(prim);
        all.append(points);
    };
    auto box = [&](const std::function<QVector3D(double, double, double)> &corner, const QColor &fill) {
        // A box from its eight corners, corner(±1, ±1, ±1); its six faces.
        static const int faces[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
        QVector3D c[8];
        for (int i = 0; i < 8; ++i)
            c[i] = corner(i & 1 ? 1 : -1, i & 2 ? 1 : -1, i & 4 ? 1 : -1);
        const QVector3D middle = corner(0, 0, 0);
        for (const auto &f : faces)
            face({c[f[0]], c[f[1]], c[f[2]], c[f[3]]}, fill, &middle);
    };

    // Fixtures: their parts, white unless they have a color.
    for (const Fixture &f : m_fixtures) {
        if (!isVisible(f))
            continue;
        const QColor color(colorOf(f));
        const QColor fill = color.isValid() ? color : QColor(246, 246, 246);
        const QQuaternion q = f.orientation();
        const QVector3D origin(float(f.pos.x()), float(f.pos.y()), float(f.z));
        auto world = [&](const QVector3D &local) { return origin + q.rotatedVector(local * 1000); };
        const GdtfType *type = m_library ? m_library->visual(f.type) : nullptr;
        bool drawn = false;
        // Each part's model where the file has one (glTF's Y up is GDTF's Z), else its box.
        const QVariantList models = type ? m_library->scene3d(f.type).value(QStringLiteral("parts")).toList() : QVariantList();
        if (type)
            for (int i = 0; i < type->parts.size(); ++i) {
                const GdtfPart &part = type->parts[i];
                const QUrl url = models.value(i).toMap().value(QStringLiteral("model")).toUrl();
                const Glb::Mesh &mesh = url.isLocalFile() ? Glb::load(url.toLocalFile()) : Glb::Mesh();
                if (!mesh.isEmpty()) {
                    QList<QVector3D> points;
                    points.reserve(mesh.points.size());
                    for (const QVector3D &g : mesh.points)
                        points.append(world(part.world.map(QVector3D(g.x(), -g.z(), g.y()))));
                    // Its triangles, and its edges: each with the triangles on either side.
                    QHash<QPair<int, int>, QList<int>> edges;
                    QHash<QPair<qint64, qint64>, int> ids;
                    auto id = [&](quint32 index) {
                        const QVector3D &g = mesh.points[int(index)];
                        const QPair<qint64, qint64> key(qRound64(g.x() * 1e4) * 1000003 + qRound64(g.y() * 1e4), qRound64(g.z() * 1e4));
                        return int(ids.insert(key, ids.value(key, int(ids.size()))).value());
                    };
                    const int first = int(prims.size());
                    for (int t = 0; t + 2 < mesh.triangles.size(); t += 3) {
                        const QVector3D a = points[int(mesh.triangles[t])], b = points[int(mesh.triangles[t + 1])],
                                        c = points[int(mesh.triangles[t + 2])];
                        Prim prim{{a, b, c}, fill};
                        prim.facet = true;
                        prims.append(prim);
                        const int tri = int(prims.size()) - 1;
                        const int ia = id(mesh.triangles[t]), ib = id(mesh.triangles[t + 1]), ic = id(mesh.triangles[t + 2]);
                        for (const auto &[u, v] : {QPair<int, int>(ia, ib), QPair<int, int>(ib, ic), QPair<int, int>(ic, ia)})
                            edges[qMakePair(std::min(u, v), std::max(u, v))].append(tri);
                    }
                    all.append(points);
                    // Remembered for after the camera is placed, when it is known which show.
                    for (auto it = edges.cbegin(); it != edges.cend(); ++it) {
                        const QList<int> &side = it.value();
                        const Prim &t0 = prims[side[0]];
                        // The edge's two ends: the vertices t0 shares with the key.
                        QList<QVector3D> ends;
                        for (int k = 0; k < 3 && ends.size() < 2; ++k) {
                            const quint32 index = mesh.triangles[(side[0] - first) * 3 + k];
                            const int vid = id(index);
                            if (vid == it.key().first || vid == it.key().second)
                                ends.append(t0.points[k]);
                        }
                        if (ends.size() < 2)
                            continue;
                        Prim e{ends, Qt::black};
                        e.edge = true;
                        e.inside = QVector3D(float(side[0]), float(side.size() > 1 ? side[1] : -1), 0); // its triangles
                        prims.append(e);
                    }
                    drawn = true;
                    continue;
                }
                if (part.size.isNull())
                    continue;
                const QVector3D s = part.size / 2;
                box([&](double x, double y, double z) {
                    return world(part.world.map(QVector3D(float(x) * s.x(), float(y) * s.y(), float(z) * s.z())));
                }, fill);
                drawn = true;
            }
        if (!drawn)
            box([&](double x, double y, double z) { return world(QVector3D(float(x) * 0.15f, float(y) * 0.15f, float(z) * 0.15f - 0.15f)); }, fill);
    }

    // Pipes and truss, tube by tube.
    for (const Pipe &p : m_pipes) {
        if (!isVisible(p) || p.trueLength() <= 0)
            continue;
        const QColor color(colorOf(p));
        const QColor fill = color.isValid() ? color : QColor(Qt::white);
        const TrussModel *truss = TrussModel::find(p.truss);
        QVector3D along, across, up;
        p.frame(&along, &across, &up);
        const double half = p.halfSection();
        const QVector3D start = p.a3() + QVector3D(0, 0, float(half));
        auto run = [&](const QVector3D &from, const QVector3D &d, double length, const QList<double> &parts, bool plate) {
            if (length <= 0)
                return;
            const QVector3D n = QVector3D::crossProduct(up, d).normalized();
            auto at = [&](const QVector3D &l) { return from + d * l.x() + n * l.y() + up * float(l.z() - half); };
            if (!truss) {
                const QVector3D a = from, b = from + d * float(length);
                prims.append({{a, b}, fill, true, 48});
                all.append({a, b});
                return;
            }
            for (const TrussModel::Bar &bar : truss->bars(length, parts, plate)) {
                // Long tubes in pieces, so each is put in its right place far to near.
                const QVector3D a = at(bar.a), b = at(bar.b);
                const int pieces = std::max(1, int((b - a).length() / 400));
                for (int i = 0; i < pieces; ++i) {
                    const QVector3D s = a + (b - a) * (float(i) / pieces), e = a + (b - a) * (float(i + 1) / pieces);
                    prims.append({{s, e}, fill, true, bar.diameter});
                }
                all.append({a, b});
            }
        };
        if (!p.isCorner()) {
            run(start, along, p.trueLength(), p.parts, true);
        } else {
            const double past = truss && p.ways == 2 ? truss->width / 2 : 0;
            for (const QVector3D &end : p.legEnds3d()) {
                const QVector3D v = end - p.a3();
                const double l = v.length();
                if (l > 0)
                    run(start - v / float(l) * float(past), v / float(l), l + past, {l + past}, false);
            }
        }
    }

    // Drapes and decks.
    for (const Tape &t : m_tapes) {
        if (!isVisible(t) || !t.hasVolume())
            continue;
        const QColor color(colorOf(t));
        const float z0 = float(t.base), z1 = float(t.base + t.tall);
        if (t.isDrape()) {
            const QColor fill = color.isValid() ? color : QColor(128, 128, 128);
            face({QVector3D(float(t.a.x()), float(t.a.y()), z0), QVector3D(float(t.b.x()), float(t.b.y()), z0),
                  QVector3D(float(t.b.x()), float(t.b.y()), z1), QVector3D(float(t.a.x()), float(t.a.y()), z1)}, fill);
            continue;
        }
        const QColor fill = color.isValid() ? color : QColor(222, 222, 222);
        const QPolygonF outline = t.outline();
        QList<QVector3D> bottom, top;
        for (const QPointF &c : outline) {
            bottom.append(QVector3D(float(c.x()), float(c.y()), z0));
            top.append(QVector3D(float(c.x()), float(c.y()), z1));
        }
        if (top.size() > 1 && top.first() == top.last()) {
            top.removeLast();
            bottom.removeLast();
        }
        QVector3D middle;
        for (const QVector3D &v : std::as_const(top))
            middle += v;
        middle = middle / float(std::max<qsizetype>(1, top.size())) - QVector3D(0, 0, float(t.tall / 2));
        face(top, fill, &middle);
        for (int i = 0; i < top.size(); ++i) {
            const int j = (i + 1) % int(top.size());
            face({bottom[i], bottom[j], top[j], top[i]}, fill, &middle);
        }
    }
    if (all.isEmpty())
        return;

    // The camera: from the house, a little to its right and above, at the middle of it all.
    QVector3D lo = all.first(), hi = all.first();
    for (const QVector3D &v : std::as_const(all)) {
        lo = QVector3D(std::min(lo.x(), v.x()), std::min(lo.y(), v.y()), std::min(lo.z(), v.z()));
        hi = QVector3D(std::max(hi.x(), v.x()), std::max(hi.y(), v.y()), std::max(hi.z(), v.z()));
    }
    lo.setZ(std::min(lo.z(), 0.0f));
    const QVector3D target = (lo + hi) / 2;
    const double size = std::max(4000.0, double((hi - lo).length()));
    const double yaw = qDegreesToRadians(m_sketchYaw), pitch = qDegreesToRadians(m_sketchPitch);
    QVector3D eye = target + QVector3D(float(std::sin(yaw) * std::cos(pitch)), float(-std::cos(yaw) * std::cos(pitch)),
                                       float(std::sin(pitch))) * float(size * 1.3);
    QVector3D forward = (target - eye).normalized();
    // Taken from the 3D view, unless it looks straight up or down (no up to keep).
    if (!m_sketchLook.isNull() && std::abs(m_sketchLook.z()) < 0.995f) {
        eye = m_sketchEye;
        forward = m_sketchLook;
    }
    const QVector3D right = QVector3D::crossProduct(forward, QVector3D(0, 0, 1)).normalized();
    const QVector3D upward = QVector3D::crossProduct(right, forward);
    auto project = [&](const QVector3D &p, double *depth) {
        const QVector3D v = p - eye;
        // What is behind the eye is pushed to just in front of it.
        const double d = std::max(50.0, double(QVector3D::dotProduct(v, forward)));
        if (depth)
            *depth = d;
        return QPointF(QVector3D::dotProduct(v, right) / d, -QVector3D::dotProduct(v, upward) / d);
    };

    // Which way each model triangle faces, for its edges.
    QList<signed char> facing(prims.size(), 0);
    QList<QVector3D> normals(prims.size());
    for (int i = 0; i < prims.size(); ++i) {
        const Prim &prim = prims[i];
        if (!prim.facet)
            continue;
        normals[i] = QVector3D::crossProduct(prim.points[1] - prim.points[0], prim.points[2] - prim.points[0]).normalized();
        facing[i] = QVector3D::dotProduct(normals[i], eye - prim.points[0]) > 0 ? 1 : -1;
    }

    // Project, cull the faces turned away, and find how big it all is.
    QRectF bounds;
    QList<Prim> shown;
    for (Prim &prim : prims) {
        if (prim.edge) {
            // An edge shows on the outline (one side faces the eye, the other not),
            // at an open border, or at a crease.
            const int a = int(prim.inside.x()), b = int(prim.inside.y());
            bool show;
            if (b < 0)
                show = facing[a] > 0;
            else
                show = facing[a] != facing[b] || QVector3D::dotProduct(normals[a], normals[b]) < 0.75f;
            if (!show)
                continue;
        }
        double depth = 0;
        bool behind = false;
        for (const QVector3D &v : std::as_const(prim.points)) {
            double d = 0;
            prim.shape.append(project(v, &d));
            depth += d;
            behind = behind || QVector3D::dotProduct(v - eye, forward) < 50;
        }
        if (behind)
            continue; // behind the eye, or against it
        prim.depth = depth / prim.points.size();
        if (prim.edge) {
            prim.depth -= 3; // over the faces it bounds
        } else if (prim.facet) {
            QVector3D normal = QVector3D::crossProduct(prim.points[1] - prim.points[0], prim.points[2] - prim.points[0]);
            if (QVector3D::dotProduct(normal, eye - prim.points[0]) < 0)
                normal = -normal;
            prim.fill = shade(prim.fill, normal);
        } else if (prim.tube) {
            prim.width = prim.diameter / prim.depth; // in projected units for now
        } else {
            QVector3D normal = QVector3D::crossProduct(prim.points[1] - prim.points[0], prim.points[2] - prim.points[0]);
            if (normal.length() < 1e-6f)
                continue;
            QVector3D middle;
            for (const QVector3D &v : std::as_const(prim.points))
                middle += v;
            middle /= float(prim.points.size());
            // A solid's faces turned away from the eye are hidden behind it; a
            // drape shows both its sides.
            if (prim.closed && QVector3D::dotProduct(normal, middle - prim.inside) < 0)
                normal = -normal;
            const bool facing = QVector3D::dotProduct(normal, eye - middle) > 0;
            if (prim.closed && !facing)
                continue;
            if (!facing)
                normal = -normal;
            prim.fill = shade(prim.fill, normal);
        }
        bounds = bounds.isNull() ? prim.shape.boundingRect() : bounds.united(prim.shape.boundingRect());
        shown.append(prim);
    }
    if (bounds.width() <= 0 || bounds.height() <= 0)
        return;
    const QRectF inner = area.adjusted(area.width() * 0.04, area.height() * 0.05, -area.width() * 0.04, -area.height() * 0.05);
    const double k = std::min(inner.width() / bounds.width(), inner.height() / bounds.height());
    const QPointF offset = inner.center() - bounds.center() * k;
    std::stable_sort(shown.begin(), shown.end(), [](const Prim &a, const Prim &b) { return a.depth > b.depth; });

    painter.save();
    painter.setClipRect(area);
    painter.setRenderHint(QPainter::Antialiasing);
    const double outline = 0.12 * dpmm;
    for (Prim &prim : shown) {
        QPolygonF shape;
        for (const QPointF &p : std::as_const(prim.shape))
            shape.append(p * k + offset);
        if (prim.edge) {
            painter.setPen(QPen(Qt::black, outline, Qt::SolidLine, Qt::RoundCap));
            painter.drawLine(shape[0], shape[1]);
            continue;
        }
        if (prim.facet) {
            // Its own color round it too, so no seam shows between two.
            painter.setPen(QPen(prim.fill, 0.05 * dpmm, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.setBrush(prim.fill);
            painter.drawPolygon(shape);
            continue;
        }
        if (prim.tube) {
            // A tube: its outline, then its color inside.
            const double w = std::max(0.15 * dpmm, prim.width * k);
            painter.setPen(QPen(Qt::black, w + 2 * outline, Qt::SolidLine, Qt::FlatCap));
            painter.drawLine(shape[0], shape[1]);
            painter.setPen(QPen(prim.fill, w, Qt::SolidLine, Qt::FlatCap));
            painter.drawLine(shape[0], shape[1]);
            continue;
        }
        painter.setPen(QPen(Qt::black, outline, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(prim.fill);
        painter.drawPolygon(shape);
    }
    painter.restore();
}

void Plan::paintSketchPage(QPainter &painter, const QRectF &page, double dpmm) const {
    painter.save();
    painter.setPen(QPen(Qt::black, 0.35 * dpmm));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(page);
    paintSketch3d(painter, page, dpmm);
    // The title in the bottom right corner.
    QFont font = painter.font();
    font.setPixelSize(int(5 * dpmm));
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(Qt::black);
    const QRectF corner = page.adjusted(5 * dpmm, 5 * dpmm, -5 * dpmm, -5 * dpmm);
    painter.drawText(corner, Qt::AlignRight | Qt::AlignBottom, m_title.isEmpty() ? displayName() : m_title);
    font.setPixelSize(int(3.2 * dpmm));
    font.setBold(false);
    painter.setFont(font);
    painter.setPen(Qt::darkGray);
    painter.drawText(corner.adjusted(0, 0, 0, -6.5 * dpmm), Qt::AlignRight | Qt::AlignBottom,
                     tr("3D view") + (m_venue.isEmpty() ? QString() : QStringLiteral(" · ") + m_venue));
    painter.restore();
}
