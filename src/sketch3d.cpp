// The rig as a 3D line drawing for the PDF: every fixture's parts as shaded
// boxes, every truss tube by tube, drapes and decks, in perspective from the
// house, drawn far to near with black outlines, so it prints as vectors.

#include <QDate>
#include <QJsonDocument>
#include <QVariantMap>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QHash>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QUrl>
#include <QtMath>

#include <algorithm>
#include <array>
#include <functional>
#include <cmath>
#include <thread>
#include <vector>

#include "glb.h"
#include "drapegeometry.h"
#include "library.h"
#include "plan.h"
#include "linearray.h"
#include "subwoofer.h"
#include "props.h"
#include "truss.h"

namespace sketch {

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
    bool tile = false;   // a piece of a big face, so it sorts right against what is near it
    bool border = false; // a piece of a big face's outline
    QVector3D faceNormal;
    // A truss tube's point on the truss's middle line: seen from under it,
    // the tube sorts as there, so what hangs under the truss covers it.
    QVector3D axis;
    bool hasAxis = false;
    double behind = 0;   // and that much farther: a pipe's fixtures hang right under it
    int part = 0;        // what it belongs to: 1 a fixture, 2 the structure (its own line weight), 0 the rest
    // A line down the hollow of a drape's fold, drawn lighter, seen only from
    // the side it is a hollow from (seenFrom).
    bool fold = false;
    QVector3D seenFrom;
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

// The 3D page drawn as the 3D view's sketch look: faces in flat colors washed
// towards paper, under thick ink lines.
const QColor kPaper(Qt::white); // white: spares ink when printed
const QColor kInk(0x23, 0x26, 0x2d);

QColor wash(const QColor &base, const QVector3D &normal) {
    static const QVector3D light = QVector3D(-0.35f, -0.55f, 0.75f).normalized();
    const double lambert = std::max(0.0, double(QVector3D::dotProduct(normal.normalized(), light)));
    const double k = 0.86 + 0.14 * lambert; // barely shaded: flat, as drawn by hand
    auto mix = [&](double paper, double color) { return float(std::clamp((paper + (color - paper) * 0.55) * k, 0.0, 1.0)); };
    return QColor::fromRgbF(mix(kPaper.redF(), base.redF()), mix(kPaper.greenF(), base.greenF()), mix(kPaper.blueF(), base.blueF()));
}

constexpr double kSketchFov = 45; // degrees, up the page, as the 3D view's camera

// fn(i) for i from 0 to count, a run of them on each core.
template <typename Fn> void parallelFor(qsizetype count, Fn fn) {
    const int cores = std::clamp(int(std::thread::hardware_concurrency()), 1, 12);
    const qsizetype run = (count + cores - 1) / cores;
    if (count < 2000 || cores == 1) {
        for (qsizetype i = 0; i < count; ++i)
            fn(i);
        return;
    }
    std::vector<std::thread> threads;
    for (qsizetype from = 0; from < count; from += run)
        threads.emplace_back([&fn, from, run, count] {
            for (qsizetype i = from; i < std::min(count, from + run); ++i)
                fn(i);
        });
    for (std::thread &thread : threads)
        thread.join();
}

} // namespace sketch

using sketch::Prim;
using sketch::shade;
using sketch::wash;
using sketch::kPaper;
using sketch::kInk;
using sketch::kSketchFov;
using sketch::parallelFor;

struct Plan::SketchScene {
    QList<Prim> prims;
    QList<QVector3D> all; // for the framing
};

void Plan::sketchBounds(QVector3D *lo, QVector3D *hi, QList<QVector3D> *points) const {
    bool any = false;
    auto add = [&](const QVector3D &v) {
        if (points)
            points->append(v);
        if (!any) { *lo = *hi = v; any = true; return; }
        *lo = QVector3D(std::min(lo->x(), v.x()), std::min(lo->y(), v.y()), std::min(lo->z(), v.z()));
        *hi = QVector3D(std::max(hi->x(), v.x()), std::max(hi->y(), v.y()), std::max(hi->z(), v.z()));
    };
    for (const Pipe &p : m_pipes)
        if (isVisible(p))
            for (const QVector3D &v : {p.a3(), p.b3()})
                add(v + QVector3D(0, 0, float(2 * p.halfSection())));
    for (const Fixture &f : m_fixtures)
        if (isVisible(f))
            for (float dz : {-500.f, 300.f})
                add(QVector3D(float(f.pos.x()), float(f.pos.y()), float(f.z) + dz));
    for (const Tape &t : m_tapes)
        if (isVisible(t) && t.hasVolume())
            for (const QPointF &c : t.outline())
                for (double z : {t.base, t.base + t.tall})
                    add(QVector3D(float(c.x()), float(c.y()), float(z)));
    if (!any) {
        *lo = QVector3D(-5000, 0, 0);
        *hi = QVector3D(5000, 8000, 6000);
    }
    lo->setZ(std::min(lo->z(), 0.0f));
}

