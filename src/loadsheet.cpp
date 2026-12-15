// The load calculation sheet: one page a structure on hoists, its frame drawn
// as worked out, its weights, what each hoist holds, its checks and how they
// were reached.
#include "plan.h"
#include "structure.h"
#include "translator.h"
#include "truss.h"

#include <QCoreApplication>
#include <QDate>
#include <QFontMetricsF>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace {
// A chain leaning more than this is flagged: hoists are made to pull straight.
constexpr double kChainLean = 5;
// Moving this far (mm) on its chains to hang still, it is said.
constexpr double kSettle = 20;

QString kg(double v) {
    return QStringLiteral("%1 kg").arg(QLocale().toString(v, 'f', 1));
}

QString number(double v, int decimals) {
    return QLocale().toString(v, 'f', decimals);
}

// Green through orange to red as a piece nears what its truss allows; grey unknown.
QColor ratioColor(double ratio) {
    if (ratio < 0)
        return QColor(120, 120, 120);
    const double r = std::clamp(ratio, 0.0, 1.0);
    return QColor::fromHsvF(float((1 - r) * 0.33), 0.85f, r > 0.9 ? 0.85f : 0.7f);
}
} // namespace

int Plan::loadSheetCount() const {
    return int(structureLoads().size());
}

bool Plan::loadsFrenchCopies() const {
    // Not when the pages are in French already.
    return m_loadsInFrench && tr("Load calculation") == QLatin1String("Load calculation");
}

