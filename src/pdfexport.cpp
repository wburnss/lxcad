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
#include <climits>

#include "library.h"
#include "plan.h"
#include "truss.h"
#include "planrenderer.h"

namespace {
double sidebarMm(const QString &paper) { return paper == QLatin1String("A4") ? 64 : 80; }

// Black and white blocks a metre (or a step) each, from `from` along `dir`
// (a unit vector on the page), `count` of them, each `step` m long, `size`
// device pixels on paper; labels beside each joint.
void paintBar(QPainter &painter, const QPointF &from, const QPointF &dir, int count, double step, double pxPerMetre,
              double thick, double dpmm, double firstMetre, bool labelsAcross) {
    const QPointF normal(-dir.y(), dir.x());
    QFont font = painter.font();
    font.setPixelSize(int(2.2 * dpmm));
    font.setBold(false);
    painter.setFont(font);
    for (int i = 0; i < count; ++i) {
        const QPointF a = from + dir * (i * step * pxPerMetre), b = from + dir * ((i + 1) * step * pxPerMetre);
        QPolygonF block{a - normal * (thick / 2), b - normal * (thick / 2), b + normal * (thick / 2), a + normal * (thick / 2)};
        painter.setPen(QPen(Qt::black, 0.15 * dpmm));
        painter.setBrush(i % 2 ? QColor(Qt::white) : QColor(Qt::black));
        painter.drawPolygon(block);
    }
    painter.setPen(Qt::black);
    for (int i = 0; i <= count; ++i) {
        const QPointF at = from + dir * (i * step * pxPerMetre);
        const QString text = QLocale().toString(firstMetre + i * step, 'g', 4) + QStringLiteral(" m");
        if (labelsAcross) // beside a bar that goes up the page
            painter.drawText(QRectF(at.x() + thick, at.y() - 2 * dpmm, 14 * dpmm, 4 * dpmm), Qt::AlignLeft | Qt::AlignVCenter, text);
        else
            painter.drawText(QRectF(at.x() - 8 * dpmm, at.y() + thick * 0.7, 16 * dpmm, 3.5 * dpmm), Qt::AlignCenter, text);
    }
}
} // namespace

void Plan::paintRulers(QPainter &painter, const QTransform &t, const QRectF &drawing, double dpmm, int scale) const {
    painter.save();
    painter.setClipRect(drawing);
    const double pxPerMetre = 1000.0 / scale * dpmm;
    // A metre is so many paper mm; a step is 1, 2 or 5 m, whatever is at least 8 mm.
    double step = 1;
    for (double s : {1.0, 2.0, 5.0, 10.0})
        if (s * pxPerMetre >= 8 * dpmm) { step = s; break; }
    // The scale, at the bottom left: about a quarter of the drawing's width.
    const int count = std::max(2, int(drawing.width() * 0.25 / (step * pxPerMetre)));
    paintBar(painter, QPointF(drawing.left() + 8 * dpmm, drawing.bottom() - 9 * dpmm), QPointF(1, 0), count, step, pxPerMetre,
             1.6 * dpmm, dpmm, 0, false);
    // Up the left edge, the distance upstage from the plan's zero (the stage's
    // front edge, where the plan starts), a metre a block.
    const QPointF zero = t.map(QPointF(0, 0));
    const double top = drawing.top() + 4 * dpmm;
    const int up = int((zero.y() - top) / (step * pxPerMetre));
    if (up >= 1 && zero.y() <= drawing.bottom())
        paintBar(painter, QPointF(drawing.left() + 3 * dpmm, zero.y()), QPointF(0, -1), up, step, pxPerMetre, 1.6 * dpmm, dpmm, 0, true);
    painter.restore();
}

QTransform Plan::sheetTransform(const QRectF &page, double dpmm, int *scaleOut, QRectF *drawingOut) const {
    const double sidebar = sidebarMm(m_paper) * dpmm;
    const QRectF drawing(page.left(), page.top(), page.width() - sidebar - 6 * dpmm, page.height());
    // The largest standard scale the whole plan fits at.
    const QRectF extent = this->extent().adjusted(-1000, -1500, 1000, 1500);
    int scale = 500;
    for (int s : {20, 25, 50, 75, 100, 150, 200, 250, 500}) {
        if (extent.width() / s * dpmm <= drawing.width() && extent.height() / s * dpmm <= drawing.height()) {
            scale = s;
            break;
        }
    }
    if (scaleOut)
        *scaleOut = scale;
    if (drawingOut)
        *drawingOut = drawing;
    return PlanRenderer::transform(drawing, extent.center(), 1000.0 / scale * dpmm);
}

