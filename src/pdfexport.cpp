// The plan as an A3 or A4 PDF at a standard scale, with a title block and a legend.

#include <QRegularExpression>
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
#include "sheetimage.h"
#include "truss.h"
#include "planrenderer.h"

namespace {
double sidebarMm(const QString &paper) { return paper == QLatin1String("A4") ? 64 : 80; }
// On the plan it is smaller: narrower, its text this much smaller.
double insetMm(const QString &paper) { return paper == QLatin1String("A4") ? 48 : 58; }
constexpr double kInsetScale = 0.72;

// A free scale as it prints: the next one drawings are made at when it is near
// (1:47 is 1:50), else a round one just over it (1:42 is 1:45), so the view
// still fits.
double roundScale(double s) {
    static const int known[] = {1, 2, 5, 10, 20, 25, 50, 75, 100, 125, 150, 200, 250, 300, 400, 500, 750, 1000, 1250, 1500, 2000, 2500, 5000};
    for (const int k : known)
        if (k >= s - 1e-9) {
            if (k <= s * 1.15)
                return k;
            break;
        }
    const double step = s < 20 ? 1 : s < 100 ? 5 : s < 1000 ? 10 : 50;
    return std::ceil(s / step - 1e-9) * step;
}
} // namespace

QTransform Plan::sheetTransform(const QRectF &page, double dpmm, int *scaleOut, QRectF *drawingOut, const QString &view) const {
    const PageScope scope(this, view);
    // Beside the title block, or the whole sheet when the block is on it.
    const bool onPlan = m_blockPlaces.contains(view);
    const double sidebar = onPlan ? 0 : sidebarMm(m_paper) * blockSize(view) * blockWidth(view) * dpmm + 6 * dpmm;
    const QRectF drawing(page.left(), page.top(), page.width() - sidebar, page.height());
    // The largest standard scale the whole plan fits at, or the part of it
    // chosen; an elevation all of it, from the floor up.
    const bool top = pageView(view) == QLatin1String("top");
    const QRectF extent = m_sheetAreas.contains(view) ? m_sheetAreas.value(view)
                        : !top ? extentInView(pageView(view)).adjusted(-1000, -800, 1000, 1200)
                               : this->extent().adjusted(-1000, -1500, 1000, 1500);
    const bool free = m_freeScales.contains(view);
    double scale = 500;
    if (free) {
        // What fills the drawing, at the scale drawings are made at nearest over it.
        scale = roundScale(std::max({1.0, extent.width() * dpmm / std::max(1.0, drawing.width()),
                                     extent.height() * dpmm / std::max(1.0, drawing.height())}));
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
    // Moved in its frame by hand: what was in the middle goes that way.
    center -= m_sheetOffsets.value(view);
    return PlanRenderer::transform(drawing, center, 1000.0 / scale * dpmm);
}

QRectF Plan::sheetBlock(const QRectF &page, double dpmm, double *roomOut, const QString &view) const {
    const PageScope scope(this, view);
    int scale = 100;
    QRectF drawing;
    sheetTransform(page, dpmm, &scale, &drawing, view);
    const double setHeight = blockHeight(view) * dpmm; // 0: as tall as what is in it
    QImage scratch(1, 1, QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&scratch);
    // Made shorter by hand, it keeps its heading and contacts whole: only
    // its legend gets shorter, the rest said to be in the report.
    const auto least = [&](double w, double k) { return titleBlock(painter, QPointF(), w, 0, dpmm, k, scale, false, nullptr, view); };
    if (!m_blockPlaces.contains(view)) {
        const double w = sidebarMm(m_paper) * blockSize(view) * blockWidth(view) * dpmm;
        const double h = setHeight > 0 ? std::min(page.height(), std::max(setHeight, least(w, blockSize(view)))) : page.height();
        if (roomOut)
            *roomOut = h;
        return QRectF(drawing.right() + 6 * dpmm, page.top(), w, h);
    }
    // As tall as what is in it (or as set), where it was put in the room left.
    const double w = insetMm(m_paper) * blockSize(view) * blockWidth(view) * dpmm, room = drawing.height() - 4 * dpmm;
    const double h = setHeight > 0 ? std::min(room, std::max(setHeight, least(w, kInsetScale * blockSize(view))))
                                   : std::min(room, titleBlock(painter, QPointF(), w, room, dpmm, kInsetScale * blockSize(view), scale, false, nullptr, view));
    if (roomOut)
        *roomOut = setHeight > 0 ? h : room;
    const double x = drawing.left() + 2 * dpmm + blockPlace(view).x() * std::max(0.0, drawing.width() - w - 4 * dpmm);
    const double y = drawing.top() + 2 * dpmm + blockPlace(view).y() * std::max(0.0, drawing.height() - h - 4 * dpmm);
    return QRectF(x, y, w, h);
}

QRectF Plan::sheetBlockFrame(const QRectF &page, double dpmm, const QString &view) const {
    const PageScope scope(this, view);
    double room = 0;
    QRectF block = sheetBlock(page, dpmm, &room, view);
    if (m_blockPlaces.contains(view) || blockHeight(view) > 0)
        return block;
    // Beside the drawing: as tall as what is in it.
    int scale = 100;
    sheetTransform(page, dpmm, &scale, nullptr, view);
    QImage scratch(1, 1, QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&scratch);
    block.setHeight(std::min(block.height(), titleBlock(painter, block.topLeft(), block.width(), room, dpmm, blockSize(view), scale, false,
                                                        nullptr, view)));
    return block;
}

void Plan::paintSheet(QPainter &painter, const QRectF &page, double dpmm, QList<QPair<QString, QRectF>> *legendBoxes,
                      const QString &view) const {
    painter.save();
    // What this page hides is left out of all of it, the legend too.
    const PageScope scope(this, view);
    int scale = 100;
    QRectF drawing;
    const QTransform t = sheetTransform(page, dpmm, &scale, &drawing, view);

    painter.setPen(QPen(Qt::black, 0.3 * dpmm));
    PlanStyle style = sheetStyle(view, dpmm);
    // Only finding where the legend is: the drawing under the plan is not wanted.
    style.showUnderlay = legendBoxes == nullptr;
    const QString base = pageView(view);
    if (base == QLatin1String("top"))
        PlanRenderer::paint(painter, *this, t, drawing, style);
    else {
        painter.save();
        painter.setClipRect(drawing);
        // The rig as the 3D page draws it, from its models, square on.
        PlanRenderer::paintElevation(painter, *this, t, drawing, style, base, [&] { paintSketch3d(painter, drawing, dpmm, base, t); });
        painter.restore();
    }
    // The page's own notes, over the drawing, inside its frame.
    painter.save();
    painter.setClipRect(drawing);
    paintSheetNotes(painter, t, style, view);
    painter.restore();
    painter.setPen(QPen(Qt::black, 0.35 * dpmm));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(drawing);

    double room = 0;
    const QRectF block = sheetBlock(page, dpmm, &room, view);
    const bool onPlan = m_blockPlaces.contains(view);
    const double k = (onPlan ? kInsetScale : 1) * blockSize(view);
    if (onPlan) {
        // Over the plan: on white, so the plan under it doesn't show through.
        painter.setPen(Qt::NoPen);
        painter.setBrush(Qt::white);
        painter.drawRect(block);
    }
    // Nothing past its frame, set short by hand or not.
    painter.save();
    painter.setClipRect(block.adjusted(-1, -1, 1, 1));
    const double h = titleBlock(painter, block.topLeft(), block.width(), room, dpmm, k, scale, true, legendBoxes, view);
    painter.restore();
    painter.setPen(QPen(Qt::black, 0.35 * dpmm));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(QRectF(block.left(), block.top(), block.width(), blockHeight(view) > 0 ? block.height() : std::min(block.height(), h)));
    painter.restore();
}

QList<Plan::NoteBox> Plan::paintSheetNotes(QPainter &painter, const QTransform &t, const PlanStyle &style, const QString &page) const {
    QList<NoteBox> boxes;
    for (const SheetNote &n : m_sheetNotes) {
        if (n.page != page)
            continue;
        Tape note;
        note.kind = QStringLiteral("note");
        note.a = n.at;
        note.b = n.tip;
        note.text = n.text;
        note.textSize = n.size;
        const QRectF frame = PlanRenderer::paintNote(painter, t, note, style.ink, style);
        const QPointF tip = t.map(n.tip);
        boxes.append({n.id, frame, tip, QLineF(t.map(n.at), tip).length() > 2 && !frame.contains(tip)});
    }
    return boxes;
}

PlanStyle Plan::sheetStyle(const QString &page, double dpmm) const {
    PlanStyle style = PlanRenderer::sheetStyle(dpmm, m_paper == QLatin1String("A4"));
    style.showIds = sheetLabelShown(page, QStringLiteral("id"));
    style.showPatch = sheetLabelShown(page, QStringLiteral("patch"));
    style.showDirections = sheetLabelShown(page, QStringLiteral("directions"));
    style.showHeights = sheetLabelShown(page, QStringLiteral("heights"));
    // Hidden by choice: kept as such, so plans from before show them.
    style.showHoistLabels = !sheetLabelShown(page, QStringLiteral("hoistsHidden"));
    style.fixtureLine = pageLine(page, QStringLiteral("fixtures"));
    style.structureLine = pageLine(page, QStringLiteral("structure"));
    return style;
}

double Plan::titleBlock(QPainter &painter, const QPointF &at, double width, double room, double dpmm, double k, int scale,
                        bool draw, QList<QPair<QString, QRectF>> *legendBoxes, const QString &view) const {
    painter.save();
    // The same type whatever it is measured or drawn on.
    painter.setFont(QGuiApplication::font());
    const double mm = dpmm * k; // a millimetre of its text and spacing
    double y = at.y() + 6 * mm;
    const double x = at.x() + 5 * mm, w = width - 10 * mm, bottom = at.y() + room;
    double left = x; // where its text starts: past the logos, for the contacts
    // A thin line across it, between its parts.
    const auto rule = [&] {
        if (!draw)
            return;
        painter.setPen(QPen(Qt::black, 0.2 * mm));
        painter.drawLine(QPointF(x, y), QPointF(x + w, y));
    };
    auto write = [&](const QString &text, double sizeMm, bool bold, const QColor &color = Qt::black) {
        const double wide = x + w - left;
        QFont font = painter.font();
        font.setPixelSize(std::max(1, int(sizeMm * mm)));
        font.setBold(bold);
        painter.setFont(font);
        painter.setPen(color);
        // A word wider than the room (a long mail beside a logo) is broken, not cut off.
        int flags = Qt::TextWordWrap;
        QRectF r = painter.boundingRect(QRectF(left, y, wide, 1e6), flags, text);
        if (r.width() > wide + 0.5) {
            flags = Qt::TextWrapAnywhere;
            r = painter.boundingRect(QRectF(left, y, wide, 1e6), flags, text);
        }
        if (draw)
            painter.drawText(QRectF(left, y, wide, r.height()), flags, text);
        y += r.height() + sizeMm * mm * 0.4;
    };
    write(m_title.isEmpty() ? displayName() : m_title, 7, true);
    if (!m_venue.isEmpty())
        write(m_venue, 4.2, false);
    if (m_dateShown)
        write(QLocale().toString(QDate::currentDate(), QLocale::LongFormat), 3.2, false, Qt::darkGray);
    write(tr("Scale 1:%1 on %2").arg(scale).arg(m_paper), 3.2, false,
          Qt::darkGray);
    if (m_isLaidFlat)
        write(tr("Tilted structures laid flat, as put together on the ground"), 3.2, true);
    if (pageView(view) != QLatin1String("top"))
        write(pageView(view) == QLatin1String("front") ? tr("Front view, from the audience") : tr("Side view, from stage left"), 3.2,
              true);
    // The page's own name, under what it shows.
    if (const QString name = pageName(view); !name.isEmpty())
        write(name, 4.2, true);
    // Whom to call, when asked for: each under a rule, their logo beside
    // their name, role, company, phone and mail.
    QList<Contact> shown;
    for (const Contact &c : m_contacts)
        if (!c.isEmpty())
            shown.append(c);
    if (m_contactsShown && !shown.isEmpty()) {
        // The logos in a column on the left, as wide as the widest of them, the
        // text of all the contacts lined up after it.
        const QSizeF most(std::min(0.4 * w, 22 * mm), 14 * mm);
        double logos = 0;
        for (const Contact &c : shown)
            if (SheetImage::isValid(c.logo))
                logos = std::max(logos, SheetImage::fitted(c.logo, QRectF(QPointF(), most), Qt::AlignLeft | Qt::AlignTop).width());
        for (const Contact &c : shown) {
            y += 2 * mm;
            rule();
            y += 2.5 * mm;
            double under = y;
            if (SheetImage::isValid(c.logo)) {
                const QRectF box(QPointF(x, y), most);
                under = SheetImage::fitted(c.logo, box, Qt::AlignLeft | Qt::AlignTop).bottom();
                if (draw)
                    SheetImage::paint(painter, c.logo, box, Qt::AlignLeft | Qt::AlignTop);
            }
            left = logos > 0 ? x + logos + 3 * mm : x;
            const QString name = QStringList{c.firstName, c.lastName.toUpper()}.join(QLatin1Char(' ')).trimmed();
            if (!name.isEmpty())
                write(name, 3.6, true);
            // Its role beside its company, as its phone and mail are written.
            QStringList roleCompany;
            if (!c.role.isEmpty())
                roleCompany << c.role;
            if (!c.company.isEmpty())
                roleCompany << c.company;
            if (!roleCompany.isEmpty())
                write(roleCompany.join(QStringLiteral(" · ")), 3.2, false);
            if (!c.phone.isEmpty())
                write(c.phone, 3.2, false);
            if (!c.email.isEmpty())
                write(c.email, 3.2, false);
            left = x;
            y = std::max(y, under);
        }
    }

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
    // Under a rule of its own.
    y += 2 * mm;
    if (!legend.isEmpty())
        rule();
    y += 3 * mm;
    // As many columns as its width takes (a wider block: more side by side),
    // filled a row at a time, each row as tall as its tallest entry.
    const double gap = 4 * mm;
    const int columns = std::max(1, int((w + gap) / (55 * mm + gap)));
    const double cw = (w - gap * (columns - 1)) / columns;
    QFont name = painter.font();
    name.setPixelSize(std::max(1, int(3.2 * mm)));
    name.setBold(true);
    QFont small = name;
    small.setBold(false);
    small.setPixelSize(std::max(1, int(2.7 * mm)));
    struct Laid { QString key; const Entry *e; QString title, detail; double titleH, detailH, height; };
    QList<Laid> laid;
    for (const QString &key : legendKeys()) {
        if (!legend.contains(key))
            continue;
        const Entry &e = legend[key];
        // As written by hand for its type where it is (one standing in for
        // another), else from its GDTF file.
        const QVariantMap own = m_legendTexts.value(key.section(QLatin1Char('\n'), 0, 0));
        const auto ownOr = [&](const char *field, const QString &fallback) {
            const QString v = own.value(QLatin1String(field)).toString();
            return v.isEmpty() ? fallback : v;
        };
        const QString title = QStringLiteral("%1 × %2").arg(e.count).arg(ownOr("name", e.label));
        const QString mode = ownOr("mode", e.mode);
        QString detail;
        if (const QString channels = own.value(QStringLiteral("channels")).toString(); !channels.isEmpty()) {
            bool number = false;
            const int n = channels.toInt(&number);
            detail = number ? tr("%1, %Ln channels", "", n).arg(mode) : QStringLiteral("%1, %2").arg(mode, channels);
        } else {
            detail = tr("%1, %Ln channels", "", e.footprint).arg(mode);
        }
        if (const QString beam = own.value(QStringLiteral("beam")).toString(); !beam.isEmpty()) {
            // Typed as a reach ("10-53", "10–53"): a zoom.
            static const QRegularExpression reach(QStringLiteral("^\\s*([0-9.,]+)\\s*[-\u2013\u2014]\\s*([0-9.,]+)\\s*$"));
            const QString bare = QString(beam).remove(QChar(0x00B0)).trimmed();
            const QRegularExpressionMatch m = reach.match(bare);
            detail += QStringLiteral("\n") + (m.hasMatch() ? tr("Zoom %1°").arg(m.captured(1) + QChar(0x2013) + m.captured(2)) : tr("Beam %1°").arg(bare));
        }
        else if (e.type && e.type->hasZoom())
            detail += QStringLiteral("\n") + tr("Zoom %1°").arg(e.type->beamText());
        else if (e.type && e.type->beamAngle > 0)
            detail += QStringLiteral("\n") + tr("Beam %1°").arg(e.type->beamText());
        if (const QString note = own.value(QStringLiteral("note")).toString(); !note.isEmpty())
            detail += QStringLiteral("\n") + note;
        const double tw = cw - 17 * mm;
        painter.setFont(name);
        const double titleH = painter.boundingRect(QRectF(0, 0, tw, 1e6), Qt::TextWordWrap, title).height();
        painter.setFont(small);
        const double detailH = painter.boundingRect(QRectF(0, 0, tw, 1e6), Qt::TextWordWrap, detail).height();
        laid.append({key, &e, title, detail, titleH, detailH, std::max(14 * mm, titleH + detailH + 3 * mm)});
    }
    int listed = 0;
    for (int row = 0; row * columns < laid.size(); ++row) {
        double height = 0;
        for (int c = 0; c < columns && row * columns + c < laid.size(); ++c)
            height = std::max(height, laid[row * columns + c].height);
        if (y + height > bottom - 8 * mm) {
            write(tr("and %Ln more types, in the report", "", int(legend.size()) - listed), 2.7, false, Qt::darkGray);
            break;
        }
        for (int c = 0; c < columns && row * columns + c < laid.size(); ++c) {
            const Laid &l = laid[row * columns + c];
            const Entry &e = *l.e;
            const double cx = x + c * (cw + gap), tx = cx + 17 * mm, tw = cw - 17 * mm;
            if (draw) {
                // Turned as asked for its type, still fitting its 11 mm square.
                const double turned = m_legendRotations.value(l.key.section(QLatin1Char('\n'), 0, 0));
                const QRectF seen = e.type ? QTransform().rotate(-turned).mapRect(e.type->bounds()) : QRectF();
                const double symbolPxPerMeter = e.type ? std::min(11 * mm / std::max(0.05, std::max(seen.width(), seen.height())), 1000.0 / 20 * mm)
                                                       : 30 * mm;
                PlanRenderer::paintSymbol(painter, e.type, QPointF(cx + 7 * mm, y + 7 * mm), symbolPxPerMeter, turned,
                                          e.color.isValid() ? e.color : QColor(245, 245, 245), QColor(Qt::black),
                                          (m_paper == QLatin1String("A4") ? 0.12 : 0.18) * dpmm);
                painter.setFont(name);
                painter.setPen(Qt::black);
                painter.drawText(QRectF(tx, y, tw, l.titleH), Qt::TextWordWrap, l.title);
                painter.setFont(small);
                painter.setPen(Qt::darkGray);
                painter.drawText(QRectF(tx, y + l.titleH + 0.5 * mm, tw, l.detailH), Qt::TextWordWrap, l.detail);
            }
            if (legendBoxes)
                legendBoxes->append({l.key, QRectF(cx, y, cw, l.height)});
            ++listed;
        }
        y += height;
    }
    painter.restore();
    return y - at.y() + 3 * mm;
}

namespace {
// The report's rows, in paper millimetres.
constexpr double kReportTop = 24, kReportRow = 5.2, kReportBottom = 8;
// A type that runs onto the next page starts on this one when this many of its lines fit.
constexpr int kReportRunOn = 4;

int reportRows(double pageHeightMm) {
    return std::max(1, int((pageHeightMm - kReportTop - kReportBottom) / kReportRow));
}

struct ReportColumn { QString key; QString title; double share; Qt::Alignment align; };

// The columns chosen, in their order, their shares made to fill the width.
QList<ReportColumn> reportColumnsOf(const QStringList &keys) {
    const QList<ReportColumn> every = {
        {QStringLiteral("id"), Plan::tr("ID"), 0.06, Qt::AlignRight}, {QStringLiteral("type"), Plan::tr("Type"), 0.31, Qt::AlignLeft},
        {QStringLiteral("mode"), Plan::tr("Mode"), 0.22, Qt::AlignLeft}, {QStringLiteral("channels"), Plan::tr("Ch."), 0.06, Qt::AlignRight},
        {QStringLiteral("patch"), Plan::tr("Patch"), 0.08, Qt::AlignRight}, {QStringLiteral("x"), Plan::tr("X"), 0.09, Qt::AlignRight},
        {QStringLiteral("y"), Plan::tr("Y"), 0.09, Qt::AlignRight}, {QStringLiteral("z"), Plan::tr("Z"), 0.09, Qt::AlignRight},
        {QStringLiteral("layer"), Plan::tr("Layer"), 0.14, Qt::AlignLeft}, {QStringLiteral("pipe"), Plan::tr("Pipe"), 0.14, Qt::AlignLeft},
        {QStringLiteral("group"), Plan::tr("Group name"), 0.14, Qt::AlignLeft},
        {QStringLiteral("gel"), Plan::tr("Gel"), 0.08, Qt::AlignLeft}, {QStringLiteral("purpose"), Plan::tr("Purpose"), 0.16, Qt::AlignLeft},
        {QStringLiteral("power"), Plan::tr("Power"), 0.08, Qt::AlignRight}, {QStringLiteral("weight"), Plan::tr("Weight"), 0.08, Qt::AlignRight},
    };
    QList<ReportColumn> columns;
    double total = 0;
    for (const QString &key : keys)
        for (const ReportColumn &c : every)
            if (c.key == key) {
                columns.append(c);
                total += c.share;
            }
    for (ReportColumn &c : columns)
        c.share /= total;
    return columns;
}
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
    // Then each type together, where its first one comes.
    QHash<QString, int> first;
    for (int i = 0; i < out.size(); ++i)
        first.insert(out[i]->type, std::min(first.value(out[i]->type, i), i));
    std::stable_sort(out.begin(), out.end(),
                     [&](const Fixture *a, const Fixture *b) { return first.value(a->type) < first.value(b->type); });
    return out;
}

QList<QList<int>> Plan::layoutBlocks(const QList<int> &sizes, int rows) {
    QList<QList<int>> pages;
    if (sizes.isEmpty())
        return pages;
    rows = std::max(1, rows);
    pages.append(QList<int>());
    int next = 0;
    for (const int n : sizes) {
        const int used = int(pages.last().size());
        const int room = rows - used - (used > 0 ? 1 : 0);
        // On a new page when it doesn't fit here but would there, or when too
        // little of one that takes more than a page would be here.
        if (used > 0 && n > room && (n <= rows || room < kReportRunOn))
            pages.append(QList<int>());
        else if (used > 0)
            pages.last().append(-1);
        for (int i = 0; i < n; ++i) {
            if (pages.last().size() >= rows)
                pages.append(QList<int>());
            pages.last().append(next++);
        }
    }
    return pages;
}

QList<QList<int>> Plan::reportLayout(double pageHeightMm) const {
    const QList<const Fixture *> fixtures = reportFixtures();
    QList<int> sizes;
    for (int i = 0; i < fixtures.size(); ++i)
        if (i == 0 || fixtures[i]->type != fixtures[i - 1]->type)
            sizes.append(1);
        else
            ++sizes.last();
    return layoutBlocks(sizes, reportRows(pageHeightMm));
}

int Plan::reportPageCount() const {
    return int(reportLayout(paperSize().height() - 20).size());
}

QList<Plan::ReportColumnEdge> Plan::reportColumnEdges(double width) const {
    QList<ReportColumnEdge> out;
    double x = 0;
    for (const ReportColumn &c : reportColumnsOf(m_reportColumns)) {
        out.append({c.key, x, x + c.share * width});
        x += c.share * width;
    }
    return out;
}

QPair<double, double> Plan::reportHeading(double top, double dpmm) {
    return {top + (kReportTop - kReportRow) * dpmm, top + kReportTop * dpmm};
}

void Plan::paintReport(QPainter &painter, const QRectF &page, double dpmm, int index) const {
    painter.save();
    const QList<const Fixture *> fixtures = reportFixtures();
    const QList<QList<int>> layout = reportLayout(page.height() / dpmm);
    const int pages = std::max(1, int(layout.size()));
    const QList<int> lines = layout.value(index);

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

    const QList<ReportColumn> columns = reportColumnsOf(m_reportColumns);
    const double pad = 1.2 * dpmm;
    double top = reportHeading(page.top(), dpmm).first;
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
    for (const ReportColumn &c : columns)
        titles.append(c.title);
    cells(titles, top, font(3, true), Qt::black);
    painter.setPen(QPen(Qt::black, 0.3 * dpmm));
    painter.drawLine(QPointF(page.left(), top + row), QPointF(page.right(), top + row));
    top += row;

    const QLocale locale;
    // Never "-0.00".
    const auto metres = [&](double mm) { return locale.toString(std::abs(mm) < 5 ? 0.0 : mm / 1000.0, 'f', 2); };
    const QHash<QString, int> heads = structureHeads();
    const QHash<QString, QString> groups = groupLabels();
    // Shaded every other line of a type, its first one plain.
    int stripe = 0;
    for (int line = 0; line < lines.size(); ++line) {
        if (lines[line] < 0) {
            stripe = 0;
            continue;
        }
        const Fixture &f = *fixtures[lines[line]];
        const double y = top + line * row;
        if (stripe++ % 2 == 1) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(244, 244, 244));
            painter.drawRect(QRectF(page.left(), y, page.width(), row));
        }
        const GdtfType *t = m_library ? m_library->visual(f.type) : nullptr;
        // Its own name after the type's, unless the type's already says it.
        // Its type as the legend calls it when written there by hand.
        const QVariantMap own = m_legendTexts.value(f.type);
        const QString ownName = own.value(QStringLiteral("name")).toString();
        const QString typeName = !ownName.isEmpty() ? ownName : t ? t->label() : typeLabel(f.type);
        const bool named = ownName.isEmpty() && !f.name.isEmpty() && !typeName.contains(f.name, Qt::CaseInsensitive);
        auto text = [&](const QString &key) -> QString {
            if (key == QLatin1String("id"))
                return f.fixtureId > 0 ? QString::number(f.fixtureId) : QString();
            if (key == QLatin1String("type"))
                return typeName + (named ? QStringLiteral(" · ") + f.name : QString());
            if (key == QLatin1String("mode"))
                return own.value(QStringLiteral("mode")).toString().isEmpty() ? f.mode : own.value(QStringLiteral("mode")).toString();
            if (key == QLatin1String("channels"))
                return own.value(QStringLiteral("channels")).toString().isEmpty() ? QString::number(footprint(f))
                                                                                    : own.value(QStringLiteral("channels")).toString();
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
                const auto it = heads.constFind(f.pipe);
                return it != heads.cend() ? m_pipes[*it].name : QString();
            }
            if (key == QLatin1String("group"))
                return groupPath(f.group, groups);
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
        for (const ReportColumn &c : columns)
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
    const int shown = int(lines.size());
    painter.drawLine(QPointF(page.left(), top + shown * row), QPointF(page.right(), top + shown * row));
    painter.setFont(font(2.6, false));
    painter.setPen(Qt::gray);
    painter.drawText(QRectF(page.left(), page.bottom() - 5 * dpmm, page.width(), 5 * dpmm), Qt::AlignRight | Qt::AlignVCenter,
                     QStringLiteral("LXPlot"));
    painter.restore();
}