void Plan::paintLoadSheet(QPainter &painter, const QRectF &page, double dpmm, int sheet) const {
    const QList<StructureLoad> &loads = structureLoads();
    // With French copies, each page and then its copy.
    const int copies = loadsFrenchCopies() ? 2 : 1;
    const int index = sheet / copies;
    const bool french = copies == 2 && sheet % 2 == 1;
    const std::unique_ptr<Translator> frenchCatalog = french ? Translator::fixed(QStringLiteral("fr")) : nullptr;
    // Its strings and its numbers in French there, the rest as the app is.
    const auto tr = [&](const char *text, const char *disambiguation = nullptr, int n = -1) {
        if (!french)
            return QCoreApplication::translate("Plan", text, disambiguation, n);
        QString out = frenchCatalog->translate("Plan", text, disambiguation, n);
        if (out.isEmpty())
            out = QString::fromUtf8(text);
        if (n >= 0)
            out.replace(QLatin1String("%n"), QLocale().toString(n));
        return out;
    };
    const QLocale appLocale;
    if (french)
        QLocale::setDefault(Translator::formatLocale(QStringLiteral("fr")));
    struct Restore {
        QLocale locale;
        bool on;
        ~Restore() {
            if (on)
                QLocale::setDefault(locale);
        }
    } restore{appLocale, french};
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const auto font = [&](double sizeMm, bool bold) {
        QFont f = painter.font();
        f.setPixelSize(std::max(1, int(sizeMm * dpmm)));
        f.setBold(bold);
        return f;
    };
    const int pages = std::max(1, int(loads.size())) * copies;
    // The heading, as the reports'.
    painter.setPen(Qt::black);
    painter.setFont(font(6, true));
    painter.drawText(QRectF(page.left(), page.top(), page.width(), 9 * dpmm), Qt::AlignLeft | Qt::AlignVCenter,
                     m_title.isEmpty() ? displayName() : m_title);
    painter.setFont(font(3, false));
    painter.setPen(Qt::darkGray);
    painter.drawText(QRectF(page.left(), page.top(), page.width(), 9 * dpmm), Qt::AlignRight | Qt::AlignVCenter,
                     tr("Page %1 of %2").arg(sheet + 1).arg(pages));
    painter.drawText(QRectF(page.left(), page.top() + 9 * dpmm, page.width(), 6 * dpmm), Qt::AlignRight | Qt::AlignVCenter,
                     QLocale().toString(QDate::currentDate(), QLocale::ShortFormat));
    painter.setPen(Qt::black);
    painter.setFont(font(4.2, false));
    if (index < 0 || index >= loads.size()) {
        painter.drawText(QRectF(page.left(), page.top() + 9 * dpmm, page.width(), 6 * dpmm), Qt::AlignLeft | Qt::AlignVCenter,
                         tr("Load calculation"));
        painter.setFont(font(3.5, false));
        painter.drawText(page.adjusted(0, 24 * dpmm, 0, 0), Qt::AlignLeft | Qt::AlignTop,
                         tr("No truss hangs on hoists yet: hang some (H) to have it worked out here."));
        painter.restore();
        return;
    }
    const StructureLoad &s = loads[index];
    painter.drawText(QRectF(page.left(), page.top() + 9 * dpmm, page.width() * 0.8, 6 * dpmm), Qt::AlignLeft | Qt::AlignVCenter,
                     tr("Load calculation · %1").arg(s.name));

    const double top = page.top() + 19 * dpmm, bottom = page.bottom() - 7 * dpmm;
    const QRectF drawing(page.left(), top, page.width() * 0.56, bottom - top);
    const QRectF text(drawing.right() + 6 * dpmm, top, page.right() - drawing.right() - 6 * dpmm, bottom - top);

    // ---- The frame, from above and from the side it shows most of.
    QList<QVector3D> all;
    for (const LoadSegment &g : s.segments)
        all << g.a << g.b;
    for (const HoistLoad &h : s.hoists)
        all << h.at;
    double xSpan = 0, ySpan = 0;
    if (!all.isEmpty()) {
        double x0 = 1e18, x1 = -1e18, y0 = 1e18, y1 = -1e18;
        for (const QVector3D &p : std::as_const(all)) {
            x0 = std::min(x0, double(p.x()));
            x1 = std::max(x1, double(p.x()));
            y0 = std::min(y0, double(p.y()));
            y1 = std::max(y1, double(p.y()));
        }
        xSpan = x1 - x0;
        ySpan = y1 - y0;
    }
    // Above, full width; under it the front and the side, half each.
    const QList<QPair<QString, QString>> views = {{QStringLiteral("top"), tr("Seen from above")},
                                                  {QStringLiteral("front"), tr("Seen from the front")},
                                                  {QStringLiteral("side"), tr("Seen from the side")}};
    Q_UNUSED(xSpan)
    Q_UNUSED(ySpan)
    const double gap = 5 * dpmm;
    const double viewHeight = (drawing.height() - gap - 8 * dpmm) / 2;
    for (int v = 0; v < views.size(); ++v) {
        const QString &view = views[v].first;
        const double half = (drawing.width() - gap) / 2;
        const QRectF box = v == 0 ? QRectF(drawing.left(), drawing.top(), drawing.width(), viewHeight)
                                  : QRectF(drawing.left() + (v - 1) * (half + gap), drawing.top() + viewHeight + gap, half, viewHeight);
        painter.setPen(QPen(QColor(200, 200, 200), 0.2 * dpmm));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(box);
        painter.setPen(Qt::darkGray);
        painter.setFont(font(3, true));
        painter.drawText(box.adjusted(2 * dpmm, 1.5 * dpmm, 0, 0), Qt::AlignLeft | Qt::AlignTop, views[v].second);
        if (all.isEmpty())
            continue;
        // Fitted, the same scale both ways; page y down.
        QRectF bounds;
        for (const QVector3D &p : std::as_const(all)) {
            const QPointF q = project(view, p);
            bounds = bounds.isNull() ? QRectF(q, QSizeF(0.001, 0.001)) : bounds.united(QRectF(q, QSizeF(0.001, 0.001)));
        }
        const QRectF inner = box.adjusted(18 * dpmm, 12 * dpmm, -18 * dpmm, -10 * dpmm);
        const double scale = std::min(inner.width() / std::max(bounds.width(), 500.0), inner.height() / std::max(bounds.height(), 500.0));
        const QPointF mid = bounds.center();
        const auto at = [&](const QVector3D &p) {
            const QPointF q = project(view, p);
            return QPointF(inner.center().x() + (q.x() - mid.x()) * scale, inner.center().y() - (q.y() - mid.y()) * scale);
        };
        // The pieces, coloured by how hard they bend.
        for (const LoadSegment &g : s.segments) {
            painter.setPen(QPen(ratioColor(g.ratio), 0.9 * dpmm, Qt::SolidLine, Qt::RoundCap));
            painter.drawLine(at(g.a), at(g.b));
        }
        // The fixtures.
        painter.setPen(Qt::NoPen);
        painter.setBrush(Qt::black);
        for (const PointLoad &p : s.points)
            painter.drawEllipse(at(p.at), 0.7 * dpmm, 0.7 * dpmm);
        // Its largest moment.
        if (s.moment > 0) {
            const QPointF m = at(s.momentAt);
            painter.setPen(QPen(Qt::black, 0.25 * dpmm));
            painter.setBrush(Qt::NoBrush);
            painter.drawEllipse(m, 2 * dpmm, 2 * dpmm);
            painter.setFont(font(2.6, true));
            painter.drawText(QRectF(m.x() - 15 * dpmm, m.y() + 2.2 * dpmm, 30 * dpmm, 4 * dpmm), Qt::AlignCenter, tr("M max"));
        }
        // The hoists, with what each holds; those one behind the other as one.
        QList<QPair<QPointF, QList<const HoistLoad *>>> spots;
        for (const HoistLoad &h : s.hoists) {
            const QPointF c = at(h.at);
            auto it = std::find_if(spots.begin(), spots.end(), [&](const auto &spot) { return QLineF(spot.first, c).length() < 6 * dpmm; });
            if (it == spots.end())
                spots.append({c, {&h}});
            else
                it->second.append(&h);
        }
        // Each chain, a way towards where it is hung, dashed.
        for (const HoistLoad &h : s.hoists) {
            const Hoist *hoist = this->hoist(h.uuid);
            if (!hoist)
                continue;
            const QPointF from = at(h.at), to = at(hoist->anchor);
            QPointF d = to - from;
            const double length = std::hypot(d.x(), d.y());
            if (length < 0.5 * dpmm)
                continue; // seen end on, from above when plumb
            d *= std::min(length, 14 * dpmm) / length;
            painter.setPen(QPen(h.angle > kChainLean ? QColor(200, 30, 30) : QColor(70, 70, 70), 0.3 * dpmm, Qt::DashLine));
            painter.drawLine(from, from + d);
        }
        QList<QRectF> taken;
        for (const auto &spot : std::as_const(spots)) {
            const QPointF c = spot.first;
            bool over = false, slack = true;
            QStringList label;
            for (const HoistLoad *h : spot.second) {
                const Hoist *hoist = this->hoist(h->uuid);
                over = over || (hoist && h->kg > hoist->capacity);
                slack = slack && h->slack;
                label << (hoist ? hoist->name : QString()) + QStringLiteral("  ") + (h->slack ? tr("slack") : kg(h->kg));
            }
            const QColor ink = over ? QColor(200, 30, 30) : Qt::black;
            painter.setPen(QPen(ink, 0.35 * dpmm, slack ? Qt::DashLine : Qt::SolidLine));
            painter.setBrush(Qt::white);
            const double r = 2.2 * dpmm;
            painter.drawEllipse(c, r, r);
            painter.drawLine(c + QPointF(-r * 0.7, -r * 0.7), c + QPointF(r * 0.7, r * 0.7));
            painter.drawLine(c + QPointF(-r * 0.7, r * 0.7), c + QPointF(r * 0.7, -r * 0.7));
            painter.setFont(font(2.6, true));
            const double h = label.size() * 3.4 * dpmm;
            // Outward: on the right of those right of the middle, on the left of the rest.
            const bool right = c.x() >= box.center().x();
            const double w = 34 * dpmm;
            QRectF l(right ? std::min(c.x() + r + 0.8 * dpmm, box.right() - w) : std::max(c.x() - r - 0.8 * dpmm - w, box.left() + 1 * dpmm),
                     c.y() - r - h, w, h);
            for (int round = 0; round < 20; ++round) {
                bool moved = false;
                for (const QRectF &o : std::as_const(taken))
                    if (o.intersects(l)) {
                        l.moveBottom(o.top() - 0.3 * dpmm);
                        moved = true;
                    }
                if (!moved)
                    break;
            }
            taken.append(l);
            const int align = (right ? Qt::AlignLeft : Qt::AlignRight) | Qt::AlignBottom;
            const QString text = label.join(QLatin1Char('\n'));
            painter.fillRect(painter.boundingRect(l, align, text).adjusted(-0.4 * dpmm, 0, 0.4 * dpmm, 0), QColor(255, 255, 255, 215));
            painter.setPen(ink);
            painter.drawText(l, align, text);
        }
        // A metre, to scale.
        const double metre = 1000 * scale;
        const QPointF bar(box.left() + 4 * dpmm, box.bottom() - 4 * dpmm);
        painter.setPen(QPen(Qt::black, 0.3 * dpmm));
        painter.drawLine(bar, bar + QPointF(metre, 0));
        painter.drawLine(bar + QPointF(0, -1 * dpmm), bar + QPointF(0, 1 * dpmm));
        painter.drawLine(bar + QPointF(metre, -1 * dpmm), bar + QPointF(metre, 1 * dpmm));
        painter.setFont(font(2.5, false));
        painter.drawText(QRectF(bar.x() + metre + 1.5 * dpmm, bar.y() - 2 * dpmm, 20 * dpmm, 4 * dpmm), Qt::AlignLeft | Qt::AlignVCenter,
                         QStringLiteral("1 m"));
    }
    // The colours' key, under the views.
    {
        const double y = drawing.bottom() - 6 * dpmm;
        painter.setFont(font(2.6, false));
        painter.setPen(Qt::black);
        const QString key = tr("Bending, of what its truss allows:");
        const double w = QFontMetricsF(painter.font()).horizontalAdvance(key);
        painter.drawText(QRectF(drawing.left(), y, w + 2 * dpmm, 5 * dpmm), Qt::AlignLeft | Qt::AlignVCenter, key);
        double x = drawing.left() + w + 3 * dpmm;
        for (const double r : {0.0, 0.25, 0.5, 0.75, 1.0}) {
            painter.setPen(QPen(ratioColor(r), 1.2 * dpmm, Qt::SolidLine, Qt::FlatCap));
            painter.drawLine(QPointF(x, y + 2.5 * dpmm), QPointF(x + 6 * dpmm, y + 2.5 * dpmm));
            painter.setPen(Qt::black);
            painter.drawText(QRectF(x + 6.5 * dpmm, y, 10 * dpmm, 5 * dpmm), Qt::AlignLeft | Qt::AlignVCenter,
                             QStringLiteral("%1 %").arg(qRound(r * 100)));
            x += 17 * dpmm;
        }
        painter.setPen(QPen(ratioColor(-1), 1.2 * dpmm, Qt::SolidLine, Qt::FlatCap));
        painter.drawLine(QPointF(x, y + 2.5 * dpmm), QPointF(x + 6 * dpmm, y + 2.5 * dpmm));
        painter.setPen(Qt::black);
        painter.drawText(QRectF(x + 6.5 * dpmm, y, 40 * dpmm, 5 * dpmm), Qt::AlignLeft | Qt::AlignVCenter, tr("no limit published"));
        painter.setBrush(Qt::black);
        painter.setPen(Qt::NoPen);
        x += 40 * dpmm;
        painter.drawEllipse(QPointF(x, y + 2.5 * dpmm), 0.7 * dpmm, 0.7 * dpmm);
        painter.setPen(Qt::black);
        painter.drawText(QRectF(x + 2 * dpmm, y, 30 * dpmm, 5 * dpmm), Qt::AlignLeft | Qt::AlignVCenter, tr("a fixture"));
    }

    // ---- The figures, down the right.
    double y = text.top();
    const double row = 4.4 * dpmm;
    const auto heading = [&](const QString &t) {
        y += 1.5 * dpmm;
        painter.setFont(font(3.3, true));
        painter.setPen(Qt::black);
        painter.drawText(QRectF(text.left(), y, text.width(), row * 1.1), Qt::AlignLeft | Qt::AlignVCenter, t);
        y += row * 1.1;
        painter.setPen(QPen(Qt::black, 0.2 * dpmm));
        painter.drawLine(QPointF(text.left(), y), QPointF(text.right(), y));
        y += 0.8 * dpmm;
    };
    const auto line = [&](const QString &left, const QString &right, bool bold = false, const QColor &ink = Qt::black) {
        painter.setFont(font(2.9, bold));
        painter.setPen(ink);
        painter.drawText(QRectF(text.left(), y, text.width() * 0.72, row), Qt::AlignLeft | Qt::AlignVCenter, left);
        painter.drawText(QRectF(text.left(), y, text.width(), row), Qt::AlignRight | Qt::AlignVCenter, right);
        y += row;
    };
    const auto para = [&](const QString &t, double size = 2.6, const QColor &ink = Qt::black) {
        painter.setFont(font(size, false));
        painter.setPen(ink);
        const QRectF r = painter.boundingRect(QRectF(text.left(), y, text.width(), 1000 * dpmm), Qt::TextWordWrap, t);
        painter.drawText(QRectF(text.left(), y, text.width(), r.height()), Qt::TextWordWrap, t);
        y += r.height() + 0.8 * dpmm;
    };
    const double g = Structure::kGravity;

    heading(tr("Weights"));
    line(tr("Truss lengths"), kg(s.trussKg));
    if (s.cornerKg > 0)
        line(tr("Corners"), kg(s.cornerKg));
    if (s.couplingKg > 0)
        line(tr("Couplings"), kg(s.couplingKg));
    line(tr("Fixtures (%1)").arg(s.fixtures), kg(s.fixtureKg));
    if (s.unweighed > 0)
        line(tr("%n fixtures without a weight, not counted", nullptr, s.unweighed), QString(), false, QColor(200, 30, 30));
    line(tr("W, all it weighs"), QStringLiteral("%1 = %2 kN").arg(kg(s.kg), number(s.kg * g / 1000, 2)), true);

    heading(tr("Hoists"));
    double held = 0;
    for (const HoistLoad &h : s.hoists) {
        const Hoist *hoist = this->hoist(h.uuid);
        if (!hoist)
            continue;
        held += h.kg * std::cos(qDegreesToRadians(h.angle));
        const bool over = h.kg > hoist->capacity;
        line(hoist->name,
             h.slack ? tr("slack: it would have to push")
                     : tr("R = %1 · %2 % of %3").arg(kg(h.kg), QLocale().toString(qRound(h.kg / std::max(1.0, hoist->capacity) * 100)),
                                                    QStringLiteral("%1 kg").arg(QLocale().toString(qRound(hoist->capacity)))),
             over, over ? QColor(200, 30, 30) : QColor(Qt::black));
        // A leaning chain: by how much, and its pull sideways.
        if (!h.slack && h.angle >= 0.5)
            line(tr("  chain %1° off plumb · sideways %2").arg(number(h.angle, 1), kg(h.sideKg)), QString(), false,
                 h.angle > kChainLean ? QColor(200, 30, 30) : QColor(Qt::black));
    }
    if (s.ok)
        line(tr("ΣR·cos θ, against W"), QStringLiteral("%1 = %2").arg(kg(held), kg(s.kg)), true);

    if (!s.ok) {
        heading(tr("Not worked out"));
        // Said in the app's language; in French on the copy when it was the English.
        QString error = s.error;
        if (french) {
            const QString again = frenchCatalog->translate("Plan", s.error.toUtf8().constData());
            if (!again.isEmpty())
                error = again;
        }
        para(error, 3, QColor(200, 30, 30));
    } else {
        heading(tr("Truss"));
        const auto share = [](double ratio) { return ratio < 0 ? QString() : QStringLiteral(" · %1 %").arg(qRound(ratio * 100)); };
        line(tr("Largest bending moment M"), QStringLiteral("%1 kN·m").arg(number(s.moment, 2)), true);
        if (s.allowMoment > 0)
            line(tr("  allowed in %1").arg(s.truss), QStringLiteral("%1 kN·m%2").arg(number(s.allowMoment, 1), share(s.momentRatio)), false,
                 s.momentRatio > 1 ? QColor(200, 30, 30) : QColor(Qt::black));
        else
            line(tr("  allowed"), tr("no limit published"));
        line(tr("Largest shear V"), QStringLiteral("%1 kN").arg(number(s.shear, 2)), true);
        if (s.allowShear > 0)
            line(tr("  allowed"), QStringLiteral("%1 kN%2").arg(number(s.allowShear, 1), share(s.shearRatio)), false,
                 s.shearRatio > 1 ? QColor(200, 30, 30) : QColor(Qt::black));
        line(tr("Largest sag"), QStringLiteral("%1 mm").arg(number(s.sag, 1)), true);
        if (s.settle >= kSettle)
            line(tr("It settles %1 mm off where it is drawn, on its chains").arg(number(s.settle, 0)), QString(), false,
                 QColor(200, 30, 30));
        line(tr("Largest axial force N"),
             s.axial >= 0 ? tr("%1 kN, pulled").arg(number(s.axial, 2)) : tr("%1 kN, pushed").arg(number(-s.axial, 2)), true);
        if (std::abs(s.axial) >= 0.1)
            line(tr("  from leaning chains; not checked against a maker's limit"), QString());
        // The series in it, as they were taken.
        QStringList seen;
        for (const QString &uuid : s.pipes) {
            const Pipe *p = pipe(uuid);
            const TrussModel *t = p ? TrussModel::find(p->truss) : nullptr;
            const QString id = t ? t->id : QString();
            if (seen.contains(id))
                continue;
            seen.append(id);
            const Structure::Section c = Structure::sectionOf(t);
            line(t ? t->label() : tr("Pipe ø 48.3 × 4"),
                 tr("%1 kg/m · EI %2 kN·m² · GA %3 kN").arg(number(c.kgPerMeter, 1), number(c.EIy / 1e9, 0), number(c.GAz / 1000, 0)));
        }
    }

    heading(tr("How it is worked out"));
    const QStringList steps = {
        tr("1. Weight. W = lengths (the maker's published weights) + corners + couplings + fixtures (their GDTF weight); "
           "each as a force F = m·g, g = 9.81 m/s². A corner without a published weight takes its series' weight a metre."),
        tr("2. Frame. Each truss is a beam through the middle of its section, in 3D as it hangs, sloped or not, cut at most every 0.5 m; "
           "pieces bolted end to end, crossing or laid on one another are joined where they meet. Six movements a node; K·u = F is solved for u."),
        tr("3. Stiffness, from each series' chords and lacing (aluminium, E = 70 000 MPa, G = 26 300 MPa): "
           "EI = E·ΣA·d² of its chords; shear GA = E·A·sin²α·cos α of its diagonals (Timoshenko beam); torsion GJ = 4·G·Ω² / ∮ds/t."),
        tr("4. A hoist's chain pulls along itself, towards where it is hung (its anchor, fixed): R along the chain, R·cos θ up, "
           "R·sin θ sideways, θ its angle off plumb. Across, a chain only hangs (a pendulum, its pull back R/L). Leaning chains pull "
           "the truss apart or push it together between them (N), and each takes more than its share: R = V / cos θ."),
        tr("5. A chain cannot push: a hoist that would have to (R < 0) goes slack, and the frame is worked out again without it. "
           "ΣR·cos θ = W."),
        tr("6. Bending in each piece: M = the larger of its ends' and its middle's (+ q·L²/8), against what the maker's load table allows: "
           "M allowed = the least over its 4 to 10 m spans of max(P·L/4, q·L²/8) + w·L/8, its own weight w included. Shear the same way."),
        tr("Not taken in: the hoists' and chains' own weight, a dynamic factor for hoisting, wind, people on the truss. "
           "A guide to be checked by a qualified rigger, not a certificate."),
    };
    for (const QString &t : steps)
        para(t, 2.45, t == steps.last() ? QColor(110, 110, 110) : QColor(Qt::black));

    painter.setFont(font(2.6, false));
    painter.setPen(Qt::gray);
    if (s.estimated)
        painter.drawText(QRectF(page.left(), page.bottom() - 5 * dpmm, page.width() * 0.8, 5 * dpmm), Qt::AlignLeft | Qt::AlignVCenter,
                         tr("Some weights are estimated: a corner, a pipe or a fixture without a published one."));
    painter.drawText(QRectF(page.left(), page.bottom() - 5 * dpmm, page.width(), 5 * dpmm), Qt::AlignRight | Qt::AlignVCenter,
                     QStringLiteral("LXCAD"));
    painter.restore();
}
