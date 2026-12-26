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
// A page's words: the app's, or French on a French copy.
class PageWords {
public:
    explicit PageWords(bool french) : m_french(french ? Translator::fixed(QStringLiteral("fr")) : nullptr) {}
    QString operator()(const char *text, const char *disambiguation = nullptr, int n = -1) const {
        if (!m_french)
            return QCoreApplication::translate("Plan", text, disambiguation, n);
        QString out = m_french->translate("Plan", text, disambiguation, n);
        if (out.isEmpty())
            out = QString::fromUtf8(text);
        if (n >= 0)
            out.replace(QLatin1String("%n"), QLocale().toString(n));
        return out;
    }
    // Something said already in the app's language: in French when it was the English.
    QString again(const QString &said) const {
        if (!m_french)
            return said;
        const QString out = m_french->translate("Plan", said.toUtf8().constData());
        return out.isEmpty() ? said : out;
    }

private:
    std::unique_ptr<Translator> m_french;
};

// Text down a column: headings, lines with a figure on the right, paragraphs, tables.
struct Column {
    QPainter &painter;
    double dpmm;
    QRectF area;
    double y;
    QFont font(double sizeMm, bool bold) const {
        QFont f = painter.font();
        f.setPixelSize(std::max(1, int(sizeMm * dpmm)));
        f.setBold(bold);
        return f;
    }
    void heading(const QString &t) {
        y += 1.5 * dpmm;
        painter.setFont(font(3.3, true));
        painter.setPen(Qt::black);
        painter.drawText(QRectF(area.left(), y, area.width(), 4.8 * dpmm), Qt::AlignLeft | Qt::AlignVCenter, t);
        y += 4.8 * dpmm;
        painter.setPen(QPen(Qt::black, 0.2 * dpmm));
        painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        y += 0.8 * dpmm;
    }
    void para(const QString &t, double size = 2.5, const QColor &ink = Qt::black) {
        painter.setFont(font(size, false));
        painter.setPen(ink);
        const QRectF r = painter.boundingRect(QRectF(area.left(), y, area.width(), 1000 * dpmm), Qt::TextWordWrap, t);
        painter.drawText(QRectF(area.left(), y, area.width(), r.height()), Qt::TextWordWrap, t);
        y += r.height() + 1.0 * dpmm;
    }
    // A row of cells: the first left, the rest right; shares of the width.
    void row(const QStringList &cells, const QList<double> &shares, bool bold = false, const QColor &ink = Qt::black) {
        painter.setFont(font(2.5, bold));
        painter.setPen(ink);
        double x = area.left();
        for (int i = 0; i < cells.size() && i < shares.size(); ++i) {
            const double w = shares[i] * area.width();
            const QRectF r(x + 0.6 * dpmm, y, w - 1.2 * dpmm, 4 * dpmm);
            painter.drawText(r, (i == 0 ? Qt::AlignLeft : Qt::AlignRight) | Qt::AlignVCenter,
                             QFontMetricsF(painter.font()).elidedText(cells[i], Qt::ElideRight, r.width()));
            x += w;
        }
        y += 4 * dpmm;
        if (bold) {
            painter.setPen(QPen(QColor(150, 150, 150), 0.15 * dpmm));
            painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        }
    }
};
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
    // Each structure on two pages, its results then its method; with French
    // copies, both and then both again in French.
    const int copies = loadsFrenchCopies() ? 2 : 1;
    const int per = 2 * copies;
    const int index = sheet / per;
    const bool french = copies == 2 && sheet % per >= 2;
    const bool methodPage = sheet % 2 == 1;
    // Its strings and its numbers in French there, the rest as the app is.
    const PageWords tr = PageWords(french);
    // A plain pipe as taken: ø 48.3 × 4, or as thick as its given weight says.
    const auto pipeLabel = [&](double given) {
        return given > 0 ? tr("Pipe ø 48.3 × %1").arg(number(Structure::pipeWall(given), 1))
                         : tr("Pipe ø 48.3 × 4");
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
    const int pages = loads.isEmpty() ? 1 : int(loads.size()) * per;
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
                     (methodPage ? tr("Load calculation, method · %1") : tr("Load calculation · %1")).arg(s.name));
    if (methodPage) {
        paintLoadMethod(painter, page, dpmm, s, french);
        painter.restore();
        return;
    }

    const double top = page.top() + 19 * dpmm, bottom = page.bottom() - 7 * dpmm;
    const QRectF drawing(page.left(), top, page.width() * 0.56, bottom - top);
    const QRectF text(drawing.right() + 6 * dpmm, top, page.right() - drawing.right() - 6 * dpmm, bottom - top);

    // ---- The frame, from above and from the side it shows most of.
    // As drawn, and as it hangs still with its bending made larger to be seen.
    const bool simulated = s.ok && !s.hungNodes.isEmpty();
    double biggestBend = 0;
    for (const QVector3D &d : s.bend)
        biggestBend = std::max(biggestBend, double(d.length()));
    QList<QVector3D> all;
    for (const LoadSegment &g : s.segments)
        all << g.a << g.b;
    for (const HoistLoad &h : s.hoists)
        all << h.at;
    if (simulated)
        all << s.hungNodes;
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
    const double viewHeight = (drawing.height() - gap - 12 * dpmm) / 2;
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
        // Its bending made larger so its largest shows some 4 mm on paper: 1, 2, 5, 10, 20…
        double amplify = 1;
        if (simulated && biggestBend * scale > 0)
            for (const double step : {1.0, 2.0, 5.0, 10.0, 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0})
                if (biggestBend * scale * step <= 4 * dpmm)
                    amplify = step;
        const auto node = [&](int k, const QVector3D &fallback) {
            if (!simulated || k < 0 || k >= s.hungNodes.size())
                return fallback;
            return s.hungNodes[k] + s.bend.value(k) * float(amplify);
        };
        // As drawn: thin, dashed, under it.
        if (simulated) {
            painter.setPen(QPen(QColor(160, 160, 160), 0.25 * dpmm, Qt::DashLine, Qt::RoundCap));
            for (const LoadSegment &g : s.segments)
                painter.drawLine(at(g.a), at(g.b));
        }
        // As it hangs still, bent: coloured by how hard it bends.
        for (const LoadSegment &g : s.segments) {
            painter.setPen(QPen(ratioColor(g.ratio), 0.9 * dpmm, Qt::SolidLine, Qt::RoundCap));
            painter.drawLine(at(node(g.na, g.a)), at(node(g.nb, g.b)));
        }
        // The fixtures.
        painter.setPen(Qt::NoPen);
        painter.setBrush(Qt::black);
        for (const PointLoad &p : s.points)
            painter.drawEllipse(at(node(p.node, p.at)), 0.7 * dpmm, 0.7 * dpmm);
        if (simulated && amplify > 1) {
            painter.setPen(Qt::darkGray);
            painter.setFont(font(2.5, false));
            painter.drawText(box.adjusted(0, 0, -2 * dpmm, -1.5 * dpmm), Qt::AlignRight | Qt::AlignBottom,
                             tr("bending ×%1").arg(QLocale().toString(qRound(amplify))));
        }
        // Its largest moment.
        if (s.moment > 0) {
            QVector3D where = s.momentAt;
            for (const LoadSegment &g : s.segments)
                if (std::abs(g.moment - s.moment) < 1e-9)
                    where = (node(g.na, g.a) + node(g.nb, g.b)) / 2;
            const QPointF m = at(where);
            painter.setPen(QPen(Qt::black, 0.25 * dpmm));
            painter.setBrush(Qt::NoBrush);
            painter.drawEllipse(m, 2 * dpmm, 2 * dpmm);
            painter.setFont(font(2.6, true));
            painter.drawText(QRectF(m.x() - 15 * dpmm, m.y() + 2.2 * dpmm, 30 * dpmm, 4 * dpmm), Qt::AlignCenter, tr("M max"));
        }
        // The hoists, with what each holds; those one behind the other as one.
        QList<QPair<QPointF, QList<const HoistLoad *>>> spots;
        for (const HoistLoad &h : s.hoists) {
            const QPointF c = at(node(h.node, h.at));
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
            const QPointF from = at(node(h.node, h.at)), to = at(hoist->anchor);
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
        const double y = drawing.bottom() - 10 * dpmm;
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
        // As drawn, as it hangs.
        if (simulated) {
            const double y2 = y + 4.5 * dpmm;
            painter.setPen(QPen(QColor(160, 160, 160), 0.3 * dpmm, Qt::DashLine));
            painter.drawLine(QPointF(drawing.left(), y2 + 2.5 * dpmm), QPointF(drawing.left() + 8 * dpmm, y2 + 2.5 * dpmm));
            painter.setPen(Qt::black);
            painter.drawText(QRectF(drawing.left() + 9.5 * dpmm, y2, drawing.width(), 5 * dpmm), Qt::AlignLeft | Qt::AlignVCenter,
                             tr("as drawn; in colour, as it hangs still on its chains, its bending made larger as said"));
        }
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
        if (right.isEmpty()) {
            // Nothing on the right: the whole width, wrapped, rather than cut.
            const QRectF r = painter.boundingRect(QRectF(text.left(), y, text.width(), 1000 * dpmm), Qt::TextWordWrap, left);
            const double h = std::max(row, r.height() + 1.2 * dpmm);
            painter.drawText(QRectF(text.left(), y, text.width(), h), Qt::TextWordWrap | Qt::AlignVCenter, left);
            y += h;
            return;
        }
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
    if (s.arrays > 0)
        line(tr("Line arrays and flown subs (%1)").arg(s.arrays), kg(s.arrayKg));
    if (s.hoistKg > 0)
        line(tr("Climbing hoists (%1)").arg(s.climbing), kg(s.hoistKg));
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
        if (s.ok)
            line(h.anchorSideKg >= 0.5 ? tr("  its anchor: %1 down, %2 sideways").arg(kg(h.anchorDownKg), kg(h.anchorSideKg))
                                       : tr("  its anchor: %1 straight down").arg(kg(h.anchorDownKg)),
                 QString());
    }
    if (s.ok)
        line(tr("ΣR·cos θ, against W"), QStringLiteral("%1 = %2").arg(kg(held), kg(s.kg)), true);

    if (!s.ok) {
        heading(tr("Not worked out"));
        // Said in the app's language; in French on the copy when it was the English.
        const QString error = tr.again(s.error);
        para(error, 3, QColor(200, 30, 30));
    } else {
        heading(tr("As a whole"));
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
            const double given = !t && p ? p->kgPerMeter : 0;
            const QString id = t ? t->id : QString::number(given);
            if (seen.contains(id))
                continue;
            seen.append(id);
            const Structure::Section c = Structure::sectionOf(t, given);
            line(t ? t->label() : pipeLabel(given),
                 tr("%1 kg/m · EI %2 kN·m² · GA %3 kN").arg(number(c.kgPerMeter, 1), number(c.EIy / 1e9, 0), number(c.GAz / 1000, 0)));
        }
    }

    y += 2 * dpmm;
    para(tr("How it is worked out, step by step, with its figures: on the next page."), 2.6, QColor(110, 110, 110));

    painter.setFont(font(2.6, false));
    painter.setPen(Qt::gray);
    if (s.estimated)
        painter.drawText(QRectF(page.left(), page.bottom() - 5 * dpmm, page.width() * 0.8, 5 * dpmm), Qt::AlignLeft | Qt::AlignVCenter,
                         tr("Some weights are estimated: a corner, a pipe or a fixture without a published one."));
    painter.drawText(QRectF(page.left(), page.bottom() - 5 * dpmm, page.width(), 5 * dpmm), Qt::AlignRight | Qt::AlignVCenter,
                     QStringLiteral("LXPlot"));
    painter.restore();
}