void Plan::paintSheet(QPainter &painter, const QRectF &page, double dpmm) const {
    painter.save();
    // The title block is narrower on the smaller sheet.
    const double sidebar = sidebarMm(m_paper) * dpmm;
    int scale = 100;
    QRectF drawing;
    const QTransform t = sheetTransform(page, dpmm, &scale, &drawing);
    const QRectF block(drawing.right() + 6 * dpmm, page.top(), sidebar, page.height());

    painter.setPen(QPen(Qt::black, 0.3 * dpmm));
    PlanRenderer::paint(painter, *this, t, drawing, PlanRenderer::sheetStyle(dpmm));
    paintRulers(painter, t, drawing, dpmm, scale);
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


    // Legend: one entry per fixture type and mode, its name on as many lines as it takes.
    write(tr("Legend"), 4.5, true);
    // Fixtures of one type in different colors get a line each, drawn in their color.
    struct Entry { const GdtfType *type; QString label; QString mode; int footprint; int count; QColor color; };
    QMap<QString, Entry> legend;
    for (const Fixture &f : m_fixtures) {
        if (!isVisible(f))
            continue;
        const GdtfType *t = m_library ? m_library->visual(f.type) : nullptr;
        const QString color = colorOf(f);
        const QString key = f.type + QLatin1Char('\n') + f.mode + QLatin1Char('\n') + color;
        auto it = legend.find(key);
        if (it == legend.end())
            it = legend.insert(key, {t, t ? t->label() : typeLabel(f.type), f.mode, footprint(f), 0, QColor(color)});
        ++it->count;
    }
    const double tx = x + 17 * dpmm, tw = w - 17 * dpmm;
    for (const Entry &e : std::as_const(legend)) {
        QFont name = painter.font();
        name.setPixelSize(int(3.2 * dpmm));
        name.setBold(true);
        QFont small = name;
        small.setBold(false);
        small.setPixelSize(int(2.7 * dpmm));
        const QString title = QStringLiteral("%1 × %2").arg(e.count).arg(e.label);
        QString detail = tr("%1, %Ln channels", "", e.footprint).arg(e.mode);
        if (e.type && e.type->beamAngle > 0)
            detail += QStringLiteral("\n") + tr("Beam %1°").arg(QLocale().toString(e.type->beamAngle, 'g', 3));
        painter.setFont(name);
        const QRectF titleBox = painter.boundingRect(QRectF(tx, y, tw, 1e6), Qt::TextWordWrap, title);
        painter.setFont(small);
        const QRectF detailBox = painter.boundingRect(QRectF(tx, y, tw, 1e6), Qt::TextWordWrap, detail);
        const double height = std::max(14 * dpmm, titleBox.height() + detailBox.height() + 3 * dpmm);
        if (y + height > block.bottom() - 8 * dpmm) {
            write(tr("and %Ln more types, in the report", "", int(legend.size())), 2.7, false, Qt::darkGray);
            break;
        }
        const double symbolPxPerMeter = e.type ? std::min(11 * dpmm / std::max(0.05, std::max(e.type->bounds().width(), e.type->bounds().height())), 1000.0 / 20 * dpmm)
                                               : 30 * dpmm;
        PlanRenderer::paintSymbol(painter, e.type, QPointF(x + 7 * dpmm, y + 7 * dpmm), symbolPxPerMeter, 0,
                                  e.color.isValid() ? e.color : QColor(245, 245, 245), QColor(Qt::black), 0.18 * dpmm);
        painter.setFont(name);
        painter.setPen(Qt::black);
        painter.drawText(QRectF(tx, y, tw, titleBox.height()), Qt::TextWordWrap, title);
        painter.setFont(small);
        painter.setPen(Qt::darkGray);
        painter.drawText(QRectF(tx, y + titleBox.height() + 0.5 * dpmm, tw, detailBox.height()), Qt::TextWordWrap, detail);
        y += height;
    }

    painter.restore();
}

