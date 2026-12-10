// The plan as an A3 or A4 PDF at a standard scale, with a title block and a legend.

#include <QDate>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QLocale>
#include <QMap>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QSaveFile>
#include <QBuffer>

#include <algorithm>

#include "library.h"
#include "plan.h"
#include "truss.h"
#include "planrenderer.h"

void Plan::paintSheet(QPainter &painter, const QRectF &page, double dpmm) const {
    painter.save();
    // The title block is narrower on the smaller sheet.
    const double sidebar = (m_paper == QLatin1String("A4") ? 64 : 80) * dpmm;
    const QRectF drawing(page.left(), page.top(), page.width() - sidebar - 6 * dpmm, page.height());
    const QRectF block(drawing.right() + 6 * dpmm, page.top(), sidebar, page.height());

    // The largest standard scale the whole plan fits at.
    const QRectF extent = this->extent().adjusted(-1000, -1500, 1000, 1500);
    int scale = 500;
    for (int s : {20, 25, 50, 75, 100, 150, 200, 250, 500}) {
        const double mmPerPaperMm = s;
        if (extent.width() / mmPerPaperMm * dpmm <= drawing.width() && extent.height() / mmPerPaperMm * dpmm <= drawing.height()) {
            scale = s;
            break;
        }
    }
    const double pxPerMeter = 1000.0 / scale * dpmm;

    PlanStyle style;
    style.labelPx = 2.6 * dpmm;
    style.lineWidth = 0.18 * dpmm;
    style.showSelection = false;
    style.grid = QColor(232, 232, 232);
    painter.setPen(QPen(Qt::black, 0.3 * dpmm));
    PlanRenderer::paint(painter, *this, PlanRenderer::transform(drawing, extent.center(), pxPerMeter), drawing, style);
    painter.setPen(QPen(Qt::black, 0.35 * dpmm));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(drawing);

    // Title block.
    painter.drawRect(block);
    double y = block.top() + 6 * dpmm;
    const double x = block.left() + 5 * dpmm, w = block.width() - 10 * dpmm;
    auto write = [&](const QString &text, double sizeMm, bool bold, const QColor &color = Qt::black) {
        QFont font = painter.font();
        font.setPixelSize(int(sizeMm * dpmm));
        font.setBold(bold);
        painter.setFont(font);
        painter.setPen(color);
        const QRectF r = painter.boundingRect(QRectF(x, y, w, 1e6), Qt::TextWordWrap, text);
        painter.drawText(QRectF(x, y, w, r.height()), Qt::TextWordWrap, text);
        y += r.height() + sizeMm * dpmm * 0.4;
    };
    write(m_title.isEmpty() ? displayName() : m_title, 7, true);
    if (!m_venue.isEmpty())
        write(m_venue, 4.2, false);
    write(QLocale().toString(QDate::currentDate(), QLocale::LongFormat), 3.2, false, Qt::darkGray);
    write(tr("Scale 1:%1 on %2").arg(scale).arg(m_paper), 3.2, false, Qt::darkGray);
    y += 4 * dpmm;

    // The layers on the sheet (hidden ones are left off), each with its color.
    const bool layersMatter = m_layers.size() > 1
        || std::any_of(m_layers.cbegin(), m_layers.cend(), [](const Layer &l) { return !l.color.isEmpty(); });
    if (layersMatter) {
        write(tr("Layers"), 4.5, true);
        const double line = 6 * dpmm;
        for (const Layer &l : std::as_const(m_layers)) {
            if (!l.visible)
                continue;
            const double r = 2 * dpmm;
            const QPointF dot(x + 7 * dpmm, y + line / 2);
            const QColor color(l.color);
            painter.setPen(QPen(color.isValid() ? color : QColor(Qt::black), (color.isValid() ? 0.5 : 0.18) * dpmm));
            painter.setBrush(color.isValid() ? PlanRenderer::tint(color) : QColor(245, 245, 245));
            painter.drawEllipse(dot, r, r);
            QFont font = painter.font();
            font.setPixelSize(int(3.2 * dpmm));
            font.setBold(true);
            painter.setFont(font);
            painter.setPen(Qt::black);
            const double tx = x + 17 * dpmm;
            painter.drawText(QRectF(tx, y, w - 17 * dpmm, line), Qt::AlignLeft | Qt::AlignVCenter, l.name);
            font.setBold(false);
            font.setPixelSize(int(2.7 * dpmm));
            painter.setFont(font);
            painter.setPen(Qt::darkGray);
            painter.drawText(QRectF(tx, y, w - 17 * dpmm, line), Qt::AlignRight | Qt::AlignVCenter,
                             [&] {
                                 QStringList parts;
                                 if (layerCount(l.uuid) > 0 || layerPipeCount(l.uuid) == 0)
                                     parts.append(tr("%Ln fixtures", "", layerCount(l.uuid)));
                                 if (layerPipeCount(l.uuid) > 0)
                                     parts.append(tr("%Ln pipes", "", layerPipeCount(l.uuid)));
                                 return parts.join(QStringLiteral(", "));
                             }());
            y += line;
        }
        y += 4 * dpmm;
    }

    // The truss to bring: for each series, its straight lengths and their weight.
    double trussWeight = 0;
    {
        struct Run { QMap<int, int> counts; QMap<QString, int> corners; double weight = 0; int unmade = 0; };
        QMap<QString, Run> runs;
        for (const Pipe &p : m_pipes) {
            const TrussModel *model = isVisible(p) ? TrussModel::find(p.truss) : nullptr;
            if (!model)
                continue;
            Run &run = runs[model->label()];
            if (p.isCorner()) {
                ++run.corners[cornerLabel(p.corner, p.ways)];
                if (const TrussModel::Corner *c = model->corner(p.corner, p.ways))
                    run.weight += c->weight;
                continue;
            }
            const QList<TrussModel::Section> parts = model->pieces(p.trueLength(), p.parts);
            run.unmade += parts.isEmpty();
            for (const TrussModel::Section &s : parts) {
                ++run.counts[int(std::lround(s.length))];
                run.weight += s.weight;
            }
        }
        if (!runs.isEmpty()) {
            write(tr("Truss"), 4.5, true);
            for (auto it = runs.cbegin(); it != runs.cend(); ++it) {
                QFont font = painter.font();
                font.setPixelSize(int(3.2 * dpmm));
                font.setBold(true);
                painter.setFont(font);
                painter.setPen(Qt::black);
                const double line = 5 * dpmm;
                painter.drawText(QRectF(x, y, w, line), Qt::AlignLeft | Qt::AlignVCenter, it.key());
                if (it->weight > 0) {
                    font.setBold(false);
                    painter.setFont(font);
                    painter.drawText(QRectF(x, y, w, line), Qt::AlignRight | Qt::AlignVCenter,
                                     tr("%1 kg").arg(QLocale().toString(it->weight, 'f', 0)));
                }
                y += line;
                QString parts = describeParts(it->counts, it->corners);
                if (it->unmade > 0)
                    parts += (parts.isEmpty() ? QString() : QStringLiteral(", ")) + tr("%Ln made to measure", "", it->unmade);
                write(parts, 2.7, false, Qt::darkGray);
                trussWeight += it->weight;
            }
            y += 3 * dpmm;
        }
    }

    // Legend: one line per fixture type and mode.
    write(tr("Legend"), 4.5, true);
    // Fixtures of one type in different colors get a line each, drawn in their color.
    struct Entry { const GdtfType *type; QString label; QString mode; int footprint; int count; QColor color; };
    QMap<QString, Entry> legend;
    double weight = 0, power = 0;
    int shownFixtures = 0;
    for (const Fixture &f : m_fixtures) {
        if (!isVisible(f))
            continue;
        ++shownFixtures;
        const GdtfType *t = m_library ? m_library->visual(f.type) : nullptr;
        const QString color = colorOf(f);
        const QString key = f.type + QLatin1Char('\n') + f.mode + QLatin1Char('\n') + color;
        auto it = legend.find(key);
        if (it == legend.end())
            it = legend.insert(key, {t, t ? t->label() : f.type, f.mode, footprint(f), 0, QColor(color)});
        ++it->count;
        if (t) {
            weight += t->weight;
            power += t->power;
        }
    }
    const double row = 15 * dpmm;
    for (const Entry &e : std::as_const(legend)) {
        if (y + row > block.bottom() - 40 * dpmm)
            break;
        const double symbolPxPerMeter = e.type ? std::min(11 * dpmm / std::max(0.05, std::max(e.type->bounds().width(), e.type->bounds().height())), 1000.0 / 20 * dpmm)
                                               : 30 * dpmm;
        PlanRenderer::paintSymbol(painter, e.type, QPointF(x + 7 * dpmm, y + 7 * dpmm), symbolPxPerMeter, 0,
                                  e.color.isValid() ? PlanRenderer::tint(e.color) : QColor(245, 245, 245),
                                  e.color.isValid() ? e.color : QColor(Qt::black), (e.color.isValid() ? 0.36 : 0.18) * dpmm);
        const double saveY = y;
        const double tx = x + 17 * dpmm;
        QFont font = painter.font();
        font.setPixelSize(int(3.2 * dpmm));
        font.setBold(true);
        painter.setFont(font);
        painter.setPen(Qt::black);
        painter.drawText(QRectF(tx, y, w - 17 * dpmm, 5 * dpmm), Qt::AlignLeft | Qt::AlignVCenter,
                         QStringLiteral("%1 × %2").arg(e.count).arg(e.label));
        font.setBold(false);
        font.setPixelSize(int(2.7 * dpmm));
        painter.setFont(font);
        painter.setPen(Qt::darkGray);
        painter.drawText(QRectF(tx, y + 5 * dpmm, w - 17 * dpmm, 4.5 * dpmm), Qt::AlignLeft | Qt::AlignVCenter,
                         tr("%1, %Ln channels", "", e.footprint).arg(e.mode));
        if (e.type && e.type->beamAngle > 0)
            painter.drawText(QRectF(tx, y + 9.5 * dpmm, w - 17 * dpmm, 4.5 * dpmm), Qt::AlignLeft | Qt::AlignVCenter,
                             tr("Beam %1°").arg(QLocale().toString(e.type->beamAngle, 'g', 3)));
        y = saveY + row;
    }

    // Totals at the bottom of the block.
    y = block.bottom() - 34 * dpmm;
    painter.setPen(QPen(Qt::black, 0.25 * dpmm));
    painter.drawLine(QPointF(block.left(), y - 3 * dpmm), QPointF(block.right(), y - 3 * dpmm));
    write(tr("%Ln fixtures", "", shownFixtures), 3.6, true);
    if (weight > 0 || trussWeight > 0)
        write(trussWeight > 0 ? tr("Weight: %1 kg, %2 kg of it truss").arg(QLocale().toString(weight + trussWeight, 'f', 0),
                                                                         QLocale().toString(trussWeight, 'f', 0))
                              : tr("Weight: %1 kg").arg(QLocale().toString(weight, 'f', 0)),
              3.2, false);
    if (power > 0)
        write(tr("Power: %1 kW").arg(QLocale().toString(power / 1000, 'f', 1)), 3.2, false);
    write(QStringLiteral("Rig Plan"), 2.6, false, Qt::gray);
    painter.restore();
}

bool Plan::exportPdf(const QString &path) {
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    {
        QPdfWriter pdf(&buffer);
        pdf.setPageSize(QPageSize(m_paper == QLatin1String("A4") ? QPageSize::A4 : QPageSize::A3));
        pdf.setPageOrientation(QPageLayout::Landscape);
        pdf.setPageMargins(QMarginsF(10, 10, 10, 10), QPageLayout::Millimeter);
        pdf.setResolution(300);
        pdf.setTitle(m_title.isEmpty() ? displayName() : m_title);
        pdf.setCreator(QStringLiteral("Rig Plan"));

        QPainter painter(&pdf);
        const double dpmm = 300 / 25.4; // device pixels per millimetre of paper
        paintSheet(painter, QRectF(0, 0, pdf.width(), pdf.height()), dpmm);
    }
    buffer.close();

    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        fail(tr("Could not write %1: %2").arg(QFileInfo(path).fileName(), file.errorString()));
        return false;
    }
    return true;
}
