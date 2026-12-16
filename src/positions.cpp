#include "plan.h"

#include <QCoreApplication>
#include <QCollator>
#include <QLocale>

#include "gdtf.h"
#include "library.h"
#include "truss.h"

namespace {
// Two truss pieces meet when an end of one is this close to an end of the other, mm.
constexpr double kMeet = 60;

// Where a piece of truss can meet another: a run's two ends, a corner's node and leg ends.
QList<QVector3D> meetingPoints(const Pipe &p) {
    if (p.isCorner()) {
        QList<QVector3D> out = p.legEnds3d();
        out.append(QVector3D(float(p.a.x()), float(p.a.y()), float(p.height)));
        return out;
    }
    return {QVector3D(float(p.a.x()), float(p.a.y()), float(p.height)),
            QVector3D(float(p.b.x()), float(p.b.y()), float(p.height + p.rise))};
}

QString metres(double mm) {
    return QStringLiteral("+%1 m").arg(mm / 1000.0, 0, 'f', 2);
}
} // namespace

QHash<QString, int> Plan::structureHeads(const QString &joined) const {
    const int n = int(m_pipes.size());
    QList<int> root(n);
    for (int i = 0; i < n; ++i)
        root[i] = i;
    const auto find = [&](int i) {
        while (root[i] != i)
            i = root[i] = root[root[i]];
        return i;
    };
    const auto join = [&](int i, int j) { root[find(i)] = find(j); };
    QList<QList<QVector3D>> points(n);
    for (int i = 0; i < n; ++i)
        if (!m_pipes[i].truss.isEmpty() && !m_pipes[i].isStand())
            points[i] = meetingPoints(m_pipes[i]);
    QHash<QString, int> grouped;
    for (int i = 0; i < n; ++i) {
        const Pipe &p = m_pipes[i];
        // Grouped, at whatever depth: one structure.
        if (const QString g = outerGroup(p.group); !g.isEmpty()) {
            if (const auto it = grouped.constFind(g); it != grouped.cend())
                join(i, *it);
            else
                grouped.insert(g, i);
        }
        for (int j = 0; j < i && !points[i].isEmpty(); ++j) {
            if (points[j].isEmpty() || find(i) == find(j))
                continue;
            bool meet = false;
            for (const QVector3D &a : std::as_const(points[i]))
                for (const QVector3D &b : std::as_const(points[j]))
                    meet = meet || (a - b).lengthSquared() <= kMeet * kMeet;
            if (meet)
                join(i, j);
        }
    }
    // Each structure's head: its first run not named on its own, else its first piece.
    const auto own = [&](const Pipe &p) { return p.ownName && p.uuid != joined; };
    QHash<int, int> head;
    for (int i = 0; i < n; ++i) {
        const Pipe &p = m_pipes[i];
        if (own(p))
            continue;
        const int r = find(i);
        const auto it = head.constFind(r);
        if (it == head.cend() || (m_pipes[*it].isCorner() && !p.isCorner()))
            head.insert(r, i);
    }
    QHash<QString, int> out;
    for (int i = 0; i < n; ++i)
        out.insert(m_pipes[i].uuid, own(m_pipes[i]) ? i : head.value(find(i), i));
    return out;
}

QList<int> Plan::structureOf(const QString &uuid) const {
    const QHash<QString, int> heads = structureHeads();
    const Pipe *self = pipe(uuid);
    QList<int> out;
    if (!self)
        return out;
    // Those going by the same name, none named on its own; one that is, alone.
    const int head = heads.value(uuid);
    for (int i = 0; i < m_pipes.size(); ++i)
        if (m_pipes[i].uuid == uuid || (!self->ownName && !m_pipes[i].ownName && heads.value(m_pipes[i].uuid) == head))
            out.append(i);
    return out;
}

QString Plan::positionName(const Pipe &p) const {
    if (p.ownName)
        return p.name;
    const int head = structureHeads().value(p.uuid, -1);
    return head >= 0 ? m_pipes[head].name : p.name;
}

