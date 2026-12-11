// The plan as an A3 or A4 PDF at a standard scale, with a title block and a legend.

#include <QDate>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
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
// On the plan it is smaller: narrower, its text this much smaller.
double insetMm(const QString &paper) { return paper == QLatin1String("A4") ? 48 : 58; }
constexpr double kInsetScale = 0.72;
} // namespace

QTransform Plan::sheetTransform(const QRectF &page, double dpmm, int *scaleOut, QRectF *drawingOut, const QString &view) const {
    // Beside the title block, or the whole sheet when the block is on it.
    const bool onPlan = m_blockPlaces.contains(view);
    const double sidebar = onPlan ? 0 : sidebarMm(m_paper) * dpmm + 6 * dpmm;
    const QRectF drawing(page.left(), page.top(), page.width() - sidebar, page.height());
    // The largest standard scale the whole plan fits at, or the part of it
    // chosen; an elevation all of it, from the floor up.
    const bool top = view == QLatin1String("top");
    const QRectF extent = m_sheetAreas.contains(view) ? m_sheetAreas.value(view)
                        : !top ? extentInView(view).adjusted(-1000, -800, 1000, 1200)
                               : this->extent().adjusted(-1000, -1500, 1000, 1500);
    const bool free = m_freeScales.contains(view);
    double scale = 500;
    if (free) {
        // Just what fills the drawing: no standard scale, nothing wasted.
        scale = std::max({1.0, extent.width() * dpmm / std::max(1.0, drawing.width()),
                          extent.height() * dpmm / std::max(1.0, drawing.height())});
    } else {
        for (int s : {10, 20, 25, 50, 75, 100, 150, 200, 250, 500}) {
            if (extent.width() / s * dpmm <= drawing.width() && extent.height() / s * dpmm <= drawing.height()) {
                scale = s;
                break;
            }
        }
    }
    if (scaleOut)
        *scaleOut = int(std::lround(scale));
    if (drawingOut)
        *drawingOut = drawing;
    QPointF center = extent.center();
    // An elevation stands on the bottom of the sheet: the room left over goes
    // above the rig, not under the floor.
    if (!top && !m_sheetAreas.contains(view))
        center.setY(extent.top() + drawing.height() / 2 / (dpmm / scale));
    return PlanRenderer::transform(drawing, center, 1000.0 / scale * dpmm);
}

QRectF Plan::sheetBlock(const QRectF &page, double dpmm, double *roomOut, const QString &view) const {
    int scale = 100;
    QRectF drawing;
    sheetTransform(page, dpmm, &scale, &drawing, view);
    if (!m_blockPlaces.contains(view)) {
        if (roomOut)
            *roomOut = page.height();
        return QRectF(drawing.right() + 6 * dpmm, page.top(), sidebarMm(m_paper) * dpmm, page.height());
    }
    // As tall as what is in it, where it was put in the room left.
    QImage scratch(1, 1, QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&scratch);
    const double w = insetMm(m_paper) * dpmm, room = drawing.height() - 4 * dpmm;
    const double h = std::min(room, titleBlock(painter, QPointF(), w, room, dpmm, kInsetScale, scale, false, nullptr, view));
    if (roomOut)
        *roomOut = room;
    const double x = drawing.left() + 2 * dpmm + blockPlace(view).x() * std::max(0.0, drawing.width() - w - 4 * dpmm);
    const double y = drawing.top() + 2 * dpmm + blockPlace(view).y() * std::max(0.0, drawing.height() - h - 4 * dpmm);
    return QRectF(x, y, w, h);
}

void Plan::paintSheet(QPainter &painter, const QRectF &page, double dpmm, QList<QPair<QString, QRectF>> *legendBoxes,
                      const QString &view) const {
    painter.save();
    int scale = 100;
    QRectF drawing;
    const QTransform t = sheetTransform(page, dpmm, &scale, &drawing, view);

    painter.setPen(QPen(Qt::black, 0.3 * dpmm));
    PlanStyle style = PlanRenderer::sheetStyle(dpmm, m_paper == QLatin1String("A4"));
    style.showIds = sheetLabelShown(view, QStringLiteral("id"));
    style.showPatch = sheetLabelShown(view, QStringLiteral("patch"));
    if (view == QLatin1String("top"))
        PlanRenderer::paint(painter, *this, t, drawing, style);
    else {
        painter.save();
        painter.setClipRect(drawing);
        // The rig as the 3D page draws it, from its models, square on.
        PlanRenderer::paintElevation(painter, *this, t, drawing, style, view, [&] { paintSketch3d(painter, drawing, dpmm, view, t); });
        painter.restore();
    }
    painter.setPen(QPen(Qt::black, 0.35 * dpmm));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(drawing);

    double room = 0;
    const QRectF block = sheetBlock(page, dpmm, &room, view);
    const bool onPlan = m_blockPlaces.contains(view);
    const double k = onPlan ? kInsetScale : 1;
    if (onPlan) {
        // Over the plan: on white, so the plan under it doesn't show through.
        painter.setPen(Qt::NoPen);
        painter.setBrush(Qt::white);
        painter.drawRect(block);
    }
    const double h = titleBlock(painter, block.topLeft(), block.width(), room, dpmm, k, scale, true, legendBoxes, view);
    painter.setPen(QPen(Qt::black, 0.35 * dpmm));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(QRectF(block.left(), block.top(), block.width(), std::min(block.height(), h)));
    painter.restore();
}

