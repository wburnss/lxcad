// Line arrays: L-Acoustics and d&b cabinets, hung in a curve from their
// frame, as a box on the plan of role "array" with a model.
#include "linearray.h"
#include "props.h"
#include "subwoofer.h"

#include "plan.h"

#include <QLineF>
#include <QtMath>

#include <algorithm>
#include <cmath>

const QList<ArrayModel> &ArrayModel::all() {
    // Sizes and weights from the makers' pages and spec sheets (2026); frames
    // marked estimated have no published weight to hand: check the rigging plot.
    static const QList<ArrayModel> models = [] {
        const QList<double> k1{0, 0.25, 0.5, 1, 1.5, 2, 3, 4, 5};
        const QList<double> k{0, 0.25, 0.5, 1, 1.5, 2, 3, 4, 5, 7.5, 10};
        const QList<double> k3{0.25, 1, 2, 3, 4, 5, 7.5, 10};
        const QList<double> kara{0, 1, 2, 3, 4, 5, 7.5, 10};
        const QList<double> kiva{0, 1, 2, 3, 4, 5, 7.5, 10, 12.5, 15};
        auto steps = [](int to) {
            QList<double> out;
            for (int i = 0; i <= to; ++i)
                out << i;
            return out;
        };
        const QString la = QStringLiteral("L-Acoustics"), db = QStringLiteral("d&b audiotechnik");
        // A sub flown in a column: its size and weight as it stands (subwoofer.h).
        auto flown = [](const char *id, const QList<double> &angles, const char *frame, double kg, double tall, int most, bool estimated) {
            const SubModel &s = *SubModel::find(QLatin1String(id));
            return ArrayModel{s.id, s.maker, s.name, s.width, s.height, s.depth, s.weight, angles, QLatin1String(frame), kg, tall, most, estimated};
        };
        return QList<ArrayModel>{
            {"la-k1", la, "K1", 1342, 440, 500, 106, k1, "K1-BUMP", 98, 351, 24, false},
            {"la-k2", la, "K2", 1338, 354, 400, 56, k, "K1-BUMP", 98, 351, 24, false},
            {"la-k3", la, "K3", 950, 357, 403, 43, k3, "K3-BUMP", 45, 150, 18, true},
            {"la-kara2", la, "Kara II", 733, 252, 500, 26, kara, "M-BUMP", 22, 150, 24, true},
            {"la-kiva2", la, "Kiva II", 525, 202, 357, 14, kiva, "KIVA-BUMP", 8, 100, 16, true},
            {"db-gsl8", db, "GSL8", 1300, 391, 627, 80, steps(7), "GSL flying frame", 75, 200, 24, true},
            {"db-gsl12", db, "GSL12", 1300, 391, 627, 80, steps(7), "GSL flying frame", 75, 200, 24, true},
            {"db-ksl8", db, "KSL8", 1000, 330, 597, 58, steps(10), "KSL flying frame", 55, 200, 24, true},
            {"db-ksl12", db, "KSL12", 1000, 330, 597, 58, steps(10), "KSL flying frame", 55, 200, 24, true},
            {"db-j8", db, "J8", 1100, 360, 570, 60, steps(7), "J flying frame", 52, 200, 24, true},
            {"db-j12", db, "J12", 1100, 360, 570, 60, steps(7), "J flying frame", 52, 200, 24, true},
            {"db-v8", db, "V8", 700, 310, 460, 34, steps(14), "V flying frame", 25.4, 150, 24, false},
            {"db-v12", db, "V12", 700, 310, 460, 34, steps(14), "V flying frame", 25.4, 150, 24, false},
            {"db-y8", db, "Y8", 630, 257, 375, 20, steps(14), "Y flying frame", 13, 120, 24, true},
            {"db-y12", db, "Y12", 630, 257, 375, 20, steps(14), "Y flying frame", 13, 120, 24, true},
            // Flown subs, as many as their makers' rigging manuals allow under one frame.
            flown("la-k1-sb", {0, 0.5, 1, 1.5, 2, 2.5, 3, 4, 5}, "K1-BUMP", 98, 351, 24, false),
            flown("la-ks28", {0}, "KS28-BUMP", 15.5, 150, 16, false),
            flown("la-sb28", {0}, "BUMPSUB-2", 20, 150, 16, true),
            flown("la-ks21", {0}, "A15-BUMP", 19, 100, 16, false),
            flown("la-sb18", {0}, "M-BUMP", 22, 150, 16, true),
            flown("db-sl-sub", {0, 2}, "GSL flying frame", 73, 200, 14, false), // with its load beam
            flown("db-ksl-sub", {0, 2}, "KSL flying frame", 51.3, 200, 16, false),
            flown("db-j-sub", {0, 2}, "J flying frame", 65, 200, 14, false),
            flown("db-v-sub", {0, 2.5}, "V flying frame", 25.4, 150, 13, false),
        };
    }();
    return models;
}