namespace {
// The report's rows, in paper millimetres.
constexpr double kReportTop = 24, kReportRow = 5.2, kReportBottom = 8;
} // namespace

QList<const Fixture *> Plan::reportFixtures() const {
    QList<const Fixture *> out;
    for (const Fixture &f : m_fixtures)
        if (isVisible(f))
            out.append(&f);
    // By Fixture ID, those without one last, by where they hang.
    std::stable_sort(out.begin(), out.end(), [](const Fixture *a, const Fixture *b) {
        const int ia = a->fixtureId > 0 ? a->fixtureId : INT_MAX, ib = b->fixtureId > 0 ? b->fixtureId : INT_MAX;
        if (ia != ib)
            return ia < ib;
        if (a->pipe != b->pipe)
            return a->pipe < b->pipe;
        return a->pos.x() < b->pos.x();
    });
    return out;
}

int Plan::reportPageCount() const {
    const QSizeF paper = paperSize();
    const int rows = std::max(1, int((paper.height() - 20 - kReportTop - kReportBottom) / kReportRow));
    const int n = int(reportFixtures().size());
    return n == 0 ? 0 : (n + rows - 1) / rows;
}

void Plan::paintReport(QPainter &painter, const QRectF &page, double dpmm, int index) const {
    painter.save();
    const QList<const Fixture *> fixtures = reportFixtures();
    const int rows = std::max(1, int((page.height() / dpmm - kReportTop - kReportBottom) / kReportRow));
    const int pages = std::max(1, int((fixtures.size() + rows - 1) / rows));

    auto font = [&](double sizeMm, bool bold) {
        QFont f = painter.font();
        f.setPixelSize(int(sizeMm * dpmm));
        f.setBold(bold);
        return f;
    };
    // The heading: the plan's title, what this is, the page.
    painter.setPen(Qt::black);
    painter.setFont(font(6, true));
    painter.drawText(QRectF(page.left(), page.top(), page.width(), 9 * dpmm), Qt::AlignLeft | Qt::AlignVCenter,
                     m_title.isEmpty() ? displayName() : m_title);
    painter.setFont(font(4.2, false));
    painter.drawText(QRectF(page.left(), page.top() + 9 * dpmm, page.width(), 6 * dpmm), Qt::AlignLeft | Qt::AlignVCenter,
                     tr("Fixture report") + (m_venue.isEmpty() ? QString() : QStringLiteral(" · ") + m_venue));
    painter.setFont(font(3, false));
    painter.setPen(Qt::darkGray);
    painter.drawText(QRectF(page.left(), page.top(), page.width(), 9 * dpmm), Qt::AlignRight | Qt::AlignVCenter,
                     tr("Page %1 of %2").arg(index + 1).arg(pages));
    painter.drawText(QRectF(page.left(), page.top() + 9 * dpmm, page.width(), 6 * dpmm), Qt::AlignRight | Qt::AlignVCenter,
                     tr("%Ln fixtures", "", int(fixtures.size())) + QStringLiteral(" · ")
                         + QLocale().toString(QDate::currentDate(), QLocale::ShortFormat));

    // The columns, as shares of the width.
    struct Column { QString title; double share; Qt::Alignment align; };
    const QList<Column> columns = {
        {tr("ID"), 0.05, Qt::AlignRight}, {tr("Type"), 0.21, Qt::AlignLeft}, {tr("Mode"), 0.14, Qt::AlignLeft},
        {tr("Ch."), 0.04, Qt::AlignRight}, {tr("Patch"), 0.07, Qt::AlignRight}, {tr("Position"), 0.15, Qt::AlignLeft},
        {tr("X"), 0.055, Qt::AlignRight}, {tr("Y"), 0.055, Qt::AlignRight}, {tr("Z"), 0.055, Qt::AlignRight},
        {tr("Layer"), 0.09, Qt::AlignLeft}, {tr("Gel"), 0.08, Qt::AlignLeft},
    };
    const double pad = 1.2 * dpmm;
    double top = page.top() + kReportTop * dpmm - kReportRow * dpmm;
    const double row = kReportRow * dpmm;
    auto cells = [&](const QStringList &texts, double y, const QFont &f, const QColor &color) {
        painter.setFont(f);
        double x = page.left();
        for (int i = 0; i < columns.size(); ++i) {
            const double w = columns[i].share * page.width();
            painter.setPen(color);
            const QRectF r(x + pad, y, w - 2 * pad, row);
            painter.drawText(r, columns[i].align | Qt::AlignVCenter,
                             QFontMetricsF(f).elidedText(texts.value(i), Qt::ElideRight, r.width()));
            x += w;
        }
    };
    QStringList titles;
    for (const Column &c : columns)
        titles.append(c.title);
    cells(titles, top, font(3, true), Qt::black);
    painter.setPen(QPen(Qt::black, 0.3 * dpmm));
    painter.drawLine(QPointF(page.left(), top + row), QPointF(page.right(), top + row));
    top += row;

    const QLocale locale;
    // Never "-0.00".
    const auto metres = [&](double mm) { return locale.toString(std::abs(mm) < 5 ? 0.0 : mm / 1000.0, 'f', 2); };
    for (int i = index * rows; i < std::min(int(fixtures.size()), (index + 1) * rows); ++i) {
        const Fixture &f = *fixtures[i];
        const int line = i - index * rows;
        const double y = top + line * row;
        if (line % 2 == 1) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(244, 244, 244));
            painter.drawRect(QRectF(page.left(), y, page.width(), row));
        }
        const GdtfType *t = m_library ? m_library->visual(f.type) : nullptr;
        QString where;
        if (!f.pipe.isEmpty()) {
            for (const Pipe &p : m_pipes)
                if (p.uuid == f.pipe)
                    where = p.name.isEmpty() ? tr("Truss at +%1 m").arg(metres(p.height)) : p.name;
        } else {
            where = f.standing ? tr("Floor") : tr("Free");
        }
        const Layer *layer = this->layer(f.layer);
        // Its own name after the type's, unless the type's already says it.
        const QString typeName = t ? t->label() : typeLabel(f.type);
        const bool named = !f.name.isEmpty() && !typeName.contains(f.name, Qt::CaseInsensitive);
        QStringList texts = {
            f.fixtureId > 0 ? QString::number(f.fixtureId) : QString(),
            typeName + (named ? QStringLiteral(" · ") + f.name : QString()),
            f.mode,
            QString::number(footprint(f)),
            f.address > 0 ? QStringLiteral("%1.%2").arg(f.universe).arg(f.address, 3, 10, QLatin1Char('0')) : QStringLiteral("—"),
            where,
            metres(f.pos.x()), metres(f.pos.y()), metres(f.z),
            layer ? layer->name : QString(),
            f.gel,
        };
        cells(texts, y, font(2.9, false), Qt::black);
        // The ID in bold, colored as on the plan.
        const QColor color(colorOf(f));
        if (color.isValid()) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(color);
            painter.drawRect(QRectF(page.left(), y + row * 0.2, 0.8 * dpmm, row * 0.6));
        }
    }
    painter.setPen(QPen(Qt::black, 0.2 * dpmm));
    const int shown = std::max(0, std::min(int(fixtures.size()) - index * rows, rows));
    painter.drawLine(QPointF(page.left(), top + shown * row), QPointF(page.right(), top + shown * row));
    painter.setFont(font(2.6, false));
    painter.setPen(Qt::gray);
    painter.drawText(QRectF(page.left(), page.bottom() - 5 * dpmm, page.width(), 5 * dpmm), Qt::AlignRight | Qt::AlignVCenter,
                     QStringLiteral("Rig Plan"));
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
        const QRectF page(0, 0, pdf.width(), pdf.height());
        paintSheet(painter, page, dpmm);
        // Then the rig drawn in 3D.
        pdf.newPage();
        paintSketchPage(painter, page, dpmm);
        // Then the fixture report, on as many pages as it takes.
        for (int i = 0, n = reportPageCount(); i < n; ++i) {
            pdf.newPage();
            paintReport(painter, page, dpmm, i);
        }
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
