// The rig on its hoists: each structure made into a 3D frame and worked out
// (structure.h), what each hoist holds, and how hard its trusses work.

#include "gdtf.h"
#include "library.h"
#include "plan.h"
#include "structure.h"
#include "truss.h"

#include <QLocale>
#include <QMap>
#include <QUuid>
#include <algorithm>
#include <cmath>

namespace {

double distanceToSegment3d(const QVector3D &p, const QVector3D &a, const QVector3D &b, double *t) {
    const QVector3D ab = b - a;
    const double len2 = QVector3D::dotProduct(ab, ab);
    const double s = len2 > 0 ? std::clamp(double(QVector3D::dotProduct(p - a, ab)) / len2, 0.0, 1.0) : 0;
    if (t)
        *t = s;
    return (a + ab * float(s) - p).length();
}

// How near two ends must be to be one joint, mm.
constexpr double kJoined = 80;
// The longest element: shorter ones follow the bending closely enough.
constexpr double kStep = 500;

} // namespace

const Hoist *Plan::hoist(const QString &uuid) const {
    for (const Hoist &h : m_hoists)
        if (h.uuid == uuid)
            return &h;
    return nullptr;
}

QVector3D Plan::hoistPoint(const Hoist &h) const {
    const Pipe *p = pipe(h.pipe);
    if (!p)
        return {};
    const QVector3D middle(0, 0, float(p->halfSection()));
    if (p->isCorner())
        return p->a3() + middle;
    const QVector3D a = p->a3(), b = p->b3();
    const double length = (b - a).length();
    const double at = std::clamp(h.at, 0.0, length);
    return a + (length > 0 ? (b - a) / float(length) * float(at) : QVector3D()) + middle;
}

QString Plan::addHoist(double x, double y, double tolerance) {
    const QPointF p(x, y);
    const Pipe *best = nullptr;
    double bestDistance = tolerance, bestT = 0;
    for (const Pipe &pipe : m_pipes) {
        if (!isVisible(pipe) || pipe.isStand())
            continue;
        const QLineF line(pipe.a, pipe.b);
        double t = 0, d;
        if (pipe.isCorner()) {
            d = QLineF(p, pipe.a).length();
        } else {
            const QPointF ab = pipe.b - pipe.a;
            const double len2 = QPointF::dotProduct(ab, ab);
            t = len2 > 0 ? std::clamp(QPointF::dotProduct(p - pipe.a, ab) / len2, 0.0, 1.0) : 0;
            d = QLineF(p, pipe.a + ab * t).length();
        }
        if (d <= bestDistance) {
            bestDistance = d;
            best = &pipe;
            bestT = t;
        }
    }
    if (!best)
        return {};
    checkpoint();
    Hoist h;
    h.uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
    h.pipe = best->uuid;
    h.at = best->isCorner() ? 0 : std::round(bestT * best->trueLength());
    int n = 1;
    QStringList names;
    for (const Hoist &other : m_hoists)
        names.append(other.name);
    while (names.contains(tr("Hoist %1").arg(n)))
        ++n;
    h.name = tr("Hoist %1").arg(n);
    m_hoists.append(h);
    m_selection = {h.uuid};
    emit selectionChanged();
    commit();
    return h.uuid;
}