const ArrayModel *ArrayModel::find(const QString &id) {
    for (const ArrayModel &m : all())
        if (m.id == id)
            return &m;
    return nullptr;
}

bool ArrayModel::isSub() const { return SubModel::find(id) != nullptr; }

namespace LineArray {

bool turned(const Tape &t, int index) {
    const SubModel *m = SubModel::find(t.arrayModel);
    return m && !m->cardioid && t.subCardioid && index % 4 == 2;
}

double allowed(const ArrayModel &m, double degrees) {
    double best = m.angles.value(0), d = 1e9;
    for (double a : m.angles)
        if (std::abs(a - degrees) < d) {
            d = std::abs(a - degrees);
            best = a;
        }
    return best;
}

namespace {

// Its frame and cabinets about where it is hung, its frame's top middle at 0:
// x across, f forward (the way it faces), z up.
struct Local {
    QList<std::array<QVector3D, 8>> boxes; // the frame first
};

Local local(const Tape &t) {
    Local out;
    const ArrayModel *m = ArrayModel::find(t.arrayModel);
    if (!m)
        return out;
    const double w = m->width / 2, h = m->height, d = m->depth, bh = m->frameHeight;
    const double site = qDegreesToRadians(t.arraySite);
    // Turned down by its site about where it is hung.
    auto tilt = [&](double f, double z) { return QPointF(f * std::cos(site) + z * std::sin(site), -f * std::sin(site) + z * std::cos(site)); };
    auto box = [&](const QPointF &tf, const QPointF &bf, const QPointF &tb, const QPointF &bb) {
        std::array<QVector3D, 8> b;
        const QPointF pts[4] = {tilt(tf.x(), tf.y()), tilt(bf.x(), bf.y()), tilt(tb.x(), tb.y()), tilt(bb.x(), bb.y())};
        b[0] = QVector3D(float(-w), float(pts[0].x()), float(pts[0].y()));
        b[1] = QVector3D(float(w), float(pts[0].x()), float(pts[0].y()));
        b[2] = QVector3D(float(w), float(pts[1].x()), float(pts[1].y()));
        b[3] = QVector3D(float(-w), float(pts[1].x()), float(pts[1].y()));
        b[4] = QVector3D(float(-w), float(pts[2].x()), float(pts[2].y()));
        b[5] = QVector3D(float(w), float(pts[2].x()), float(pts[2].y()));
        b[6] = QVector3D(float(w), float(pts[3].x()), float(pts[3].y()));
        b[7] = QVector3D(float(-w), float(pts[3].x()), float(pts[3].y()));
        return b;
    };
    out.boxes.append(box({d / 2, 0}, {d / 2, -bh}, {-d / 2, 0}, {-d / 2, -bh}));
    // Each hinged to the one over it at their fronts, opened at the back by its angle.
    QPointF top(d / 2, -bh);
    double angle = 0;
    for (int i = 0; i < t.arrayCount; ++i) {
        if (i > 0)
            angle += t.arraySplays.value(i - 1);
        const double a = qDegreesToRadians(angle);
        const QPointF forward(std::cos(a), -std::sin(a)), down(-std::sin(a), -std::cos(a));
        const QPointF bottom = top + down * h;
        out.boxes.append(box(top, bottom, top - forward * d, bottom - forward * d));
        top = bottom;
    }
    return out;
}

// The way it faces on the plan, and across it (to its right as one faces it).
void axes(const Tape &t, QPointF *front, QPointF *across) {
    const double r = qDegreesToRadians(t.rotation);
    *front = QPointF(std::sin(r), -std::cos(r));
    *across = QPointF(std::cos(r), std::sin(r));
}

// How far forward its outline seen from above reaches, back and front.
void reach(const Local &l, double *back, double *ahead) {
    *back = 0;
    *ahead = 0;
    bool first = true;
    for (const auto &b : l.boxes)
        for (const QVector3D &p : b) {
            *back = first ? p.y() : std::min(*back, double(p.y()));
            *ahead = first ? p.y() : std::max(*ahead, double(p.y()));
            first = false;
        }
}

} // namespace

QPointF hangPoint(const Tape &t) {
    double back, ahead;
    reach(local(t), &back, &ahead);
    QPointF front, across;
    axes(t, &front, &across);
    return t.middle() - front * ((back + ahead) / 2);
}

void fit(Tape &t, const QPointF &hang) {
    const Local l = local(t);
    const ArrayModel *m = ArrayModel::find(t.arrayModel);
    if (!m || l.boxes.isEmpty())
        return;
    double back, ahead;
    reach(l, &back, &ahead);
    QPointF front, across;
    axes(t, &front, &across);
    const QPointF middle = hang + front * ((back + ahead) / 2);
    // Its outline unturned about its middle, as a box's is.
    const double halfW = m->width / 2, halfD = std::max(10.0, (ahead - back) / 2);
    t.a = middle - QPointF(halfW, halfD);
    t.b = middle + QPointF(halfW, halfD);
    t.points.clear();
    double lowest = 0;
    for (const auto &b : l.boxes)
        for (const QVector3D &p : b)
            lowest = std::min(lowest, double(p.z()));
    t.base = t.arrayTop + lowest;
    t.tall = -lowest;
}

ArrayShape shape(const Tape &t) {
    ArrayShape out;
    const ArrayModel *m = ArrayModel::find(t.arrayModel);
    const Local l = local(t);
    if (!m || l.boxes.isEmpty())
        return out;
    QPointF front, across;
    axes(t, &front, &across);
    const QPointF hang = hangPoint(t);
    auto place = [&](const QVector3D &p) {
        const QPointF xy = hang + across * p.x() + front * p.y();
        return QVector3D(float(xy.x()), float(xy.y()), float(t.arrayTop + p.z()));
    };
    for (int i = 0; i < l.boxes.size(); ++i) {
        ArrayShape::Box b;
        for (int k = 0; k < 8; ++k)
            b[k] = place(l.boxes[i][k]);
        // Turned back in its place: its front where its back would be.
        if (i > 0 && turned(t, i - 1))
            b = {b[5], b[4], b[7], b[6], b[1], b[0], b[3], b[2]};
        if (i == 0)
            out.frame = b;
        else
            out.cabinets.append(b);
    }
    out.pickup = QVector3D(float(hang.x()), float(hang.y()), float(t.arrayTop));
    out.lowest = t.arrayTop;
    for (const auto &b : l.boxes)
        for (const QVector3D &p : b)
            out.lowest = std::min(out.lowest, t.arrayTop + p.z());
    out.kg = m->weight * t.arrayCount + (t.arrayFrameKg >= 0 ? t.arrayFrameKg : m->frameWeight);
    return out;
}

void setUp(Tape &t, const QString &model, int count) {
    const ArrayModel *m = ArrayModel::find(model);
    if (!m)
        return;
    const QPointF hang = t.arrayModel.isEmpty() ? t.middle() : hangPoint(t);
    if (t.arrayModel.isEmpty() && t.arrayTop <= 0)
        t.arrayTop = std::max(3000.0, t.base + t.tall);
    t.arrayModel = model;
    t.arrayCount = std::clamp(count, 1, m->most);
    // A J: straight at the top, opening down its length, as a first guess to be set.
    QList<double> splays;
    for (int i = 0; i + 1 < t.arrayCount; ++i) {
        const double share = t.arrayCount > 2 ? double(i) / (t.arrayCount - 2) : 0;
        // Subs hang straight.
        splays << (m->isSub() ? m->angles.first() : allowed(*m, m->angles.last() * 0.6 * share * share));
    }
    t.arraySplays = splays;
    fit(t, hang);
}

} // namespace LineArray