double Plan::titleBlock(QPainter &painter, const QPointF &at, double width, double room, double dpmm, double k, int scale,
                        bool draw, QList<QPair<QString, QRectF>> *legendBoxes, const QString &view) const {
    painter.save();
    // The same type whatever it is measured or drawn on.
    painter.setFont(QGuiApplication::font());
    const double mm = dpmm * k; // a millimetre of its text and spacing
    double y = at.y() + 6 * mm;
    const double x = at.x() + 5 * mm, w = width - 10 * mm, bottom = at.y() + room;
    auto write = [&](const QString &text, double sizeMm, bool bold, const QColor &color = Qt::black) {
        QFont font = painter.font();
        font.setPixelSize(std::max(1, int(sizeMm * mm)));
        font.setBold(bold);
        painter.setFont(font);
        painter.setPen(color);
        const QRectF r = painter.boundingRect(QRectF(x, y, w, 1e6), Qt::TextWordWrap, text);
        if (draw)
            painter.drawText(QRectF(x, y, w, r.height()), Qt::TextWordWrap, text);
        y += r.height() + sizeMm * mm * 0.4;
    };
    write(m_title.isEmpty() ? displayName() : m_title, 7, true);
    if (!m_venue.isEmpty())
        write(m_venue, 4.2, false);
    write(QLocale().toString(QDate::currentDate(), QLocale::LongFormat), 3.2, false, Qt::darkGray);
    write((m_freeScales.contains(view) ? tr("Scale about 1:%1 on %2") : tr("Scale 1:%1 on %2")).arg(scale).arg(m_paper), 3.2, false,
          Qt::darkGray);
    if (view != QLatin1String("top"))
        write(view == QLatin1String("front") ? tr("Front view, from the audience") : tr("Side view, from stage left"), 3.2,
              true);
    y += 4 * mm;

    // One entry per fixture type and mode, its name on as many lines as it takes.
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
    const double tx = x + 17 * mm, tw = w - 17 * mm;
    int listed = 0;
    for (const QString &key : legendKeys()) {
        if (!legend.contains(key))
            continue;
        const Entry &e = legend[key];
        QFont name = painter.font();
        name.setPixelSize(std::max(1, int(3.2 * mm)));
        name.setBold(true);
        QFont small = name;
        small.setBold(false);
        small.setPixelSize(std::max(1, int(2.7 * mm)));
        const QString title = QStringLiteral("%1 × %2").arg(e.count).arg(e.label);
        QString detail = tr("%1, %Ln channels", "", e.footprint).arg(e.mode);
        if (e.type && e.type->beamAngle > 0)
            detail += QStringLiteral("\n") + tr("Beam %1°").arg(QLocale().toString(e.type->beamAngle, 'g', 3));
        painter.setFont(name);
        const QRectF titleBox = painter.boundingRect(QRectF(tx, y, tw, 1e6), Qt::TextWordWrap, title);
        painter.setFont(small);
        const QRectF detailBox = painter.boundingRect(QRectF(tx, y, tw, 1e6), Qt::TextWordWrap, detail);
        const double height = std::max(14 * mm, titleBox.height() + detailBox.height() + 3 * mm);
        if (y + height > bottom - 8 * mm) {
            write(tr("and %Ln more types, in the report", "", int(legend.size()) - listed), 2.7, false, Qt::darkGray);
            break;
        }
        if (draw) {
            const double symbolPxPerMeter = e.type ? std::min(11 * mm / std::max(0.05, std::max(e.type->bounds().width(), e.type->bounds().height())), 1000.0 / 20 * mm)
                                                   : 30 * mm;
            PlanRenderer::paintSymbol(painter, e.type, QPointF(x + 7 * mm, y + 7 * mm), symbolPxPerMeter, 0,
                                      e.color.isValid() ? e.color : QColor(245, 245, 245), QColor(Qt::black),
                                      (m_paper == QLatin1String("A4") ? 0.12 : 0.18) * dpmm);
            painter.setFont(name);
            painter.setPen(Qt::black);
            painter.drawText(QRectF(tx, y, tw, titleBox.height()), Qt::TextWordWrap, title);
            painter.setFont(small);
            painter.setPen(Qt::darkGray);
            painter.drawText(QRectF(tx, y + titleBox.height() + 0.5 * mm, tw, detailBox.height()), Qt::TextWordWrap, detail);
        }
        if (legendBoxes)
            legendBoxes->append({key, QRectF(x, y, w, height)});
        y += height;
        ++listed;
    }
    painter.restore();
    return y - at.y() + 3 * mm;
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
    // Those chosen, their shares made to fill the width.
    struct Column { QString key; QString title; double share; Qt::Alignment align; };
    const QList<Column> every = {
        {QStringLiteral("id"), tr("ID"), 0.06, Qt::AlignRight}, {QStringLiteral("type"), tr("Type"), 0.31, Qt::AlignLeft},
        {QStringLiteral("mode"), tr("Mode"), 0.22, Qt::AlignLeft}, {QStringLiteral("channels"), tr("Ch."), 0.06, Qt::AlignRight},
        {QStringLiteral("patch"), tr("Patch"), 0.08, Qt::AlignRight}, {QStringLiteral("x"), tr("X"), 0.09, Qt::AlignRight},
        {QStringLiteral("y"), tr("Y"), 0.09, Qt::AlignRight}, {QStringLiteral("z"), tr("Z"), 0.09, Qt::AlignRight},
        {QStringLiteral("layer"), tr("Layer"), 0.14, Qt::AlignLeft}, {QStringLiteral("pipe"), tr("Pipe"), 0.14, Qt::AlignLeft},
        {QStringLiteral("gel"), tr("Gel"), 0.08, Qt::AlignLeft}, {QStringLiteral("purpose"), tr("Purpose"), 0.16, Qt::AlignLeft},
        {QStringLiteral("power"), tr("Power"), 0.08, Qt::AlignRight}, {QStringLiteral("weight"), tr("Weight"), 0.08, Qt::AlignRight},
    };
    QList<Column> columns;
    double total = 0;
    for (const Column &c : every)
        if (m_reportColumns.contains(c.key)) {
            columns.append(c);
            total += c.share;
        }
    for (Column &c : columns)
        c.share /= total;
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
        // Its own name after the type's, unless the type's already says it.
        const QString typeName = t ? t->label() : typeLabel(f.type);
        const bool named = !f.name.isEmpty() && !typeName.contains(f.name, Qt::CaseInsensitive);
        auto text = [&](const QString &key) -> QString {
            if (key == QLatin1String("id"))
                return f.fixtureId > 0 ? QString::number(f.fixtureId) : QString();
            if (key == QLatin1String("type"))
                return typeName + (named ? QStringLiteral(" · ") + f.name : QString());
            if (key == QLatin1String("mode"))
                return f.mode;
            if (key == QLatin1String("channels"))
                return QString::number(footprint(f));
            if (key == QLatin1String("patch"))
                return f.address > 0 ? QStringLiteral("%1.%2").arg(f.universe).arg(f.address, 3, 10, QLatin1Char('0')) : QStringLiteral("—");
            if (key == QLatin1String("x"))
                return metres(f.pos.x());
            if (key == QLatin1String("y"))
                return metres(f.pos.y());
            if (key == QLatin1String("z"))
                return metres(f.z);
            if (key == QLatin1String("layer")) {
                const Layer *l = layer(f.layer);
                return l ? l->name : QString();
            }
            if (key == QLatin1String("pipe")) {
                for (const Pipe &p : m_pipes)
                    if (p.uuid == f.pipe)
                        return p.name;
                return QString();
            }
            if (key == QLatin1String("gel"))
                return f.gel;
            if (key == QLatin1String("purpose"))
                return f.purpose;
            if (key == QLatin1String("power"))
                return t && t->power > 0 ? QStringLiteral("%1 W").arg(qRound(t->power)) : QString();
            if (key == QLatin1String("weight"))
                return t && t->weight > 0 ? QStringLiteral("%1 kg").arg(locale.toString(t->weight, 'f', 1)) : QString();
            return QString();
        };
        QStringList texts;
        for (const Column &c : columns)
            texts.append(text(c.key));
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
        // The pages chosen, in order, the report on as many as it takes.
        const QStringList pages = sheetPageList();
        int report = 0;
        for (int i = 0; i < pages.size(); ++i) {
            if (i > 0)
                pdf.newPage();
            paintSheetPage(painter, page, dpmm, pages[i], pages[i] == QLatin1String("report") ? report++ : 0);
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