const QList<Plan::StructureLoad> &Plan::structureLoads() const {
    if (m_loadsFor == m_content)
        return m_loads;
    m_loadsFor = m_content;
    m_loads.clear();
    const double g = Structure::kGravity;
    const QHash<QString, int> heads = structureHeads();
    // The structures that have hoists: their pipes by their head.
    QMap<int, QList<int>> structures;
    for (int i = 0; i < m_pipes.size(); ++i) {
        const Pipe &p = m_pipes[i];
        if (!p.isStand() && isVisible(p))
            structures[heads.value(p.uuid, i)].append(i);
    }
    for (auto it = structures.cbegin(); it != structures.cend(); ++it) {
        QSet<QString> uuids;
        for (int i : it.value())
            uuids.insert(m_pipes[i].uuid);
        QList<const Hoist *> hoists;
        for (const Hoist &h : m_hoists)
            if (uuids.contains(h.pipe))
                hoists.append(&h);
        if (hoists.isEmpty())
            continue;
        StructureLoad load;
        load.name = m_pipes[it.key()].name;
        for (int i : it.value())
            load.pipes.append(m_pipes[i].uuid);

        // Its members: each run, each corner's legs, straight from end to end
        // through the middle of its section.
        struct Member {
            QVector3D a, b;
            const Pipe *pipe;
            const TrussModel *model;
            Structure::Section section;
            QVector3D up;
            double perMm = 0; // N/mm, its own weight
            QList<QPair<double, double>> loads; // along it, N
            QList<QPair<double, QString>> hoists;
            QList<double> stations;
            double length() const { return (b - a).length(); }
        };
        QList<Member> members;
        for (int i : it.value()) {
            const Pipe &p = m_pipes[i];
            const TrussModel *model = TrussModel::find(p.truss);
            const Structure::Section section = Structure::sectionOf(model);
            QVector3D along, across, up;
            p.frame(&along, &across, &up);
            const QVector3D middle(0, 0, float(p.halfSection()));
            if (p.isCorner()) {
                const QList<QVector3D> ends = p.legEnds3d();
                double legs = 0;
                for (const QVector3D &e : ends)
                    legs += (e - p.a3()).length();
                const TrussModel::Corner *c = model ? model->corner(p.corner, p.ways) : nullptr;
                double perMm = section.kgPerMeter / 1000 * g;
                if (c && c->weight > 0 && legs > 0)
                    perMm = c->weight * g / legs;
                else
                    load.estimated = true;
                for (const QVector3D &e : ends) {
                    Member m{p.a3() + middle, e + middle, &p, model, section, QVector3D(0, 0, 1), perMm, {}, {}, {}};
                    members.append(m);
                }
                continue;
            }
            Member m{p.a3() + middle, p.b3() + middle, &p, model, section, up, section.kgPerMeter / 1000 * g, {}, {}, {}};
            const double length = m.length();
            if (model) {
                double built = 0;
                const QList<TrussModel::Section> pieces = model->pieces(p.trueLength(), p.parts, &built);
                double kg = 0;
                bool known = !pieces.isEmpty();
                for (const TrussModel::Section &s : pieces) {
                    kg += s.weight;
                    known = known && s.weight > 0;
                }
                if (known && length > 0)
                    m.perMm = kg * g / length;
                else
                    load.estimated = true;
                // Its couplings: a kit at each joint between its lengths, half a kit at each end.
                if (model->coupling.weight > 0) {
                    const QList<double> joints = model->joints(p.trueLength(), p.parts);
                    for (int k = 1; k + 1 < joints.size(); ++k) // its ends are given half below
                        m.loads.append({joints[k], model->coupling.weight * g});
                    m.loads.append({0, model->coupling.weight * g / 2});
                    m.loads.append({length, model->coupling.weight * g / 2});
                }
            } else {
                load.estimated = true; // a pipe: aluminium ø 48.3 × 4 taken
            }
            members.append(m);
        }
        // The fixtures on it, where they hang along their pipe.
        for (const Fixture &f : m_fixtures) {
            if (!uuids.contains(f.pipe) || !isVisible(f))
                continue;
            const GdtfType *type = m_library ? m_library->visual(f.type) : nullptr;
            const double kg = type && type->weight > 0 ? type->weight : 0;
            if (kg <= 0) {
                load.estimated = true;
                continue;
            }
            const QVector3D at(float(f.pos.x()), float(f.pos.y()), float(f.z));
            Member *best = nullptr;
            double bestD = 1e18, bestT = 0;
            for (Member &m : members) {
                if (m.pipe->uuid != f.pipe)
                    continue;
                // Seen from above, unless it stands upright.
                QVector3D a = m.a, b = m.b, p = at;
                const bool upright = QVector2D(b.toVector2D() - a.toVector2D()).length() < 1;
                if (!upright) {
                    a.setZ(0);
                    b.setZ(0);
                    p.setZ(0);
                }
                double t = 0;
                const double d = distanceToSegment3d(p, a, b, &t);
                if (d < bestD) {
                    bestD = d;
                    best = &m;
                    bestT = t;
                }
            }
            if (best)
                best->loads.append({bestT * best->length(), kg * g});
        }
        // The hoists, on their pipe: a corner's at its node.
        for (const Hoist *h : std::as_const(hoists))
            for (Member &m : members)
                if (m.pipe->uuid == h->pipe) {
                    m.hoists.append({m.pipe->isCorner() ? 0 : std::clamp(h->at, 0.0, m.length()), h->uuid});
                    break;
                }
        // Where an end meets another member along it (a run butted onto
        // another's side), that member gets a station there.
        for (int i = 0; i < members.size(); ++i)
            for (const QVector3D &end : {members[i].a, members[i].b})
                for (int j = 0; j < members.size(); ++j) {
                    if (i == j)
                        continue;
                    double t = 0;
                    if (distanceToSegment3d(end, members[j].a, members[j].b, &t) < kJoined)
                        members[j].stations.append(t * members[j].length());
                }

        // The frame: nodes where members meet (within a joint's reach), along
        // each member at its loads and hoists and at least every half metre.
        QList<Structure::Node> nodes;
        QList<Structure::Element> elements;
        QList<const TrussModel *> elementModel;
        QHash<int, QStringList> hoistsAt;
        const auto nodeAt = [&](const QVector3D &p) {
            for (int k = 0; k < nodes.size(); ++k)
                if ((nodes[k].at - p).length() < kJoined)
                    return k;
            nodes.append(Structure::Node{p, false, 0});
            return int(nodes.size() - 1);
        };
        for (Member &m : members) {
            const double length = m.length();
            if (length < 1)
                continue;
            QList<double> at = m.stations;
            at << 0 << length;
            for (const auto &l : std::as_const(m.loads))
                at << std::clamp(l.first, 0.0, length);
            for (const auto &h : std::as_const(m.hoists))
                at << h.first;
            std::sort(at.begin(), at.end());
            QList<double> stations;
            for (double s : std::as_const(at)) {
                if (!stations.isEmpty() && s - stations.last() < 1)
                    continue;
                if (!stations.isEmpty()) {
                    const double gap = s - stations.last();
                    const int steps = int(std::ceil(gap / kStep));
                    const double from = stations.last();
                    for (int k = 1; k < steps; ++k)
                        stations << from + gap * k / steps;
                }
                stations << s;
            }
            const QVector3D dir = (m.b - m.a) / float(length);
            QList<int> ids;
            for (double s : std::as_const(stations))
                ids << nodeAt(m.a + dir * float(s));
            const auto nearest = [&](double s) {
                int best = 0;
                for (int k = 1; k < stations.size(); ++k)
                    if (std::abs(stations[k] - s) < std::abs(stations[best] - s))
                        best = k;
                return ids[best];
            };
            for (const auto &l : std::as_const(m.loads))
                nodes[nearest(l.first)].load += l.second;
            for (const auto &h : std::as_const(m.hoists)) {
                const int k = nearest(h.first);
                nodes[k].support = true;
                hoistsAt[k].append(h.second);
            }
            for (int k = 0; k + 1 < ids.size(); ++k)
                if (ids[k] != ids[k + 1]) {
                    elements.append({ids[k], ids[k + 1], m.section, m.up, m.perMm});
                    elementModel.append(m.model);
                }
        }
        for (const Structure::Node &n : std::as_const(nodes))
            load.kg += n.load / g;
        for (const Structure::Element &e : std::as_const(elements))
            load.kg += e.load * (nodes[e.b].at - nodes[e.a].at).length() / g;

        const Structure::Result r = Structure::solve(nodes, elements);
        load.ok = r.ok;
        switch (r.problem) {
        case Structure::Problem::None: break;
        case Structure::Problem::Empty:
        case Structure::Problem::NoLength: load.error = tr("It has nothing to work out."); break;
        case Structure::Problem::NoHoist: load.error = tr("No hoist holds it."); break;
        case Structure::Problem::OneHoist: load.error = tr("One hoist cannot hold it level."); break;
        case Structure::Problem::Floating: load.error = tr("Part of it hangs on no hoist."); break;
        case Structure::Problem::Tips: load.error = tr("It would tip over: its hoists are in a line, its load off it."); break;
        }
        for (const Hoist *h : std::as_const(hoists)) {
            HoistLoad hl;
            hl.uuid = h->uuid;
            if (r.ok)
                for (auto k = hoistsAt.cbegin(); k != hoistsAt.cend(); ++k)
                    if (k.value().contains(h->uuid)) {
                        hl.kg = r.reactions[k.key()] / g / k.value().size();
                        hl.slack = r.slack[k.key()];
                    }
            load.hoists.append(hl);
        }
        if (r.ok) {
            for (int e = 0; e < elements.size(); ++e) {
                const double moment = r.moment[e] / 1e6, shear = r.shear[e] / 1000;
                load.moment = std::max(load.moment, moment);
                load.shear = std::max(load.shear, shear);
                const TrussModel *model = elementModel[e];
                if (model && model->allowMoment > 0 && moment / model->allowMoment > load.momentRatio) {
                    load.momentRatio = moment / model->allowMoment;
                    load.truss = model->label();
                }
                if (model && model->allowShear > 0)
                    load.shearRatio = std::max(load.shearRatio, shear / model->allowShear);
            }
            for (const QVector3D &d : r.displacement)
                load.sag = std::max(load.sag, double(-d.z()));
        }
        m_loads.append(load);
    }
    return m_loads;
}