// ---------------------------------------------------------------- on the plan

#include <QQuaternion>
#include <QUuid>
#include <QVariantMap>

namespace {

QVariantList anglesOf(const ArrayModel &m) {
    QVariantList out;
    for (double a : m.angles)
        out << a;
    return out;
}

// From the plan's axes (X right, Y upstage, Z up) to the 3D scene's (x across, y up, z toward the audience).
QVector3D toScene(const QVector3D &p) { return QVector3D(p.x(), p.z(), -p.y()); }

} // namespace

QVariantList Plan::arrayModels() const {
    QVariantList out;
    for (const ArrayModel &m : ArrayModel::all())
        out << QVariantMap{{QStringLiteral("id"), m.id}, {QStringLiteral("maker"), m.maker}, {QStringLiteral("name"), m.name},
                           {QStringLiteral("weight"), m.weight}, {QStringLiteral("most"), m.most}, {QStringLiteral("angles"), anglesOf(m)},
                           {QStringLiteral("frame"), m.frame}, {QStringLiteral("frameWeight"), m.frameWeight},
                           {QStringLiteral("frameEstimated"), m.frameEstimated}};
    return out;
}

QString Plan::addLineArray(const QString &model, int count, double x, double y, double rotation, double top) {
    if (!ArrayModel::find(model))
        return {};
    checkpoint();
    Tape t;
    t.uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
    t.kind = QStringLiteral("box");
    t.role = QStringLiteral("array");
    t.heightHidden = true;
    t.layer = currentLayer();
    t.rotation = rotation;
    t.a = t.b = QPointF(x, y);
    t.arrayTop = top > 0 ? top : 9000;
    LineArray::setUp(t, model, count);
    m_tapes.append(t);
    m_selection = {t.uuid};
    emit selectionChanged();
    commit();
    return t.uuid;
}