namespace {
QString kilos(double kg) {
    return QStringLiteral("%1 kg").arg(QLocale().toString(kg, 'f', 1));
}
} // namespace

QList<QList<Plan::PositionLine>> Plan::positionBlocks() const {
    QList<QList<PositionLine>> blocks;
    const QList<Position> all = positions();
    double flownFixtures = 0, flownStructure = 0;
    bool flownUnknown = false;
    // Totals left short by something without a weight are starred.
    const auto total = [](double kg, bool unknown) {
        return unknown && kg <= 0 ? QStringLiteral("?") : kilos(kg) + (unknown ? QStringLiteral(" *") : QString());
    };
    for (const Position &p : all) {
        QList<PositionLine> lines;
        const bool fixturesUnknown = std::any_of(p.fixtures.cbegin(), p.fixtures.cend(), [](const PositionItem &i) { return i.each < 0; });
        const bool structureUnknown = std::any_of(p.structure.cbegin(), p.structure.cend(), [](const PositionItem &i) { return i.each < 0; });
        lines.append({PositionLine::Heading,
                      {QStringList{p.name, p.trim, p.reach}.filter(QRegularExpression(QStringLiteral("\\S"))).join(QStringLiteral("  ·  ")), QString(), QString(),
                       p.fixtures.isEmpty() ? QString() : total(p.fixtureWeight, fixturesUnknown),
                       p.structure.isEmpty() ? QString() : total(p.structureWeight, structureUnknown),
                       total(p.fixtureWeight + p.structureWeight, p.unknown)}});
        for (const PositionItem &i : p.fixtures)
            lines.append({PositionLine::Item,
                          {i.label, QString::number(i.count), i.each < 0 ? QStringLiteral("?") : kilos(i.each),
                           i.each < 0 ? QStringLiteral("?") : kilos(i.each * i.count), QString(), QString()}});
        for (const PositionItem &i : p.structure)
            lines.append({PositionLine::Item,
                          {i.label, QString::number(i.count), i.each < 0 ? QStringLiteral("?") : kilos(i.each), QString(),
                           i.each < 0 ? QStringLiteral("?") : kilos(i.each * i.count), QString()}});
        // On its hoists, as worked out: what each holds, how hard its truss works.
        for (const StructureLoad &s : structureLoads()) {
            if (s.name != p.name)
                continue;
            if (!s.ok) {
                lines.append({PositionLine::Item, {s.error, QString(), QString(), QString(), QString(), QString()}});
                continue;
            }
            for (const HoistLoad &h : s.hoists) {
                const Hoist *hoist = this->hoist(h.uuid);
                if (!hoist)
                    continue;
                const QString text = h.slack ? tr("%1: slack, it holds nothing").arg(hoist->name)
                                   : h.kg > hoist->capacity ? tr("%1: %2 kg of %3, over its limit").arg(hoist->name, QLocale().toString(qRound(h.kg)), QLocale().toString(qRound(hoist->capacity)))
                                                            : tr("%1: %2 kg of %3").arg(hoist->name, QLocale().toString(qRound(h.kg)), QLocale().toString(qRound(hoist->capacity)));
                lines.append({PositionLine::Item, {text, QString(), QString(), QString(), QString(), QString()}});
                if (s.ok)
                    lines.append({PositionLine::Item, {h.anchorSideKg >= 0.5
                                                           ? tr("  its anchor takes %1 kg down and %2 kg sideways, with its hoist and chain")
                                                                 .arg(QLocale().toString(qRound(h.anchorDownKg)), QLocale().toString(qRound(h.anchorSideKg)))
                                                           : tr("  its anchor takes %1 kg, with its hoist and chain").arg(QLocale().toString(qRound(h.anchorKg))),
                                                       QString(), QString(), QString(), QString(), QString()}});
            }
            if (s.momentRatio >= 0)
                lines.append({PositionLine::Item,
                              {tr("Bending: %1 kN·m, %2 of what %3 allows").arg(QLocale().toString(s.moment, 'f', 2),
                                   QStringLiteral("%1 %").arg(qRound(s.momentRatio * 100)), s.truss),
                               QString(), QString(), QString(), QString(), QString()}});
        }
        blocks.append(lines);
        if (!p.floor) {
            flownFixtures += p.fixtureWeight;
            flownStructure += p.structureWeight;
            flownUnknown = flownUnknown || p.unknown;
        }
    }
    if (all.isEmpty())
        return blocks;
    // What hangs, and with the floor.
    QList<PositionLine> totals;
    double fixtures = 0, structure = 0;
    bool unknown = false;
    for (const Position &p : all) {
        fixtures += p.fixtureWeight;
        structure += p.structureWeight;
        unknown = unknown || p.unknown;
    }
    totals.append({PositionLine::Total,
                   {tr("Flown"), QString(), QString(), total(flownFixtures, flownUnknown), total(flownStructure, flownUnknown),
                    total(flownFixtures + flownStructure, flownUnknown)}});
    if (all.last().floor)
        totals.append({PositionLine::Total,
                       {tr("With the floor"), QString(), QString(), total(fixtures, unknown), total(structure, unknown),
                        total(fixtures + structure, unknown)}});
    blocks.append(totals);
    return blocks;
}