void Plan::paintLoadMethod(QPainter &painter, const QRectF &page, double dpmm, const StructureLoad &s, bool french) const {
    const PageWords tr = PageWords(french);
    // A plain pipe as taken: ø 48.3 × 4, or as thick as its given weight says.
    const auto pipeLabel = [&](double given) {
        return given > 0 ? tr("Pipe ø 48.3 × %1").arg(number(Structure::pipeWall(given), 1))
                         : tr("Pipe ø 48.3 × 4");
    };
    const double g = Structure::kGravity;
    const double top = page.top() + 19 * dpmm, bottom = page.bottom() - 7 * dpmm;
    const double gap = 8 * dpmm, half = (page.width() - gap) / 2;
    Column left{painter, dpmm, QRectF(page.left(), top, half, bottom - top), top};
    Column right{painter, dpmm, QRectF(page.left() + half + gap, top, half, bottom - top), top};

    // ---- The method, step by step, with this structure's own figures.
    left.heading(tr("How it is worked out"));
    const int nodes = int(s.drawnNodes.size());
    left.para(tr("1. Weight. W = lengths (the maker's published weights) + corners + couplings + fixtures (their GDTF weight); "
                 "each as a force F = m·g, g = 9.81 m/s². A corner without a published weight takes its series' weight a metre. "
                 "Each piece's own weight is spread along it; a fixture hangs at the node nearest it on its pipe; a coupling kit "
                 "at each joint between lengths."));
    left.para(tr("2. Frame. Each truss is a beam through the middle of its section, in 3D as it hangs, sloped or not, cut at most "
                 "every 0.5 m and wherever a load, a hoist or another piece meets it. Pieces bolted end to end share their node; "
                 "pieces crossing or laid on one another are tied where they bear, by a short stiff link. Six movements a node "
                 "(three along, three turning): K·u = F."));
    if (nodes > 0)
        left.para(tr("Here: %1 nodes, %2 pieces of beam, %3 unknowns.").arg(nodes).arg(s.elements).arg(6 * nodes), 2.5,
                  QColor(40, 90, 160));
    left.para(tr("3. Stiffness, from each series' chords and lacing (aluminium, E = 70 000 MPa, G = 26 300 MPa): EA = E·ΣA of its "
                 "chords; EI = E·ΣA·d², d each chord's distance from the middle; shear GA = E·A·sin²α·cos α of the diagonals "
                 "of a face (α their angle); torsion GJ = 4·G·Ω² / ∮ds/t for a closed section. Each piece of beam is a Timoshenko "
                 "beam: its bending stiffness 12·EI / (L³·(1 + Φ)), Φ = 12·EI / (GA·L²), so a lattice's give in shear counts."));
    left.para(tr("4. Hoists. A chain pulls along itself, towards where it is hung (its anchor, fixed): it is held very stiffly "
                 "along its line (10 000 times the frame's stiffest), and across it hangs as a pendulum, its pull back R / L, "
                 "L its length. R is not known before, so the frame is worked out again with each chain's R until none changes "
                 "by 0.2 % of W. A chain hung θ off plumb holds R·cos θ up and pulls R·sin θ sideways."));
    left.para(tr("5. Hanging still. Drawn where it is, a frame on leaning chains is not in balance: their pulls sideways do not "
                 "cancel. It is moved as a whole, by the move and turn closest to its worked-out movement (least squares), "
                 "each chain turned to its anchor again, and worked out again, until it moves less than 2 mm. Moving more than "
                 "1.5 m, it would swing: not worked out."));
    if (s.ok)
        left.para(tr("Here: %n passes, moved %1 mm in all.", nullptr, s.settlePasses).arg(number(s.settle, 0)), 2.5, QColor(40, 90, 160));
    left.para(tr("6. Slack. A chain cannot push: a hoist that would have to (R < 0) goes slack and the frame is worked out "
                 "again without it."));
    left.para(tr("7. Checks. Up: ΣR·cos θ = W. Sideways: the chains' pulls cancel, ΣR·sin θ = 0 as vectors. Then in each piece: "
                 "M the larger of its ends' and its middle's (+ q·L²/8), against what the maker's load table allows, "
                 "M allowed = the least over its 4 to 10 m spans of max(P·L/4, q·L²/8) + w·L/8, its own weight w included; "
                 "shear V the same way; N, its pull or push along it, is given, not checked."));
    left.para(tr("8. Solving. K·u = F by Cholesky on a band, the nodes renumbered so joined ones are near (reverse Cuthill-McKee)."));
    left.para(tr("9. Anchors. Each takes its chain's pull R, its chain's own weight (its length at some 1.1 kg/m a tonne of "
                 "limit) and its hoist's own weight (some 8 kg + 4.5 % of its limit, unless set), its body hanging under it. "
                 "A climbing hoist's body is on the truss instead: a load on it where its hook is, in W. "
                 "Down (↓): R·cos θ + its chain + its hoist; sideways (→): R·sin θ, toward the truss; the two together "
                 "√(↓² + →²). The sideways pulls of a structure's anchors cancel out, as its chains' do."));
    left.para(tr("Not taken in: a dynamic factor for hoisting, wind, people on the truss, "
                 "a large change of shape of the frame itself (its bending is small: it is worked out where it hangs). "
                 "A guide to be checked by a qualified rigger, not a certificate."),
              2.4, QColor(110, 110, 110));

    // ---- Its hoists and chains, figure by figure.
    right.heading(tr("Hoists and their chains"));
    const QList<double> hs = {0.11, 0.18, 0.07, 0.07, 0.08, 0.08, 0.08, 0.12, 0.12, 0.09};
    right.row({tr("Hoist"), tr("Anchor X, Y, Z (m)"), tr("L (m)"), tr("θ"), tr("R (kg)"), tr("R·cos θ"), tr("R·sin θ"), tr("Anchor ↓"),
               tr("Anchor →"), tr("WLL")},
              hs, true);
    double anchors = 0;
    QVector3D sideways;
    double up = 0;
    for (const HoistLoad &h : s.hoists) {
        const Hoist *hoist = this->hoist(h.uuid);
        if (!hoist)
            continue;
        const double c = std::cos(qDegreesToRadians(h.angle)), sn = std::sin(qDegreesToRadians(h.angle));
        up += h.kg * c;
        if (h.node >= 0 && h.node < s.hungNodes.size()) {
            QVector3D across = h.anchor - s.hungNodes[h.node];
            across.setZ(0);
            if (across.length() > 1e-3f)
                sideways += across.normalized() * float(h.kg * sn);
        }
        const bool over = h.kg > hoist->capacity;
        anchors += h.anchorDownKg;
        right.row({hoist->name,
                   QStringLiteral("%1, %2, %3").arg(number(h.anchor.x() / 1000, 2), number(h.anchor.y() / 1000, 2), number(h.anchor.z() / 1000, 2)),
                   number(h.chain / 1000, 2), QStringLiteral("%1°").arg(number(h.angle, 1)), h.slack ? tr("slack") : number(h.kg, 1),
                   number(h.kg * c, 1), number(h.kg * sn, 1), number(h.anchorDownKg, 1), number(h.anchorSideKg, 1),
                   QStringLiteral("%1 %").arg(qRound(h.kg / std::max(1.0, hoist->capacity) * 100))},
                  hs, false, over ? QColor(200, 30, 30) : QColor(Qt::black));
    }
    if (s.ok) {
        right.y += 1 * dpmm;
        right.row({tr("Up: ΣR·cos θ"), QStringLiteral("%1 = W %2").arg(kg(up), kg(s.kg))}, {0.5, 0.5}, false);
        right.row({tr("Sideways: ΣR·sin θ"), tr("%1, in balance").arg(kg(sideways.length()))}, {0.5, 0.5}, false);
        right.row({tr("W, all it weighs"), QStringLiteral("%1 = %2 kN").arg(kg(s.kg), number(s.kg * g / 1000, 2))}, {0.5, 0.5}, false);
        right.row({tr("Anchors, all they take down"), kg(anchors)}, {0.5, 0.5}, false);
    }

    // ---- The series, as taken.
    right.heading(tr("Truss series, as taken"));
    const QList<double> ts = {0.19, 0.08, 0.11, 0.1, 0.11, 0.12, 0.12, 0.17};
    right.row({tr("Series"), tr("kg/m"), tr("EI kN·m²"), tr("GA kN"), tr("GJ kN·m²"), tr("M allowed"), tr("V allowed"), tr("Source")}, ts, true);
    QStringList seen;
    for (const QString &uuid : s.pipes) {
        const Pipe *p = pipe(uuid);
        const TrussModel *t = p ? TrussModel::find(p->truss) : nullptr;
        const double given = !t && p ? p->kgPerMeter : 0;
        const QString id = t ? t->id : QString::number(given);
        if (seen.contains(id))
            continue;
        seen.append(id);
        const Structure::Section c = Structure::sectionOf(t, given);
        const QString source = !t ? (given > 0 ? tr("its weight as given") : tr("aluminium tube"))
                               : t->allowMoment <= 0 ? tr("none published")
                               : t->maker == QLatin1String("Prolyte") ? tr("Prolyte catalogue 2026")
                                                                     : tr("%1 data sheet").arg(t->maker);
        right.row({t ? t->label() : pipeLabel(given), number(c.kgPerMeter, 1), number(c.EIy / 1e9, 0), number(c.GAz / 1000, 0),
                   number(c.GJ / 1e9, 0), t && t->allowMoment > 0 ? number(t->allowMoment, 1) : QStringLiteral("—"),
                   t && t->allowShear > 0 ? number(t->allowShear, 1) : QStringLiteral("—"), source},
                  ts);
    }

    // ---- What it comes to.
    if (s.ok) {
        right.heading(tr("What it comes to"));
        const QList<double> rs = {0.6, 0.4};
        right.row({tr("Largest bending moment M"), QStringLiteral("%1 kN·m").arg(number(s.moment, 2))}, rs);
        if (s.momentRatio >= 0)
            right.row({tr("  of what %1 allows").arg(s.truss), QStringLiteral("%1 %").arg(qRound(s.momentRatio * 100))}, rs, false,
                      s.momentRatio > 1 ? QColor(200, 30, 30) : QColor(Qt::black));
        right.row({tr("Largest shear V"), QStringLiteral("%1 kN").arg(number(s.shear, 2))}, rs);
        if (s.shearRatio >= 0)
            right.row({tr("  of what is allowed"), QStringLiteral("%1 %").arg(qRound(s.shearRatio * 100))}, rs, false,
                      s.shearRatio > 1 ? QColor(200, 30, 30) : QColor(Qt::black));
        right.row({tr("Largest axial force N"), s.axial >= 0 ? tr("%1 kN, pulled").arg(number(s.axial, 2))
                                                              : tr("%1 kN, pushed").arg(number(-s.axial, 2))}, rs);
        right.row({tr("Largest sag, as it hangs"), QStringLiteral("%1 mm").arg(number(s.sag, 1))}, rs);
        right.row({tr("Moved to hang still"), QStringLiteral("%1 mm").arg(number(s.settle, 0))}, rs);
    } else {
        right.heading(tr("Not worked out"));
        right.para(tr.again(s.error), 3, QColor(200, 30, 30));
    }

    painter.setFont(left.font(2.6, false));
    painter.setPen(Qt::gray);
    painter.drawText(QRectF(page.left(), page.bottom() - 5 * dpmm, page.width(), 5 * dpmm), Qt::AlignRight | Qt::AlignVCenter,
                     QStringLiteral("LXPlot"));
}