QVariantList Plan::loadsInfo() const {
    QVariantList out;
    for (const StructureLoad &s : structureLoads()) {
        QVariantList hoists;
        for (const HoistLoad &h : s.hoists) {
            const Hoist *hoist = this->hoist(h.uuid);
            hoists.append(QVariantMap{{QStringLiteral("uuid"), h.uuid},
                                      {QStringLiteral("name"), hoist ? hoist->name : QString()},
                                      {QStringLiteral("kg"), h.kg},
                                      {QStringLiteral("capacity"), hoist ? hoist->capacity : 0},
                                      {QStringLiteral("slack"), h.slack}});
        }
        out.append(QVariantMap{{QStringLiteral("name"), s.name},
                               {QStringLiteral("pipes"), s.pipes},
                               {QStringLiteral("ok"), s.ok},
                               {QStringLiteral("error"), s.error},
                               {QStringLiteral("kg"), s.kg},
                               {QStringLiteral("estimated"), s.estimated},
                               {QStringLiteral("hoists"), hoists},
                               {QStringLiteral("moment"), s.moment},
                               {QStringLiteral("momentRatio"), s.momentRatio},
                               {QStringLiteral("shear"), s.shear},
                               {QStringLiteral("shearRatio"), s.shearRatio},
                               {QStringLiteral("sag"), s.sag},
                               {QStringLiteral("truss"), s.truss}});
    }
    return out;
}
