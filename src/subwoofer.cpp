// Subwoofers: L-Acoustics and d&b cabinets, side by side and stacked, as a
// box on the plan of role "sub" with a model.
#include "subwoofer.h"

#include "plan.h"

#include <QUuid>
#include <QtMath>

#include <algorithm>
#include <cmath>

const QList<SubModel> &SubModel::all() {
    // Sizes and weights from the makers' pages and data sheets (2026); a d&b
    // cardioid sub's depth is with its rear.
    static const QList<SubModel> models{
        {QStringLiteral("la-k1-sb"), QStringLiteral("L-Acoustics"), QStringLiteral("K1-SB"), 1342, 438, 520, 83, false, 2, 15},
        {QStringLiteral("la-ks28"), QStringLiteral("L-Acoustics"), QStringLiteral("KS28"), 1340, 550, 719, 79, false, 2, 18},
        {QStringLiteral("la-sb28"), QStringLiteral("L-Acoustics"), QStringLiteral("SB28"), 1300, 550, 700, 93, false, 2, 18},
        {QStringLiteral("la-ks21"), QStringLiteral("L-Acoustics"), QStringLiteral("KS21"), 764, 571, 601, 49, false, 1, 21},
        {QStringLiteral("la-sb18"), QStringLiteral("L-Acoustics"), QStringLiteral("SB18"), 750, 553, 707, 52, false, 1, 18},
        {QStringLiteral("db-sl-sub"), QStringLiteral("d&b"), QStringLiteral("SL-SUB"), 1300, 585, 1100, 138, true, 2, 21},
        {QStringLiteral("db-ksl-sub"), QStringLiteral("d&b"), QStringLiteral("KSL-SUB"), 1000, 450, 1020, 82, true, 2, 18},
        {QStringLiteral("db-j-sub"), QStringLiteral("d&b"), QStringLiteral("J-SUB"), 1100, 540, 1062, 106, true, 2, 18},
        {QStringLiteral("db-b22-sub"), QStringLiteral("d&b"), QStringLiteral("B22-SUB"), 1160, 585, 1046, 106, false, 2, 21},
        {QStringLiteral("db-v-sub"), QStringLiteral("d&b"), QStringLiteral("V-SUB"), 700, 606, 728, 64, true, 1, 18},
    };
    return models;
}

const SubModel *SubModel::find(const QString &id) {
    for (const SubModel &m : all())
        if (m.id == id)
            return &m;
    return nullptr;
}

namespace Subwoofer {

bool turned(const Tape &t, int across, int up) {
    const SubModel *m = SubModel::find(t.subModel);
    if (!m || m->cardioid || !t.subCardioid)
        return false;
    // Stacked: the second from the floor of each stack turned back; one high:
    // every third along the row, from the second.
    return t.subStack >= 2 ? up == 1 : across % 3 == 1;
}

SubShape shape(const Tape &t) {
    SubShape s;
    const SubModel *m = SubModel::find(t.subModel);
    if (!m)
        return s;
    const double r = qDegreesToRadians(t.rotation);
    const QVector3D front(std::sin(r), -std::cos(r), 0), across(std::cos(r), std::sin(r), 0), up(0, 0, 1);
    const QPointF c = t.middle();
    const QVector3D middle(c.x(), c.y(), t.base);
    const double w = t.subCount * m->width;
    for (int i = 0; i < t.subCount; ++i) {
        for (int j = 0; j < t.subStack; ++j) {
            const bool back = turned(t, i, j);
            // Its front-top-left corner as it fires, its own axes.
            const QVector3D f = back ? -front : front, x = back ? -across : across;
            const QVector3D centre = middle + across * float(-w / 2 + (i + 0.5) * m->width) + up * float((j + 0.5) * m->height);
            const QVector3D o = centre + f * float(m->depth / 2) - x * float(m->width / 2) + up * float(m->height / 2);
            const QVector3D right = x * float(m->width), down = -up * float(m->height), toBack = -f * float(m->depth);
            s.cabinets.append({{o, o + right, o + right + down, o + down, o + toBack, o + right + toBack, o + right + down + toBack, o + down + toBack}, back});
            s.kg += m->weight;
        }
    }
    return s;
}

void fit(Tape &t) {
    const SubModel *m = SubModel::find(t.subModel);
    if (!m)
        return;
    const QPointF c = t.middle();
    const double halfW = t.subCount * m->width / 2, halfD = m->depth / 2;
    t.a = c - QPointF(halfW, halfD);
    t.b = c + QPointF(halfW, halfD);
    t.points.clear();
    t.tall = t.subStack * m->height;
}

} // namespace Subwoofer

QVariantList Plan::subModels() const {
    QVariantList out;
    for (const SubModel &m : SubModel::all())
        out << QVariantMap{{QStringLiteral("id"), m.id}, {QStringLiteral("maker"), m.maker}, {QStringLiteral("name"), m.name},
                           {QStringLiteral("weight"), m.weight}, {QStringLiteral("width"), m.width},
                           {QStringLiteral("cardioid"), m.cardioid}};
    return out;
}