namespace LineArray {
void footprint(const QList<QPointF> &pts, QPointF *middleOut, double *rotation, double *length, double *thick) {
    double longSide = 0, shortSide = 0;
    // The smallest rectangle round them all (a symbol drawn in many lines, say):
    // across its longer side, at its middle, facing the side of it toward the audience.
    QPointF across(1, 0), middle = QPolygonF(pts).boundingRect().center();
    double bestArea = 1e300;
    const QList<QPointF> hull = [&] {
        QList<QPointF> p = pts;
        std::sort(p.begin(), p.end(), [](const QPointF &a, const QPointF &b) { return a.x() < b.x() || (a.x() == b.x() && a.y() < b.y()); });
        QList<QPointF> h;
        auto turn = [](const QPointF &o, const QPointF &a, const QPointF &b) {
            return (a.x() - o.x()) * (b.y() - o.y()) - (a.y() - o.y()) * (b.x() - o.x());
        };
        for (int pass = 0; pass < 2; ++pass) {
            const qsizetype start = h.size();
            for (const QPointF &q : p) {
                while (h.size() >= start + 2 && turn(h[h.size() - 2], h.last(), q) <= 0)
                    h.removeLast();
                h.append(q);
            }
            h.removeLast();
            std::reverse(p.begin(), p.end());
        }
        return h.size() >= 2 ? h : p;
    }();
    for (qsizetype i = 0; i < hull.size(); ++i) {
        const QPointF e = hull[(i + 1) % hull.size()] - hull[i];
        const double len = std::hypot(e.x(), e.y());
        if (len < 1e-6)
            continue;
        const QPointF u = e / len, n(-u.y(), u.x());
        double u0 = 1e300, u1 = -1e300, n0 = 1e300, n1 = -1e300;
        for (const QPointF &q : hull) {
            const double a = QPointF::dotProduct(q, u), b = QPointF::dotProduct(q, n);
            u0 = std::min(u0, a);
            u1 = std::max(u1, a);
            n0 = std::min(n0, b);
            n1 = std::max(n1, b);
        }
        if (const double area = (u1 - u0) * (n1 - n0); area < bestArea - 1e-6) {
            bestArea = area;
            middle = u * ((u0 + u1) / 2) + n * ((n0 + n1) / 2);
            across = u1 - u0 >= n1 - n0 ? u : n;
            longSide = std::max(u1 - u0, n1 - n0);
            shortSide = std::min(u1 - u0, n1 - n0);
        }
    }
    double r = qRadiansToDegrees(std::atan2(across.y(), across.x()));
    // Its front, -Y turned by r, toward -Y.
    if (std::cos(qDegreesToRadians(r)) < 0)
        r += 180;
    r = std::fmod(r + 360, 360);
    if (r > 180)
        r -= 360;
    *middleOut = middle;
    *rotation = r;
    *length = longSide;
    *thick = shortSide;
}
} // namespace LineArray