void Plan::sketchCameraFor(double aspect, QVector3D *eye, QVector3D *forward, int sketch) const {
    // Taken from the 3D view or moved on the preview, unless it looks straight up or down.
    const SketchView v = m_sketchViews.value(sketch);
    if (!v.look.isNull() && std::abs(v.look.z()) < 0.995f) {
        *eye = v.eye;
        *forward = v.look;
        return;
    }
    // From the house, a little to its right and above, far enough back for it all to show.
    QVector3D lo, hi;
    QList<QVector3D> points;
    sketchBounds(&lo, &hi, &points);
    const QVector3D target = (lo + hi) / 2;
    const double yaw = qDegreesToRadians(m_sketchYaw), pitch = qDegreesToRadians(m_sketchPitch);
    const QVector3D back = QVector3D(float(std::sin(yaw) * std::cos(pitch)), float(-std::cos(yaw) * std::cos(pitch)), float(std::sin(pitch)));
    const QVector3D f = -back;
    const QVector3D right = QVector3D::crossProduct(f, QVector3D(0, 0, 1)).normalized();
    const QVector3D up = QVector3D::crossProduct(right, f);
    const double half = std::tan(qDegreesToRadians(kSketchFov / 2)) * 0.9;
    double distance = std::max(4000.0, double((hi - lo).length()));
    for (int i = 0; i < 8; ++i) {
        double worst = 0;
        const QVector3D e = target + back * float(distance);
        for (const QVector3D &p : std::as_const(points)) {
            const QVector3D v = p - e;
            const double d = std::max(100.0, double(QVector3D::dotProduct(v, f)));
            worst = std::max({worst, std::abs(QVector3D::dotProduct(v, right)) / d / (half * aspect),
                              std::abs(QVector3D::dotProduct(v, up)) / d / half});
        }
        distance *= std::clamp(worst, 0.5, 2.0);
    }
    *eye = target + back * float(distance);
    *forward = f;
}

QVariantMap Plan::sketchCamera(int sketch) const {
    const QSizeF paper = pageSize(QStringLiteral("3d"), sketch) - QSizeF(20, 20);
    QVector3D eye, forward;
    sketchCameraFor(paper.width() / paper.height(), &eye, &forward, sketch);
    QVector3D lo, hi;
    sketchBounds(&lo, &hi);
    return {{QStringLiteral("eye"), eye}, {QStringLiteral("look"), forward}, {QStringLiteral("middle"), (lo + hi) / 2}};
}

void Plan::beginSketchMove() {
    checkpoint();
}

void Plan::moveSketchCamera(const QVector3D &eye, const QVector3D &look, int sketch) {
    if (look.length() < 1e-6f || sketch < 0 || sketch >= m_sketchViews.size())
        return;
    m_sketchViews[sketch] = {eye, look.normalized(), m_sketchViews[sketch].portrait};
    // Not a change to the rig: the 3D view, the plan and the rest stay as they are
    // (endSketchMove tells them all once it stops).
    emit sketchCameraMoved();
}

void Plan::endSketchMove() {
    if (QJsonDocument(toJson()).toJson(QJsonDocument::Compact) == m_undo.last()) {
        m_undo.removeLast();
        return;
    }
    commit();
}

QByteArray Plan::sketchGeometryKey() const {
    // Where things are and what they are, not their labels, the page or the cameras.
    QJsonObject from = toJson();
    for (const QString &key : from.keys())
        if (key != QLatin1String("fixtures") && key != QLatin1String("pipes") && key != QLatin1String("tapes")
            && key != QLatin1String("layers") && key != QLatin1String("sketchDetail"))
            from.remove(key);
    for (const char *list : {"fixtures", "pipes", "tapes"}) {
        QJsonArray kept;
        for (const QJsonValue &v : from.value(QLatin1String(list)).toArray()) {
            QJsonObject o = v.toObject();
            const QString kind = o.value(QStringLiteral("kind")).toString();
            if (qstrcmp(list, "tapes") == 0 && kind != QLatin1String("box") && kind != QLatin1String("drape"))
                continue;
            for (const QString &key : o.keys())
                if (key.contains(QLatin1String("Offset")) || key.endsWith(QLatin1String("Size")))
                    o.remove(key);
            kept.append(o);
        }
        from.insert(QLatin1String(list), kept);
    }
    QByteArray bytes = QJsonDocument(from).toJson(QJsonDocument::Compact);
    // What the page being drawn leaves out.
    if (m_page) {
        QStringList hidden(m_page->items.cbegin(), m_page->items.cend());
        hidden.sort();
        QStringList layers(m_page->layers.cbegin(), m_page->layers.cend());
        layers.sort();
        bytes += "|hidden:" + hidden.join(QLatin1Char(',')).toUtf8() + "|layers:" + layers.join(QLatin1Char(',')).toUtf8();
    }
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha1);
}

void Plan::paintSketch3d(QPainter &painter, const QRectF &area, double dpmm, const QString &view, const QTransform &t, int sketch) const {
    // Kept only where it is pixels anyway: a PDF gets its lines.
    QPaintDevice *device = painter.device();
    const bool raster = device && (device->devType() == QInternal::Image || device->devType() == QInternal::Pixmap);
    const QTransform screen = painter.deviceTransform();
    if (!raster || screen.isRotating() || area.isEmpty()) {
        drawSketch3d(&painter, area, dpmm, view, t, sketch);
        return;
    }
    // What the drawing is made from, and the cameras.
    QJsonObject cameras = toJson();
    for (const QString &key : cameras.keys())
        if (!key.startsWith(QLatin1String("sketch")))
            cameras.remove(key);
    // In device pixels, the drawing's own corner at 0.
    const double scale = std::sqrt(std::abs(screen.determinant()));
    const QSize size((area.size() * scale).toSize());
    const bool ortho = isElevation(view);
    const QTransform local = ortho ? t * QTransform::fromTranslate(-area.left(), -area.top()) : QTransform();
    QByteArray key = sketchGeometryKey() + QJsonDocument(cameras).toJson(QJsonDocument::Compact);
    if (const PageLook *look = ortho ? pageLook() : nullptr)
        key += QStringLiteral("|lines %1 %2").arg(look->fixtureLine).arg(look->structureLine).toUtf8();
    if (!ortho && m_sketchMono)
        key += "|mono";

    key += QStringLiteral("|%1|%2x%3|%4|%5|%6|%7 %8 %9 %10 %11 %12")
               .arg(view)
               .arg(size.width())
               .arg(size.height())
               .arg(dpmm, 0, 'f', 4)
               .arg(scale, 0, 'f', 4)
               .arg(sketch)
               .arg(local.m11(), 0, 'g', 10)
               .arg(local.m12(), 0, 'g', 10)
               .arg(local.m21(), 0, 'g', 10)
               .arg(local.m22(), 0, 'g', 10)
               .arg(local.dx(), 0, 'g', 10)
               .arg(local.dy(), 0, 'g', 10)
               .toUtf8();
    key = QCryptographicHash::hash(key, QCryptographicHash::Sha1);
    for (qsizetype i = 0; i < m_sketchCache.size(); ++i)
        if (m_sketchCache[i].first == key) {
            m_sketchCache.move(i, 0);
            painter.drawImage(area, m_sketchCache.first().second);
            return;
        }
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    drawSketch3d(nullptr, QRectF(QPointF(), area.size()), dpmm, view, ortho ? local : t, sketch, &image, scale);
    painter.drawImage(area, image);
    // A few: the pages of the preview, at their sizes.
    m_sketchCache.prepend({key, image});
    while (m_sketchCache.size() > 8)
        m_sketchCache.removeLast();
}