QString Plan::addSubs(const QString &model, int count, int stack, double x, double y, double rotation) {
    if (!SubModel::find(model))
        return {};
    checkpoint();
    Tape t;
    t.uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
    t.kind = QStringLiteral("box");
    t.role = QStringLiteral("sub");
    t.layer = currentLayer();
    t.rotation = rotation;
    t.a = t.b = QPointF(x, y);
    t.subModel = model;
    t.subCount = std::clamp(count, 1, 64);
    t.subStack = std::clamp(stack, 1, 4);
    Subwoofer::fit(t);
    m_tapes.append(t);
    m_selection = {t.uuid};
    emit selectionChanged();
    commit();
    return t.uuid;
}

QStringList Plan::addSubsOver(const QVariantList &picks, const QString &model, int stack) {
    const SubModel *m = SubModel::find(model);
    if (!m)
        return {};
    // Picks that touch or overlap are one block: a symbol drawn in many lines,
    // or a row of subs drawn as one; apart, a block each.
    QList<QList<QPointF>> groups;
    QList<QRectF> bounds;
    for (const QVariant &pick : picks) {
        QList<QPointF> pts;
        for (const QVariant &v : pick.toList())
            pts << v.toPointF();
        if (pts.isEmpty())
            continue;
        groups << pts;
        bounds << QPolygonF(pts).boundingRect().adjusted(-100, -100, 100, 100);
    }
    for (bool merged = true; merged;) {
        merged = false;
        for (qsizetype i = 0; i < groups.size() && !merged; ++i)
            for (qsizetype j = i + 1; j < groups.size() && !merged; ++j)
                if (bounds[i].intersects(bounds[j])) {
                    groups[i] += groups.takeAt(j);
                    bounds[i] = bounds[i].united(bounds.takeAt(j));
                    merged = true;
                }
    }
    QStringList made;
    for (const QList<QPointF> &pts : groups) {
        if (pts.size() < 2)
            continue;
        QPointF middle;
        double rotation, length, thick;
        LineArray::footprint(pts, &middle, &rotation, &length, &thick);
        // As many as fill its longer side, at least one.
        const int count = std::max(1, int(std::lround(length / m->width)));
        const QString uuid = addSubs(model, count, stack, middle.x(), middle.y(), rotation);
        if (!uuid.isEmpty())
            made << uuid;
    }
    if (!made.isEmpty()) {
        m_selection = made;
        emit selectionChanged();
    }
    return made;
}

void Plan::setSubs(const QString &uuid, const QString &key, const QVariant &value) {
    auto it = std::find_if(m_tapes.begin(), m_tapes.end(), [&](const Tape &t) { return t.uuid == uuid; });
    if (it == m_tapes.end() || !it->isBox() || it->role != QLatin1String("sub"))
        return;
    Tape t = *it;
    if (key == QLatin1String("model")) {
        const QString model = value.toString();
        if (model == t.subModel || (!model.isEmpty() && !SubModel::find(model)))
            return;
        if (model.isEmpty()) {
            t.subModel.clear();
        } else {
            if (t.subModel.isEmpty()) {
                // From a plain volume: as many as fill its width.
                const SubModel *m = SubModel::find(model);
                t.subCount = std::clamp(int(std::lround(t.size().width() / m->width)), 1, 64);
                t.subStack = std::clamp(int(std::lround(t.tall / m->height)), 1, 4);
            }
            t.subModel = model;
        }
    } else if (t.subModel.isEmpty()) {
        return;
    } else if (key == QLatin1String("count")) {
        t.subCount = std::clamp(value.toInt(), 1, 64);
    } else if (key == QLatin1String("stack")) {
        t.subStack = std::clamp(value.toInt(), 1, 4);
    } else if (key == QLatin1String("cardioid")) {
        t.subCardioid = value.toBool();
    } else {
        return;
    }
    checkpoint();
    Subwoofer::fit(t);
    *it = t;
    commit();
}

QVariantMap Plan::subInfo(const QString &uuid, int) const {
    for (const Tape &t : m_tapes) {
        if (t.uuid != uuid || !t.isBox() || t.role != QLatin1String("sub"))
            continue;
        const SubModel *m = SubModel::find(t.subModel);
        if (!m)
            return {{QStringLiteral("model"), QString()}};
        const SubShape s = Subwoofer::shape(t);
        int back = 0;
        for (const SubShape::Cabinet &c : s.cabinets)
            back += c.turned ? 1 : 0;
        return {{QStringLiteral("model"), m->id}, {QStringLiteral("maker"), m->maker}, {QStringLiteral("name"), m->name},
                {QStringLiteral("count"), t.subCount}, {QStringLiteral("stack"), t.subStack},
                {QStringLiteral("cardioid"), t.subCardioid}, {QStringLiteral("cardioidBuiltIn"), m->cardioid},
                {QStringLiteral("flyable"), ArrayModel::find(m->id) != nullptr},
                {QStringLiteral("turned"), back}, {QStringLiteral("cabinets"), s.cabinets.size()},
                {QStringLiteral("kg"), s.kg}, {QStringLiteral("cabinetKg"), m->weight},
                {QStringLiteral("width"), t.subCount * m->width}, {QStringLiteral("depth"), m->depth},
                {QStringLiteral("height"), t.subStack * m->height}};
    }
    return {};
}