QString Plan::addLineArrayOver(const QVariantList &points, const QString &model, int count, double top) {
    QList<QPointF> pts;
    for (const QVariant &v : points)
        pts << v.toPointF();
    if (pts.size() < 2)
        return {};
    QPointF middle;
    double r, length, thick;
    LineArray::footprint(pts, &middle, &r, &length, &thick);
    return addLineArray(model, count, middle.x(), middle.y(), r, top);
}
void Plan::setLineArray(const QString &uuid, const QString &key, const QVariant &value) {
    auto it = std::find_if(m_tapes.begin(), m_tapes.end(), [&](const Tape &t) { return t.uuid == uuid; });
    if (it == m_tapes.end() || !it->isBox() || it->role != QLatin1String("array"))
        return;
    Tape t = *it;
    const QPointF hang = t.arrayModel.isEmpty() ? t.middle() : LineArray::hangPoint(t);
    if (key == QLatin1String("model")) {
        const QString model = value.toString();
        if (model.isEmpty()) {
            t.arrayModel.clear();
            t.arraySplays.clear();
            t.arrayCount = 0;
        } else if (!ArrayModel::find(model) || model == t.arrayModel) {
            return;
        } else if (t.arrayModel.isEmpty()) {
            LineArray::setUp(t, model, 8);
        } else {
            // The same angles, as near as its rigging allows; as many as it may take.
            const ArrayModel *m = ArrayModel::find(model);
            // Tops changed for subs: straight.
            if (m->isSub() && !ArrayModel::find(t.arrayModel)->isSub())
                t.arraySplays.fill(m->angles.first());
            t.arrayModel = model;
            t.arrayCount = std::min(t.arrayCount, m->most);
            for (double &a : t.arraySplays)
                a = LineArray::allowed(*m, a);
            while (t.arraySplays.size() + 1 > t.arrayCount && !t.arraySplays.isEmpty())
                t.arraySplays.removeLast();
            t.arrayFrameKg = -1;
        }
    } else if (t.arrayModel.isEmpty()) {
        return;
    } else if (key == QLatin1String("count")) {
        const ArrayModel *m = ArrayModel::find(t.arrayModel);
        const int n = std::clamp(value.toInt(), 1, m->most);
        if (n == t.arrayCount)
            return;
        while (t.arraySplays.size() + 1 < n)
            t.arraySplays << (t.arraySplays.isEmpty() ? m->angles.first() : t.arraySplays.last());
        while (t.arraySplays.size() + 1 > n && !t.arraySplays.isEmpty())
            t.arraySplays.removeLast();
        t.arrayCount = n;
    } else if (key == QLatin1String("site")) {
        t.arraySite = std::clamp(value.toDouble(), -30.0, 30.0);
    } else if (key == QLatin1String("top")) {
        t.arrayTop = std::max(500.0, value.toDouble());
    } else if (key == QLatin1String("cardioid")) {
        t.subCardioid = value.toBool();
    } else if (key == QLatin1String("frameKg")) {
        t.arrayFrameKg = value.toDouble() >= 0 ? value.toDouble() : -1;
    } else {
        return;
    }
    checkpoint();
    LineArray::fit(t, hang);
    *it = t;
    commit();
}