int Plan::positionReportPageCount() const {
    QList<int> sizes;
    for (const QList<PositionLine> &b : positionBlocks())
        sizes.append(int(b.size()));
    return int(layoutBlocks(sizes, reportRows(paperSize().height() - 20)).size());
}

void Plan::paintPositionReport(QPainter &painter, const QRectF &page, double dpmm, int index) const {
    painter.save();
    const QList<QList<PositionLine>> blocks = positionBlocks();
    QList<PositionLine> flat;
    QList<int> sizes;
    for (const QList<PositionLine> &b : blocks) {
        flat.append(b);
        sizes.append(int(b.size()));
    }
    const QList<QList<int>> layout = layoutBlocks(sizes, reportRows(page.height() / dpmm));
    const int pages = std::max(1, int(layout.size()));
    const QList<int> lines = layout.value(index);
    bool unknown = false;
    for (const PositionLine &l : std::as_const(flat))
        unknown = unknown || l.texts.join(QString()).contains(QLatin1Char('?'));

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
                     tr("Weight by position") + (m_venue.isEmpty() ? QString() : QStringLiteral(" · ") + m_venue));
    painter.setFont(font(3, false));
    painter.setPen(Qt::darkGray);
    painter.drawText(QRectF(page.left(), page.top(), page.width(), 9 * dpmm), Qt::AlignRight | Qt::AlignVCenter,
                     tr("Page %1 of %2").arg(index + 1).arg(pages));
    painter.drawText(QRectF(page.left(), page.top() + 9 * dpmm, page.width(), 6 * dpmm), Qt::AlignRight | Qt::AlignVCenter,
                     QLocale().toString(QDate::currentDate(), QLocale::ShortFormat));

    const QList<ReportColumn> columns = {
        {QString(), tr("Position"), 0.42, Qt::AlignLeft}, {QString(), tr("Qty"), 0.07, Qt::AlignRight},
        {QString(), tr("Each"), 0.11, Qt::AlignRight},    {QString(), tr("Fixtures"), 0.13, Qt::AlignRight},
        {QString(), tr("Structure"), 0.13, Qt::AlignRight}, {QString(), tr("Total"), 0.14, Qt::AlignRight},
    };
    const double pad = 1.2 * dpmm;
    const double row = kReportRow * dpmm;
    double top = reportHeading(page.top(), dpmm).first;
    auto cells = [&](const QStringList &texts, double y, const QFont &f, double indent) {
        painter.setFont(f);
        painter.setPen(Qt::black);
        double x = page.left();
        for (int i = 0; i < columns.size(); ++i) {
            const double w = columns[i].share * page.width();
            const QRectF r(x + pad + (i == 0 ? indent : 0), y, w - 2 * pad - (i == 0 ? indent : 0), row);
            painter.drawText(r, columns[i].align | Qt::AlignVCenter, QFontMetricsF(f).elidedText(texts.value(i), Qt::ElideRight, r.width()));
            x += w;
        }
    };
    QStringList titles;
    for (const ReportColumn &c : columns)
        titles.append(c.title);
    cells(titles, top, font(3, true), 0);
    painter.setPen(QPen(Qt::black, 0.3 * dpmm));
    painter.drawLine(QPointF(page.left(), top + row), QPointF(page.right(), top + row));
    top += row;

    for (int line = 0; line < lines.size(); ++line) {
        if (lines[line] < 0)
            continue;
        const PositionLine &l = flat[lines[line]];
        const double y = top + line * row;
        if (l.kind == PositionLine::Heading) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(236, 236, 236));
            painter.drawRect(QRectF(page.left(), y, page.width(), row));
            cells(l.texts, y, font(3, true), 0);
        } else if (l.kind == PositionLine::Total) {
            painter.setPen(QPen(Qt::black, 0.2 * dpmm));
            painter.drawLine(QPointF(page.left(), y), QPointF(page.right(), y));
            cells(l.texts, y, font(3.1, true), 0);
        } else {
            cells(l.texts, y, font(2.9, false), 4 * dpmm);
        }
    }
    painter.setPen(QPen(Qt::black, 0.2 * dpmm));
    painter.drawLine(QPointF(page.left(), top + lines.size() * row), QPointF(page.right(), top + lines.size() * row));
    painter.setFont(font(2.6, false));
    painter.setPen(Qt::gray);
    if (unknown)
        painter.drawText(QRectF(page.left(), page.bottom() - 5 * dpmm, page.width() * 0.8, 5 * dpmm), Qt::AlignLeft | Qt::AlignVCenter,
                         tr("? no weight in its GDTF file or the truss catalogue · * a total without it"));
    painter.drawText(QRectF(page.left(), page.bottom() - 5 * dpmm, page.width(), 5 * dpmm), Qt::AlignRight | Qt::AlignVCenter,
                     QStringLiteral("LXPlot"));
    painter.restore();
}

bool Plan::exportPdf(const QString &path, const QString &part) {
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
        pdf.setCreator(QStringLiteral("LXPlot"));

        // The pages chosen, in order, the report on as many as it takes;
        // each drawing lying across or standing up, as chosen for it.
        const QStringList pages = sheetPageList(part);
        QHash<QString, int> report; // each kind's pages so far
        const auto orientation = [&](int i) {
            return pagePortrait(pages[i], report.value(pages[i])) ? QPageLayout::Portrait : QPageLayout::Landscape;
        };
        if (!pages.isEmpty())
            pdf.setPageOrientation(orientation(0));
        QPainter painter(&pdf);
        const double dpmm = 300 / 25.4; // device pixels per millimetre of paper
        for (int i = 0; i < pages.size(); ++i) {
            if (i > 0) {
                pdf.setPageOrientation(orientation(i));
                pdf.newPage();
            }
            const QRectF page(0, 0, pdf.width(), pdf.height());
            paintSheetPage(painter, page, dpmm, pages[i], report[pages[i]]++);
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