void Plan::drawSketch3d(QPainter *painter, const QRectF &area, double dpmm, const QString &view, const QTransform &t, int sketch,
                        QImage *target, double scale) const {
    const bool ortho = view == QLatin1String("front") || view == QLatin1String("side");
    // The perspective page in the sketch look; the elevations stay as drawings.
    const bool inked = !ortho;
    // The scene in the room, built once for where things are: moving the
    // camera only projects it again.
    const QByteArray sceneKey = sketchGeometryKey();
    std::shared_ptr<const SketchScene> scene;
    for (qsizetype i = 0; i < m_sketchScenes.size() && !scene; ++i)
        if (m_sketchScenes[i].first == sceneKey)
            scene = m_sketchScenes[i].second;
    if (!scene) {
        auto built = std::make_shared<SketchScene>();
        QList<Prim> &prims = built->prims;
        QList<QVector3D> &all = built->all;
        // A face; a big one (a deck, a drape) in tiles of at most kTile, with its
        // outline in pieces, as each piece is put far to near on its own.
        constexpr double kTile = 500;
        auto face = [&](const QList<QVector3D> &points, const QColor &fill, const QVector3D *inside = nullptr,
                        bool outlined = true) {
            all.append(points);
            Prim prim{points, fill};
            prim.tile = !outlined; // a strip of something bigger: no outline of its own
            if (inside) {
                prim.inside = *inside;
                prim.closed = true;
            }
            double longest = 0;
            for (int i = 0; i < points.size(); ++i)
                longest = std::max(longest, double((points[(i + 1) % points.size()] - points[i]).length()));
            if (longest <= kTile || points.size() < 3) {
                prims.append(prim);
                return;
            }
            const QVector3D normal = QVector3D::crossProduct(points[1] - points[0], points[2] - points[0]);
            auto piece = [&](const QList<QVector3D> &pts, bool border) {
                Prim p = prim;
                p.points = pts;
                p.tile = !border;
                p.border = border;
                p.faceNormal = normal;
                p.fill = border ? QColor(Qt::black) : fill;
                prims.append(p);
            };
            // Its outline, in pieces.
            for (int i = 0; outlined && i < points.size(); ++i) {
                const QVector3D a = points[i], b = points[(i + 1) % points.size()];
                const int n = std::max(1, int(std::ceil((b - a).length() / kTile)));
                for (int k = 0; k < n; ++k)
                    piece({a + (b - a) * (float(k) / n), a + (b - a) * (float(k + 1) / n)}, true);
            }
            // Its inside: a quad on a grid, anything else as a fan of triangles cut in four until small.
            if (points.size() == 4) {
                const int nu = std::max(1, int(std::ceil(std::max((points[1] - points[0]).length(), (points[2] - points[3]).length()) / kTile)));
                const int nv = std::max(1, int(std::ceil(std::max((points[3] - points[0]).length(), (points[2] - points[1]).length()) / kTile)));
                auto at = [&](double u, double v) {
                    return points[0] * float((1 - u) * (1 - v)) + points[1] * float(u * (1 - v)) + points[2] * float(u * v)
                           + points[3] * float((1 - u) * v);
                };
                for (int i = 0; i < nu; ++i)
                    for (int j = 0; j < nv; ++j)
                        piece({at(double(i) / nu, double(j) / nv), at(double(i + 1) / nu, double(j) / nv),
                               at(double(i + 1) / nu, double(j + 1) / nv), at(double(i) / nu, double(j + 1) / nv)}, false);
                return;
            }
            std::function<void(const QVector3D &, const QVector3D &, const QVector3D &, int)> split =
                [&](const QVector3D &a, const QVector3D &b, const QVector3D &c, int depth) {
                    const double edge = std::max({(b - a).length(), (c - b).length(), (a - c).length()});
                    if (edge <= kTile || depth > 8) {
                        piece({a, b, c}, false);
                        return;
                    }
                    const QVector3D ab = (a + b) / 2, bc = (b + c) / 2, ca = (c + a) / 2;
                    split(a, ab, ca, depth + 1);
                    split(ab, b, bc, depth + 1);
                    split(ca, bc, c, depth + 1);
                    split(ab, bc, ca, depth + 1);
                };
            for (int i = 1; i + 1 < points.size(); ++i)
                split(points[0], points[i], points[i + 1], 0);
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
        const qsizetype fixturesFrom = prims.size();
        for (const Fixture &f : m_fixtures) {
            if (!isVisible(f))
                continue;
            const QColor color(colorOf(f));
            const QColor fill = color.isValid() ? color : QColor(246, 246, 246);
            const GdtfType *type = m_library ? m_library->visual(f.type) : nullptr;
            // Its body tilted on its yoke, or the whole of it.
            const FixturePose pose = poseOf(f, type);
            const QQuaternion q = pose.frame;
            const QVector3D origin(float(f.pos.x()), float(f.pos.y()), float(f.z));
            auto world = [&](const QVector3D &local) { return origin + q.rotatedVector(local * 1000); };
            bool drawn = false;
            // Each part's model where the file has one (glTF's Y up is GDTF's Z), else its box.
            const QVariantList models = type ? m_library->scene3d(f.type).value(QStringLiteral("parts")).toList() : QVariantList();
            if (type)
                for (int i = 0; i < type->parts.size(); ++i) {
                    const GdtfPart &part = type->parts[i];
                    const QMatrix4x4 placed = pose.of(part.joint) * part.world;
                    const QUrl url = models.value(i).toMap().value(QStringLiteral("model")).toUrl();
                    static const Glb::Mesh none;
                    const QString modelPath = url.isLocalFile() ? url.toLocalFile() : QString();
                    const Glb::Mesh &full = modelPath.isEmpty() ? none : Glb::load(modelPath);
                    // glTF is in metres, but some makers' models are in millimetres or
                    // in no unit at all: the scale worked out when the file was read.
                    const float unit = float(part.modelScale);
                    // Simplified on a grid of 6, 10 or 15 mm, in the model's own units:
                    // a fixture keeps its shape at every detail.
                    static constexpr float kCells[] = {0, 0.006f, 0.01f, 0.015f};
                    const float cell = kCells[std::clamp(m_sketchDetail, 0, 3)];
                    const Glb::Mesh &mesh = cell > 0 && !full.isEmpty() ? Glb::loadSimplified(modelPath, cell / unit) : full;
                    if (!mesh.isEmpty()) {
                        QList<QVector3D> points;
                        points.reserve(mesh.points.size());
                        for (const QVector3D &g : mesh.points)
                            points.append(world(placed.map(QVector3D(g.x(), -g.z(), g.y()) * unit)));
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
                        return world(placed.map(QVector3D(float(x) * s.x(), float(y) * s.y(), float(z) * s.z())));
                    }, fill);
                    drawn = true;
                }
            if (!drawn)
                box([&](double x, double y, double z) { return world(QVector3D(float(x) * 0.15f, float(y) * 0.15f, float(z) * 0.15f - 0.15f)); }, fill);
        }

        for (qsizetype i = fixturesFrom; i < prims.size(); ++i)
            prims[i].part = 1;

        // Pipes and truss, tube by tube.
        const qsizetype pipesFrom = prims.size();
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
            // A stand's round base: a steel disc on the floor.
            if (const StandBase *base = p.isStand() ? StandBase::find(p.base) : nullptr) {
                const int n = (std::array<int, 4>{32, 16, 8, 6})[size_t(std::clamp(m_sketchDetail, 0, 3))];
                const double r = base->diameter / 2, z1 = p.height, z0 = p.height - base->thickness;
                const QVector3D middle(float(p.a.x()), float(p.a.y()), float((z0 + z1) / 2));
                QList<QVector3D> top, bottom;
                const QColor steel(80, 80, 86);
                for (int k = 0; k < n; ++k) {
                    const double t0 = 2 * M_PI * k / n, t1 = 2 * M_PI * (k + 1) / n;
                    auto at = [&](double t, double z) {
                        return QVector3D(float(p.a.x() + r * std::cos(t)), float(p.a.y() + r * std::sin(t)), float(z));
                    };
                    top.append(at(t0, z1));
                    bottom.prepend(at(t0, z0));
                    face({at(t0, z0), at(t1, z0), at(t1, z1), at(t0, z1)}, steel, &middle, false);
                }
                face(top, steel, &middle);
                face(bottom, steel, &middle);
            }
            auto run = [&](const QVector3D &from, const QVector3D &d, double length, const QList<double> &parts, bool plate,
                           double clipAt = 0, double clipSlope = 0) {
                if (length <= 0)
                    return;
                const QVector3D n = QVector3D::crossProduct(up, d).normalized();
                auto at = [&](const QVector3D &l) { return from + d * l.x() + n * l.y() + up * float(l.z() - half); };
                if (!truss) {
                    const QVector3D a = from, b = from + d * float(length);
                    const int pieces = std::max(1, int(length / 400));
                    for (int i = 0; i < pieces; ++i) {
                        const QVector3D s = a + (b - a) * (float(i) / pieces), e = a + (b - a) * (float(i + 1) / pieces);
                        Prim tube{{s, e}, fill, true, 48};
                        tube.axis = (s + e) / 2;
                        tube.hasAxis = true;
                        tube.behind = 120;
                        prims.append(tube);
                    }
                    all.append({a, b});
                    return;
                }
                // The truss keeps every bar at every detail: its structure is what
                // the drawing is read by.
                for (const TrussModel::Bar &bar : truss->mitred(length, parts, plate, clipAt, clipSlope)) {
                    // Long tubes in pieces, so each is put in its right place far to near.
                    const QVector3D a = at(bar.a), b = at(bar.b);
                    const int pieces = std::max(1, int((b - a).length() / 400));
                    for (int i = 0; i < pieces; ++i) {
                        const QVector3D s = a + (b - a) * (float(i) / pieces), e = a + (b - a) * (float(i + 1) / pieces);
                        Prim tube{{s, e}, fill, true, bar.diameter};
                        tube.axis = from + d * QVector3D::dotProduct((s + e) / 2 - from, d);
                        tube.hasAxis = true;
                        prims.append(tube);
                    }
                    all.append({a, b});
                }
            };
            if (!p.isCorner()) {
                run(start, along, p.trueLength(), p.parts, true);
            } else {
                const QList<QVector3D> ends = p.legEnds3d();
                for (int i = 0; i < ends.size(); ++i) {
                    const QVector3D v = ends[i] - p.a3();
                    const double l = v.length();
                    if (l <= 0)
                        continue;
                    const QVector3D d = v / float(l);
                    double slope = 0, past = 0;
                    // Mitred, with this drawing's sideways axis, up × d.
                    if (truss && p.mitre(i, QVector3D::crossProduct(up, d).normalized(), truss->width / 2, &slope, &past))
                        run(start - d * float(past), d, l + past, {l + past}, false, past, slope);
                    else
                        run(start, d, l, {l}, false);
                }
            }
        }
        for (qsizetype i = pipesFrom; i < prims.size(); ++i)
            prims[i].part = 2;

        // Walls cut by doors, or laid in pieces: those in one plane drawn as one
        // wall with its openings, not each piece in its outline.
        QHash<QString, QList<std::pair<const Tape *, WallSpan>>> wallPlanes;
        for (const Tape &t : m_tapes)
            if (isVisible(t) && t.isWall() && t.onPlan()) {
                const WallSpan w = wallSpan(t);
                wallPlanes[w.plane].append({&t, w});
            }
        for (auto it = wallPlanes.cbegin(); it != wallPlanes.cend(); ++it) {
            const QList<std::pair<const Tape *, WallSpan>> &pieces = it.value();
            const WallSpan &first = pieces.first().second;
            auto at = [&](const WallSpan &w, double u, double n, double z) {
                const QPointF p = w.at(u, n);
                return QVector3D(float(p.x()), float(p.y()), float(z));
            };
            // Its faces either side, in tiles; their outline round them all, where it shows.
            QPainterPath whole;
            for (const auto &[t, w] : pieces) {
                const QColor color(colorOf(*t));
                const QColor fill = color.isValid() ? color : QColor(222, 222, 222);
                const QVector3D middle = at(w, (w.u0 + w.u1) / 2, (w.n0 + w.n1) / 2, (w.z0 + w.z1) / 2);
                for (const double n : {w.n0, w.n1})
                    face({at(w, w.u0, n, w.z0), at(w, w.u1, n, w.z0), at(w, w.u1, n, w.z1), at(w, w.u0, n, w.z1)}, fill, &middle, false);
                // Its top, and its underside when it is off the floor (a lintel).
                face({at(w, w.u0, w.n0, w.z1), at(w, w.u1, w.n0, w.z1), at(w, w.u1, w.n1, w.z1), at(w, w.u0, w.n1, w.z1)}, fill, &middle, false);
                if (w.z0 > 1)
                    face({at(w, w.u0, w.n0, w.z0), at(w, w.u1, w.n0, w.z0), at(w, w.u1, w.n1, w.z0), at(w, w.u0, w.n1, w.z0)}, fill, &middle);
                // Its ends where no other piece stands against them: a jamb, the wall's end.
                for (const double end : {w.u0, w.u1}) {
                    QList<std::pair<double, double>> covered;
                    for (const auto &[o, v] : pieces)
                        if (o != t && std::abs((end == w.u0 ? v.u1 : v.u0) - end) < 5 && v.u1 - v.u0 > 0)
                            covered.append({std::max(v.z0, w.z0), std::min(v.z1, w.z1)});
                    std::sort(covered.begin(), covered.end());
                    double z = w.z0;
                    auto endFace = [&](double a, double b) {
                        if (b - a > 1)
                            face({at(w, end, w.n0, a), at(w, end, w.n1, a), at(w, end, w.n1, b), at(w, end, w.n0, b)}, fill, &middle);
                    };
                    for (const auto &[a, b] : covered) {
                        if (b <= a)
                            continue;
                        endFace(z, a);
                        z = std::max(z, b);
                    }
                    endFace(z, w.z1);
                }
                // Up to the next piece when it is a hair away: one wall, not a slit.
                double u0 = w.u0, u1 = w.u1;
                for (const auto &[o, v] : pieces) {
                    if (o != t && v.u0 > w.u1 && v.u0 - w.u1 < 5)
                        u1 = std::max(u1, v.u0);
                    if (o != t && v.u1 < w.u0 && w.u0 - v.u1 < 5)
                        u0 = std::min(u0, v.u1);
                }
                whole.addRect(QRectF(QPointF(u0, w.z0), QPointF(u1, w.z1)));
            }
            const QVector3D middle = at(first, (first.u0 + first.u1) / 2, (first.n0 + first.n1) / 2, (first.z0 + first.z1) / 2);
            whole.setFillRule(Qt::WindingFill); // where pieces overlap, wall, not a hole
            for (const QPolygonF &ring : whole.simplified().toSubpathPolygons()) {
                for (int i = 0; i + 1 < ring.size(); ++i) {
                    const QPointF a = ring[i], b = ring[i + 1];
                    const int n = std::max(1, int(std::ceil(QLineF(a, b).length() / kTile)));
                    for (const double side : {first.n0, first.n1})
                        for (int k = 0; k < n; ++k) {
                            const QPointF p = a + (b - a) * (double(k) / n), q = a + (b - a) * (double(k + 1) / n);
                            Prim edge;
                            edge.points = {at(first, p.x(), side, p.y()), at(first, q.x(), side, q.y())};
                            edge.fill = Qt::black;
                            edge.border = true;
                            edge.closed = true;
                            edge.inside = middle;
                            const QPointF out = first.across * (side == first.n0 ? -1.0 : 1.0);
                            edge.faceNormal = QVector3D(float(out.x()), float(out.y()), 0);
                            prims.append(edge);
                        }
                }
            }
        }

        // Drapes and decks.
        for (const Tape &t : m_tapes) {
            if (!isVisible(t) || !t.hasVolume())
                continue;
            if (t.isWall() && t.onPlan())
                continue; // drawn above, with the rest of its wall
            const QColor color(colorOf(t));
            const float z0 = float(t.base), z1 = float(t.base + t.tall);
            if (t.isDrape()) {
                // Cloth in folds, as the 3D view hangs it: strips, each its own shade, and
                // its outline (hem, top and sides) round them.
                const QColor fill = color.isValid() ? color : QColor(128, 128, 128);
                const QVector3D a(float(t.a.x()), float(t.a.y()), 0), b(float(t.b.x()), float(t.b.y()), 0);
                const double width = (b - a).length();
                if (width < 1)
                    continue;
                const QVector3D along = (b - a) / float(width), out(-along.y(), along.x(), 0);
                // Fewer strips a fold as the sketch is simpler; rough, flat.
                const int perFold = (std::array<int, 4>{8, 4, 2, 0})[size_t(std::clamp(m_sketchDetail, 0, 3))];
                const int strips = perFold ? std::max(2, int(std::ceil(width / DrapeGeometry::kFold * perFold))) : 1;
                auto at = [&](int i, float z) {
                    const double x = width * i / strips;
                    return a + along * float(x) + out * float(DrapeGeometry::swing(x)) + QVector3D(0, 0, z);
                };
                auto line = [&](const QVector3D &p, const QVector3D &q) {
                    Prim edge;
                    edge.points = {p, q};
                    edge.fill = Qt::black;
                    edge.border = true;
                    prims.append(edge);
                };
                // A line down each fold's hollow, from either side: the camera keeps one side's.
                if (perFold)
                    for (int side : {1, -1})
                        for (double x : DrapeGeometry::hollowsAt(width, side)) {
                            const QVector3D base = a + along * float(x) + out * float(DrapeGeometry::swing(x));
                            const int n = std::max(1, int(std::ceil((z1 - z0) / kTile)));
                            for (int k = 0; k < n; ++k) {
                                Prim fold;
                                fold.points = {base + QVector3D(0, 0, z0 + (z1 - z0) * k / n), base + QVector3D(0, 0, z0 + (z1 - z0) * (k + 1) / n)};
                                fold.border = true;
                                fold.fold = true;
                                fold.seenFrom = out * float(side);
                                prims.append(fold);
                            }
                        }
                for (int i = 0; i < strips; ++i) {
                    face({at(i, z0), at(i + 1, z0), at(i + 1, z1), at(i, z1)}, fill, nullptr, false);
                    line(at(i, z0), at(i + 1, z0));
                    line(at(i, z1), at(i + 1, z1));
                }
                for (int i : {0, strips})
                    for (int k = 0; k < std::max(1, int(std::ceil((z1 - z0) / kTile))); ++k) {
                        const int n = std::max(1, int(std::ceil((z1 - z0) / kTile)));
                        line(at(i, z0 + (z1 - z0) * k / n), at(i, z0 + (z1 - z0) * (k + 1) / n));
                    }
                continue;
            }
            // A prop: its triangles, its body in its own color or the model's.
            if (t.isProp()) {
                const PropShape &shape = Props::shape(t.propModel);
                const PropModel *m = PropModel::find(t.propModel);
                // An imported one look by look (a picture its average colour), a built one part by part.
                const qsizetype pieces = shape.surfaces.isEmpty() ? Props::PartCount : shape.surfaces.size();
                for (qsizetype p = 0; p < pieces; ++p) {
                    const bool look = !shape.surfaces.isEmpty();
                    const PropShape::Mesh &piece = look ? shape.surfaces[p] : shape.parts[size_t(p)];
                    // Fewer triangles: a sketch draws each, and the shape reads the same.
                    Glb::Mesh coarse;
                    coarse.points = piece.points;
                    coarse.triangles = piece.triangles;
                    coarse = Glb::simplify(coarse, 30);
                    const QColor base = look ? (shape.looks[p].image.isEmpty() && !t.color.isEmpty() ? QColor(t.color) : shape.looks[p].average)
                                      : p == Props::Body && !t.color.isEmpty() ? QColor(t.color) : m ? m->colors[size_t(p)] : QColor(90, 90, 96);
                    const QColor tone = base.lighter(150);
                    for (qsizetype i = 0; i + 2 < coarse.triangles.size(); i += 3)
                        face({Props::place(t, coarse.points[coarse.triangles[i]]), Props::place(t, coarse.points[coarse.triangles[i + 1]]),
                              Props::place(t, coarse.points[coarse.triangles[i + 2]])},
                             tone, nullptr, false);
                }
                continue;
            }
            // Line arrays and subs: each cabinet (and a line array's frame) as it hangs or stands.
            if (t.isSpeaker()) {
                QList<ArrayShape::Box> boxes;
                if (t.isLineArray()) {
                    const ArrayShape shape = LineArray::shape(t);
                    boxes = QList<ArrayShape::Box>{shape.frame} + shape.cabinets;
                } else {
                    for (const SubShape::Cabinet &c : Subwoofer::shape(t).cabinets)
                        boxes << c.box;
                }
                const QColor dark = t.color.isEmpty() ? QColor(70, 70, 76) : QColor(t.color);
                for (const ArrayShape::Box &b : std::as_const(boxes)) {
                    QVector3D middle = (b[0] + b[6]) / 2;
                    for (const auto &f : {std::array<int, 4>{0, 1, 2, 3}, {5, 4, 7, 6}, {4, 5, 1, 0}, {3, 2, 6, 7}, {4, 0, 3, 7}, {1, 5, 6, 2}})
                        face({b[f[0]], b[f[1]], b[f[2]], b[f[3]]}, dark, &middle);
                }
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
        scene = built;
        m_sketchScenes.prepend({sceneKey, scene});
        while (m_sketchScenes.size() > 2)
            m_sketchScenes.removeLast();
    }
    QList<Prim> prims = scene->prims;
    const QList<QVector3D> &all = scene->all;
    if (all.isEmpty())
        return;

    QVector3D eye, forward;
    if (ortho) {
        // Square on, from far off: from the house for the front, from stage
        // left (+X) for the side.
        QVector3D lo = all.first(), hi = lo;
        for (const QVector3D &v : std::as_const(all)) {
            lo = QVector3D(std::min(lo.x(), v.x()), std::min(lo.y(), v.y()), std::min(lo.z(), v.z()));
            hi = QVector3D(std::max(hi.x(), v.x()), std::max(hi.y(), v.y()), std::max(hi.z(), v.z()));
        }
        forward = view == QLatin1String("front") ? QVector3D(0, 1, 0) : QVector3D(-1, 0, 0);
        eye = (lo + hi) / 2 - forward * 1e7f;
    } else {
        sketchCameraFor(area.width() / std::max(1.0, area.height()), &eye, &forward, sketch);
    }
    const QVector3D right = QVector3D::crossProduct(forward, QVector3D(0, 0, 1)).normalized();
    const QVector3D upward = QVector3D::crossProduct(right, forward);
    auto project = [&](const QVector3D &p, double *depth) {
        const QVector3D v = p - eye;
        if (ortho) {
            // The view's own (u, v): across and up, in millimetres.
            if (depth)
                *depth = QVector3D::dotProduct(v, forward);
            return QPointF(QVector3D::dotProduct(p, right), p.z());
        }
        // What is behind the eye is pushed to just in front of it.
        const double d = std::max(50.0, double(QVector3D::dotProduct(v, forward)));
        if (depth)
            *depth = d;
        return QPointF(QVector3D::dotProduct(v, right) / d, -QVector3D::dotProduct(v, upward) / d);
    };

    // Which way each model triangle faces, for its edges.
    QList<signed char> facing(prims.size(), 0);
    QList<QVector3D> normals(prims.size());
    signed char *facingAt = facing.data();
    QVector3D *normalAt = normals.data();
    parallelFor(prims.size(), [&](qsizetype i) {
        const Prim &prim = std::as_const(prims)[i];
        if (!prim.facet)
            return;
        normalAt[i] = QVector3D::crossProduct(prim.points[1] - prim.points[0], prim.points[2] - prim.points[0]).normalized();
        facingAt[i] = QVector3D::dotProduct(normalAt[i], eye - prim.points[0]) > 0 ? 1 : -1;
    });

    // Project, cull the faces turned away, and find how big it all is: on
    // every core, a run of the pieces each.
    auto process = [&](Prim &prim) -> bool {
        if (prim.fold && QVector3D::dotProduct(prim.seenFrom, ortho ? -forward : eye - prim.points[0]) <= 0)
            return false;
        if (prim.border && prim.closed) {
            // A solid's outline shows with its face, toward the eye.
            QVector3D n = prim.faceNormal;
            const QVector3D middle = (prim.points[0] + prim.points[1]) / 2;
            if (QVector3D::dotProduct(n, middle - prim.inside) < 0)
                n = -n;
            // Seen on its edge (a hair off, a wall turned 90.005°): no face, no outline.
            if (QVector3D::dotProduct(n.normalized(), ortho ? -forward : (eye - middle).normalized()) <= 0.002f)
                return false;
        }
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
                return false;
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
            return false; // behind the eye, or against it
        prim.depth = depth / prim.points.size();
        if (prim.edge || prim.border) {
            prim.depth -= 3; // over the faces it bounds
            if (prim.fold)
                prim.depth -= 30; // over the strips either side of its hollow, under the folds nearer
        } else if (prim.facet) {
            QVector3D normal = QVector3D::crossProduct(prim.points[1] - prim.points[0], prim.points[2] - prim.points[0]);
            if (QVector3D::dotProduct(normal, eye - prim.points[0]) < 0)
                normal = -normal;
            prim.fill = inked ? wash(prim.fill, normal) : shade(prim.fill, normal);
        } else if (prim.tube) {
            prim.width = ortho ? prim.diameter : prim.diameter / prim.depth; // in projected units for now
            if (!ortho && prim.hasAxis && prim.axis.z() > eye.z())
                prim.depth = std::max(50.0, double(QVector3D::dotProduct(prim.axis - eye, forward)) + prim.behind);
        } else {
            QVector3D normal = QVector3D::crossProduct(prim.points[1] - prim.points[0], prim.points[2] - prim.points[0]);
            if (normal.length() < 1e-6f)
                return false;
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
                return false;
            // A solid's face seen on its edge, a hair off: a line on paper, not a face.
            if (prim.closed && std::abs(QVector3D::dotProduct(normal.normalized(), ortho ? -forward : (eye - middle).normalized())) <= 0.002f)
                return false;
            if (!facing)
                normal = -normal;
            prim.fill = inked ? wash(prim.fill, normal) : shade(prim.fill, normal);
        }
        return true;
    };
    std::vector<char> kept(size_t(prims.size()), 0);
    Prim *data = prims.data(); // its own copy, once, before the runs share it
    parallelFor(prims.size(), [&](qsizetype i) { kept[size_t(i)] = process(data[i]); });
    QList<Prim> shown;
    shown.reserve(prims.size());
    for (qsizetype i = 0; i < prims.size(); ++i)
        if (kept[size_t(i)])
            shown.append(std::move(prims[i]));
    // A camera's lens: the page's height is its field of view.
    const double k = ortho ? t.m11() : area.height() / 2 / std::tan(qDegreesToRadians(kSketchFov / 2));
    const QPointF offset = area.center();
    // Far to near: their order, not the pieces moved about.
    std::vector<std::pair<double, qsizetype>> order(size_t(shown.size()));
    for (qsizetype i = 0; i < shown.size(); ++i)
        order[size_t(i)] = {-shown[i].depth, i};
    std::stable_sort(order.begin(), order.end(), [](const auto &a, const auto &b) { return a.first < b.first; });

    // Thick ink on the 3D page, as the sketch look's; fine lines on the elevations,
    // the fixtures' and the structure's as heavy as the page has them.
    const double outline = (inked ? 0.3 : 0.12) * dpmm;
    const PageLook *look = ortho ? pageLook() : nullptr;
    const double weights[3] = {outline, outline * (look ? look->fixtureLine : 1), outline * (look ? look->structureLine : 1)};
    const QColor line = inked ? kInk : QColor(Qt::black);
    // On the page, and how far each reaches (its pen's width round it), to
    // leave out of a band what does not touch it.
    std::vector<QRectF> reach(size_t(shown.size()));
    Prim *placed = shown.data();
    parallelFor(shown.size(), [&](qsizetype i) {
        Prim &prim = placed[i];
        QPolygonF shape;
        shape.reserve(prim.shape.size());
        for (const QPointF &p : std::as_const(prim.shape))
            shape.append(ortho ? t.map(p) : p * k + offset);
        prim.shape = shape;
        const double own = weights[std::clamp(prim.part, 0, 2)];
        const double pen = prim.tube ? std::max(0.15 * dpmm, prim.width * k) / 2 + own : own + 0.2 * dpmm;
        reach[size_t(i)] = shape.boundingRect().adjusted(-pen, -pen, pen, pen);
    });
    // A 3D page in black and white: each face its lightness.
    if (!ortho && m_sketchMono)
        for (Prim &prim : shown) {
            const int grey = qGray(prim.fill.rgb());
            prim.fill = QColor(grey, grey, grey, prim.fill.alpha());
        }
    // Far to near, each piece over what is behind it.
    const bool pixels = target && !target->isNull();
    auto paintAll = [&](QPainter &painter, double fromY = -1e18, double toY = 1e18) {
    painter.save();
    painter.setClipRect(area);
    painter.setRenderHint(QPainter::Antialiasing);
    if (inked)
        painter.fillRect(area, kPaper);
    for (const auto &[far, i] : order) {
        const Prim &prim = shown[i];
        const QRectF &r = reach[size_t(i)];
        if (r.bottom() < fromY || r.top() > toY)
            continue;
        const QPolygonF &shape = prim.shape;
        const double outline = weights[std::clamp(prim.part, 0, 2)];
        if (prim.fold) {
            // Lighter and finer than an outline: a fold, not an edge.
            painter.setPen(QPen(QColor(0x5a, 0x5c, 0x62), outline * 0.5, Qt::SolidLine, Qt::RoundCap));
            painter.setBrush(Qt::NoBrush);
            painter.drawLine(shape[0], shape[1]);
            continue;
        }
        if (prim.edge || prim.border) {
            painter.setPen(QPen(line, outline, Qt::SolidLine, Qt::RoundCap));
            painter.setBrush(Qt::NoBrush);
            painter.drawLine(shape[0], shape[1]);
            continue;
        }
        if (prim.facet || prim.tile) {
            if (pixels) {
                // In pixels, filled without smoothing: two side by side leave no
                // seam, and the black edges over them are smoothed anyway.
                painter.setRenderHint(QPainter::Antialiasing, false);
                painter.setPen(Qt::NoPen);
                painter.setBrush(prim.fill);
                painter.drawPolygon(shape);
                painter.setRenderHint(QPainter::Antialiasing, true);
                continue;
            }
            // Its own color round it too, so no seam shows between two.
            painter.setPen(QPen(prim.fill, (prim.tile ? 0.15 : 0.05) * dpmm, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.setBrush(prim.fill);
            painter.drawPolygon(shape);
            continue;
        }
        if (prim.tube) {
            // A tube: its outline, then its color inside.
            const double w = std::max(0.15 * dpmm, prim.width * k);
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(line, w + 2 * outline * (inked ? 0.7 : 1), Qt::SolidLine, Qt::FlatCap));
            painter.drawLine(shape[0], shape[1]);
            painter.setPen(QPen(prim.fill, w, Qt::SolidLine, Qt::FlatCap));
            painter.drawLine(shape[0], shape[1]);
            continue;
        }
        painter.setPen(QPen(line, outline, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(prim.fill);
        painter.drawPolygon(shape);
    }
    painter.restore();
    };
    if (!target || target->isNull()) {
        if (painter)
            paintAll(*painter);
        return;
    }
    // Into the image a band of rows on each core, every band the whole
    // drawing clipped to its rows: the same pixels, drawn at once.
    const int rows = target->height();
    const int bands = std::clamp(int(std::thread::hardware_concurrency()), 1, 12);
    const int step = (rows + bands - 1) / bands;
    uchar *bits = target->bits(); // its own pixels, once, before the bands share them
    const qsizetype stride = target->bytesPerLine();
    std::vector<std::thread> threads;
    for (int top = 0; top < rows; top += step) {
        const int height = std::min(step, rows - top);
        threads.emplace_back([&, top, height] {
            QImage band(bits + top * stride, target->width(), height, stride, target->format());
            QPainter p(&band);
            p.translate(0, -top);
            p.scale(scale, scale);
            paintAll(p, top / scale - 1, (top + height) / scale + 1);
        });
    }
    for (std::thread &thread : threads)
        thread.join();
}

void Plan::paintSketchPage(QPainter &painter, const QRectF &page, double dpmm, int sketch) const {
    painter.save();
    painter.setPen(QPen(Qt::black, 0.35 * dpmm));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(page);
    paintSketch3d(painter, page, dpmm, QStringLiteral("3d"), QTransform(), sketch);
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
                     m_venue); // the venue under the title; the picture says it is 3D
    painter.restore();
}