int Plan::flySubs(const QString &uuid, bool fly) {
    auto it = std::find_if(m_tapes.begin(), m_tapes.end(), [&](const Tape &t) { return t.uuid == uuid; });
    if (it == m_tapes.end())
        return 0;
    Tape t = *it;
    int left = 0;
    if (fly) {
        const ArrayModel *m = t.isSubBlock() ? ArrayModel::find(t.subModel) : nullptr;
        if (!m)
            return 0;
        // All its cabinets in one column, as many as its frame takes, hung over
        // the block's middle, clear of the floor.
        const int all = t.subCount * t.subStack, n = std::min(all, m->most);
        left = all - n;
        t.role = QStringLiteral("array");
        t.subModel.clear();
        t.heightHidden = true;
        t.arraySite = 0;
        t.arrayFrameKg = -1;
        t.arrayTop = std::max(9000.0, n * m->height + m->frameHeight + 1000);
        LineArray::setUp(t, m->id, n);
    } else {
        const SubModel *m = t.isLineArray() ? SubModel::find(t.arrayModel) : nullptr;
        if (!m)
            return 0;
        // On the floor under where it hung, stacked as high as makes full stacks.
        const QPointF at = LineArray::hangPoint(t);
        int stack = 4;
        while (t.arrayCount % stack)
            --stack;
        t.role = QStringLiteral("sub");
        t.subModel = m->id;
        t.subStack = stack;
        t.subCount = t.arrayCount / stack;
        t.arrayModel.clear();
        t.arraySplays.clear();
        t.arrayCount = 0;
        t.heightHidden = false;
        t.base = 0;
        t.a = t.b = at;
        Subwoofer::fit(t);
    }
    checkpoint();
    *it = t;
    commit();
    return left;
}

void Plan::setArraySplay(const QString &uuid, int index, double degrees) {
    auto it = std::find_if(m_tapes.begin(), m_tapes.end(), [&](const Tape &t) { return t.uuid == uuid; });
    if (it == m_tapes.end() || !it->isLineArray() || index < 0 || index >= it->arraySplays.size())
        return;
    const double a = LineArray::allowed(*ArrayModel::find(it->arrayModel), degrees);
    if (a == it->arraySplays[index])
        return;
    const QPointF hang = LineArray::hangPoint(*it);
    checkpoint();
    it->arraySplays[index] = a;
    LineArray::fit(*it, hang);
    commit();
}

QString Plan::arrayPipe(const Tape &t) const {
    if (!t.isLineArray())
        return {};
    const QVector3D at = LineArray::shape(t).pickup;
    QString best;
    double bestD = 400;
    for (const Pipe &p : m_pipes) {
        if (p.isStand() || !isVisible(p))
            continue;
        // Seen from above, near its line; under its top, not far under its trim.
        const QLineF line(p.a, p.b);
        const QPointF q(at.x(), at.y());
        double d;
        if (line.length() < 1) {
            d = QLineF(q, p.a).length();
        } else {
            const QPointF u = (p.b - p.a) / line.length();
            const double s = std::clamp(QPointF::dotProduct(q - p.a, u), 0.0, line.length());
            d = QLineF(q, p.a + u * s).length();
        }
        const double trim = p.height + p.rise / 2;
        if (d <= bestD && at.z() <= trim + 2 * p.halfSection() + 50 && at.z() >= trim - 1500) {
            bestD = d;
            best = p.uuid;
        }
    }
    return best;
}

QVariantMap Plan::lineArrayInfo(const QString &uuid, int) const {
    for (const Tape &t : m_tapes) {
        if (t.uuid != uuid || !t.isBox() || t.role != QLatin1String("array"))
            continue;
        const ArrayModel *m = ArrayModel::find(t.arrayModel);
        if (!m)
            return {{QStringLiteral("model"), QString()}};
        const ArrayShape s = LineArray::shape(t);
        QVariantList splays;
        for (double a : t.arraySplays)
            splays << a;
        const QString pipe = arrayPipe(t);
        QString hung;
        for (const Pipe &p : m_pipes)
            if (p.uuid == pipe)
                hung = p.name;
        return {{QStringLiteral("model"), m->id}, {QStringLiteral("maker"), m->maker}, {QStringLiteral("name"), m->name},
                {QStringLiteral("count"), t.arrayCount}, {QStringLiteral("most"), m->most}, {QStringLiteral("splays"), splays},
                {QStringLiteral("angles"), anglesOf(*m)}, {QStringLiteral("site"), t.arraySite}, {QStringLiteral("top"), t.arrayTop},
                {QStringLiteral("bottom"), s.lowest}, {QStringLiteral("length"), t.arrayTop - s.lowest},
                {QStringLiteral("kg"), s.kg}, {QStringLiteral("cabinetKg"), m->weight}, {QStringLiteral("frame"), m->frame},
                {QStringLiteral("frameKg"), t.arrayFrameKg >= 0 ? t.arrayFrameKg : m->frameWeight},
                {QStringLiteral("frameEstimated"), t.arrayFrameKg < 0 && m->frameEstimated},
                {QStringLiteral("sub"), m->isSub()}, {QStringLiteral("cardioid"), t.subCardioid},
                {QStringLiteral("cardioidBuiltIn"), m->isSub() && SubModel::find(m->id)->cardioid},
                {QStringLiteral("hung"), hung}, {QStringLiteral("hungOn"), !pipe.isEmpty()}};
    }
    return {};
}