QList<Plan::Position> Plan::positions() const {
    const QHash<QString, int> heads = structureHeads();
    QList<Position> out;
    QHash<QString, int> byName;
    Position floor;
    floor.name = tr("Floor");
    floor.floor = true;
    struct Span { double lo = 1e18, hi = -1e18; };
    QHash<QString, Span> spans;
    const auto nameOf = [&](const Pipe &p) {
        const int head = heads.value(p.uuid, -1);
        return p.ownName || head < 0 ? p.name : m_pipes[head].name;
    };
    const auto positionOf = [&](const Pipe *p) -> Position & {
        // A stand stands on the floor, unless named on its own.
        if (!p || (p->isStand() && !p->ownName))
            return floor;
        const QString name = nameOf(*p);
        if (!byName.contains(name)) {
            byName.insert(name, int(out.size()));
            out.append(Position{name});
        }
        return out[byName.value(name)];
    };
    const auto add = [](QList<PositionItem> &items, const QString &label, double each) {
        for (PositionItem &item : items)
            if (item.label == label && item.each == each) {
                ++item.count;
                return;
            }
        items.append({label, 1, each});
    };

    QHash<QString, QList<const Pipe *>> trussAt; // a position's truss, for its joints
    QHash<QString, QList<const Pipe *>> pipesAt; // all its pipes, for how low and high it reaches
    for (const Pipe &p : m_pipes) {
        if (!isVisible(p))
            continue;
        Position &at = positionOf(&p);
        if (!p.truss.isEmpty())
            trussAt[at.name].append(&p);
        if (!at.floor && !p.isStand()) {
            pipesAt[at.name].append(&p);
            Span &s = spans[at.name];
            s.lo = std::min({s.lo, p.height, p.height + p.rise});
            s.hi = std::max({s.hi, p.height, p.height + p.rise});
        }
        if (const StandBase *base = p.isStand() ? StandBase::find(p.base) : nullptr) {
            add(at.structure, tr("Stand, %1 base").arg(base->name), base->weight);
        } else if (const TrussModel *model = TrussModel::find(p.truss)) {
            if (p.isCorner()) {
                const TrussModel::Corner *c = model->corner(p.corner, p.ways);
                add(at.structure, QStringLiteral("%1 · %2").arg(model->label(), cornerLabel(p.corner, p.ways)), c ? c->weight : -1);
                continue;
            }
            double built = 0;
            const QList<TrussModel::Section> parts = model->pieces(p.trueLength(), p.parts, &built);
            for (const TrussModel::Section &s : parts)
                add(at.structure, QStringLiteral("%1 · %2 m").arg(model->label(), QLocale().toString(s.length / 1000.0, 'g', 4)), s.weight);
            if (parts.isEmpty())
                add(at.structure, tr("%1 · %2 m, not a standard length").arg(model->label(), QLocale().toString(p.trueLength() / 1000.0, 'f', 2)), -1);
        } else if (!p.isStand()) {
            add(at.structure, tr("Pipe ø 48 · %1 m").arg(QLocale().toString(p.trueLength() / 1000.0, 'f', 2)),
                p.kgPerMeter > 0 ? p.kgPerMeter * p.trueLength() / 1000 : -1);
        }
    }
    // What joins each position's truss: a kit a joint, as its maker sells it.
    for (auto it = trussAt.constBegin(); it != trussAt.constEnd(); ++it) {
        if (!byName.contains(it.key()))
            continue;
        const QHash<QString, int> joints = trussJoints(it.value());
        for (auto j = joints.constBegin(); j != joints.constEnd(); ++j) {
            const TrussModel *model = TrussModel::find(j.key());
            if (!model || j.value() <= 0)
                continue;
            Position &at = out[byName.value(it.key())];
            const QString kit = model->kitText([](const char *t) { return QCoreApplication::translate("Plan", t); });
            const QString label = kit.isEmpty() ? tr("%1 · joint").arg(model->label())
                                                : QStringLiteral("%1 · %2").arg(model->label(), kit);
            for (int n = 0; n < j.value(); ++n)
                add(at.structure, label, model->coupling.weight > 0 ? model->coupling.weight : -1);
        }
    }
    for (const Fixture *f : reportFixtures()) {
        Position &at = positionOf(pipe(f->pipe));
        const GdtfType *t = m_library ? m_library->visual(f->type) : nullptr;
        add(at.fixtures, t ? t->label() : typeLabel(f->type), t && t->weight > 0 ? t->weight : -1);
    }

    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::stable_sort(out.begin(), out.end(), [&](const Position &a, const Position &b) { return collator.compare(a.name, b.name) < 0; });
    if (!floor.fixtures.isEmpty() || !floor.structure.isEmpty())
        out.append(floor);
    for (Position &p : out) {
        if (spans.contains(p.name)) {
            const Span s = spans.value(p.name);
            p.trim = std::abs(s.hi - s.lo) < 5 ? metres(s.lo) : metres(s.lo) + QStringLiteral(" → ") + metres(s.hi);
            // Its outside, lowest and highest, from the stage when there is one.
            const QList<const Pipe *> pipes = pipesAt.value(p.name);
            double lo = 0, hi = 0;
            if (reachOf(pipes, &lo, &hi)) {
                const double stage = stageTopFor(pipes);
                const QString low = QLocale().toString((lo - stage) / 1000, 'f', 2), high = QLocale().toString((hi - stage) / 1000, 'f', 2);
                p.reach = (stage > 0 ? tr("↓%1 ↑%2 m from the stage").arg(low, high) : tr("↓%1 ↑%2 m").arg(low, high));
            }
        }
        for (const PositionItem &i : std::as_const(p.fixtures)) {
            p.fixtureWeight += std::max(0.0, i.each) * i.count;
            p.unknown = p.unknown || i.each < 0;
        }
        for (const PositionItem &i : std::as_const(p.structure)) {
            p.structureWeight += std::max(0.0, i.each) * i.count;
            p.unknown = p.unknown || i.each < 0;
        }
    }
    return out;
}