QVariantList Plan::arrayBoxes(int) const {
    QVariantList out;
    for (const Tape &t : m_tapes) {
        if (!t.isLineArray() || !isVisible(t))
            continue;
        const ArrayShape s = LineArray::shape(t);
        const bool selected = isSelected(t.uuid);
        auto add = [&](const ArrayShape::Box &b, bool frame) {
            // Its own axes from its corners: across, up its front, back.
            const QVector3D across = toScene(b[1] - b[0]), up = toScene(b[0] - b[3]), back = toScene(b[4] - b[0]);
            const QVector3D middle = toScene((b[0] + b[6]) / 2);
            const QQuaternion turn = QQuaternion::fromAxes(across.normalized(), up.normalized(), -back.normalized());
            out << QVariantMap{{QStringLiteral("uuid"), t.uuid}, {QStringLiteral("x"), middle.x()}, {QStringLiteral("y"), middle.y()},
                               {QStringLiteral("z"), middle.z()}, {QStringLiteral("width"), across.length()},
                               {QStringLiteral("height"), up.length()}, {QStringLiteral("depth"), back.length()},
                               {QStringLiteral("orientation"), QVariant::fromValue(turn)}, {QStringLiteral("selected"), selected},
                               {QStringLiteral("frame"), frame}, {QStringLiteral("ownColor"), t.color}};
        };
        add(s.frame, true);
        for (const auto &b : s.cabinets)
            add(b, false);
    }
    return out;
}

QVariantList Plan::detailed(int) const {
    QVariantList out;
    for (const Tape &t : m_tapes)
        if (t.isDetailed() && isVisible(t))
        {
            QVariantMap d{{QStringLiteral("uuid"), t.uuid}, {QStringLiteral("kind"), t.role}, {QStringLiteral("color"), colorOf(t)}, {QStringLiteral("selected"), isSelected(t.uuid)},
                          {QStringLiteral("ownColor"), t.color}};
            // A prop's parts, each its color (its own for its clothes or wood, if given) and finish.
            if (const PropModel *m = t.isProp() ? PropModel::find(t.propModel) : nullptr) {
                QVariantList parts;
                const PropShape &shape = Props::shape(t.propModel);
                // An imported one: each of its looks, its picture on it; its own colour on those that have none.
                for (qsizetype l = 0; l < shape.surfaces.size(); ++l) {
                    if (shape.surfaces[l].triangles.isEmpty())
                        continue;
                    const PropShape::Look &look = shape.looks[l];
                    const bool pictured = !look.image.isEmpty();
                    parts << QVariantMap{{QStringLiteral("part"), QStringLiteral("look%1").arg(l)},
                                         {QStringLiteral("color"), !pictured && !t.color.isEmpty() ? t.color : look.color.name()},
                                         {QStringLiteral("pictured"), pictured}, {QStringLiteral("model"), t.propModel}, {QStringLiteral("look"), int(l)},
                                         {QStringLiteral("average"), !pictured && !t.color.isEmpty() ? t.color : look.average.name()},
                                         {QStringLiteral("roughness"), 0.8}, {QStringLiteral("metalness"), 0.0}};
                }
                for (int i = 0; i < Props::PartCount && shape.surfaces.isEmpty(); ++i) {
                    if (shape.parts[size_t(i)].triangles.isEmpty())
                        continue;
                    const auto [roughness, metalness] = Props::finish(i);
                    parts << QVariantMap{{QStringLiteral("part"), Props::partName(i)},
                                         {QStringLiteral("color"), i == Props::Body && !t.color.isEmpty() ? t.color : m->colors[size_t(i)].name()},
                                         {QStringLiteral("roughness"), roughness}, {QStringLiteral("metalness"), metalness}};
                }
                d.insert(QStringLiteral("parts"), parts);
            }
            out << d;
        }
    return out;
}
