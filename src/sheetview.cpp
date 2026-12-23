#include "sheetview.h"

#include <algorithm>
#include <cmath>

#include <QImage>
#include <QPainter>
#include <QQuaternion>
#include <QVector3D>

#include "plan.h"
#include "planrenderer.h"

namespace {
// Room around the sheet, in pixels, and the paper's margins, in millimetres.
constexpr double kGap = 24;
constexpr double kMargin = 10;
}

SheetView::SheetView(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
}

void SheetView::setPlan(Plan *plan) {
    if (m_plan == plan)
        return;
    if (m_plan)
        disconnect(m_plan, nullptr, this, nullptr);
    m_plan = plan;
    if (m_plan)
        connect(m_plan, &Plan::changed, this, [this] {
            countPages();
            update();
        });
    if (m_plan)
        connect(m_plan, &Plan::sketchCameraMoved, this, [this] {
            if (kind() == QLatin1String("3d"))
                update();
        });
    countPages();
    emit planChanged();
    update();
}

void SheetView::setPage(int page) {
    m_wanted = page;
    page = std::clamp(page, 0, std::max(0, m_pageCount - 1));
    if (page == m_page)
        return;
    m_page = page;
    emit pageChanged();
    update();
}

void SheetView::countPages() {
    // The pages chosen, the report's as many as it takes. Shown again: the
    // same kind where it went.
    const QString was = kind();
    const QStringList pages = m_plan ? m_plan->sheetPageList() : QStringList{QStringLiteral("top")};
    const bool changed = pages != m_pages;
    const QStringList before = m_pages;
    m_pages = pages;
    if (int(m_pages.size()) != m_pageCount) {
        m_pageCount = int(m_pages.size());
        emit pageCountChanged();
    }
    if (m_thumbnail)
        m_page = m_wanted;
    else if (changed && !was.isEmpty() && m_pages.value(m_page) != was && m_pages.contains(was))
        m_page = int(m_pages.indexOf(was));
    else if (changed && !was.isEmpty() && !m_pages.contains(was)) {
        // Its kind taken out (laid flat unticked): the page before it still
        // there, the plan for the laid flat one; else what took its place.
        for (int i = std::min(m_page, int(before.size())) - 1; i >= 0; --i)
            if (m_pages.contains(before[i])) {
                m_page = int(m_pages.indexOf(before[i]));
                break;
            }
    }
    if (m_page >= m_pageCount)
        m_page = std::max(0, m_pageCount - 1);
    if (changed)
        emit pageChanged();
}

bool SheetView::drawing() const {
    return Plan::isDrawingPage(kind());
}

void SheetView::show(const QString &kind, int index) {
    // The index-th of that kind, or its last.
    int last = -1, seen = 0;
    for (int i = 0; i < m_pages.size(); ++i)
        if (m_pages[i] == kind) {
            last = i;
            if (seen++ == index)
                break;
        }
    if (last >= 0)
        setPage(last);
}

void SheetView::setThumbnail(bool on) {
    if (on == m_thumbnail)
        return;
    m_thumbnail = on;
    countPages();
    emit pageChanged();
    update();
}

void SheetView::zoomAt(double factor, double x, double y) {
    const double zoom = std::clamp(m_zoom * factor, 1.0, 12.0);
    const double f = zoom / m_zoom;
    // The point under the pointer stays put: offsets from the center scale with the zoom.
    const QPointF c(width() / 2, height() / 2);
    const QPointF p(x, y);
    m_pan = p - c - (p - c - m_pan) * f;
    m_zoom = zoom;
    if (m_zoom <= 1.0001)
        m_pan = {};
    update();
}

void SheetView::panBy(double dx, double dy) {
    if (m_zoom <= 1.0001)
        return;
    m_pan += QPointF(dx, dy);
    update();
}

void SheetView::reset() {
    m_zoom = 1;
    m_pan = {};
    update();
}

QRectF SheetView::content(double *dpmmOut) const {
    if (!m_plan)
        return {};
    const QSizeF paper = m_plan->pageSize(kind(), reportIndex());
    const double gap = m_thumbnail ? 2 : kGap;
    if (width() <= 2 * gap || height() <= 2 * gap)
        return {};
    const double dpmm = std::min((width() - 2 * gap) / paper.width(), (height() - 2 * gap) / paper.height()) * m_zoom;
    const QSizeF size = paper * dpmm;
    const QRectF sheet(QPointF((width() - size.width()) / 2, (height() - size.height()) / 2) + m_pan, size);
    if (dpmmOut)
        *dpmmOut = dpmm;
    return sheet.adjusted(kMargin * dpmm, kMargin * dpmm, -kMargin * dpmm, -kMargin * dpmm);
}

QVariantMap SheetView::labelAt(double x, double y) const {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (!drawing() || page.isEmpty())
        return {};
    const QString key = kind(), view = Plan::pageView(key);
    // What the page hides has no labels on it.
    const Plan::PageScope scope(m_plan, key);
    QRectF drawing;
    const QTransform t = m_plan->sheetTransform(page, dpmm, nullptr, &drawing, key);
    // Drawn again where nothing shows, to see where the labels went.
    QImage scratch(1, 1, QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&scratch);
    QList<PlanRenderer::LabelBox> labels;
    PlanStyle style = m_plan->sheetStyle(key, dpmm);
    style.showUnderlay = false; // it has no labels, and takes long to draw
    if (view == QLatin1String("top"))
        PlanRenderer::paint(painter, *m_plan, t, drawing, style, &labels);
    else
        PlanRenderer::paintElevation(painter, *m_plan, t, drawing, style, view, [] {}, &labels);
    for (int i = int(labels.size()) - 1; i >= 0; --i)
        if (labels[i].rect.adjusted(-2, -2, 2, 2).contains(QPointF(x, y)))
            return {{QStringLiteral("uuid"), labels[i].uuid}, {QStringLiteral("part"), labels[i].part}};
    return {};
}

QVariantMap SheetView::noteAt(double x, double y) const {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (!drawing() || page.isEmpty() || !m_plan)
        return {};
    const QString key = kind();
    const QTransform t = m_plan->sheetTransform(page, dpmm, nullptr, nullptr, key);
    QImage scratch(1, 1, QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&scratch);
    const QList<Plan::NoteBox> boxes = m_plan->paintSheetNotes(painter, t, m_plan->sheetStyle(key, dpmm), key);
    // The last drawn lies on top; a tip before a frame, being smaller.
    for (int i = int(boxes.size()) - 1; i >= 0; --i)
        if (boxes[i].arrow && QLineF(boxes[i].tip, QPointF(x, y)).length() <= std::max(6.0, dpmm * 1.5))
            return {{QStringLiteral("id"), boxes[i].id}, {QStringLiteral("part"), QStringLiteral("tip")}};
    for (int i = int(boxes.size()) - 1; i >= 0; --i)
        if (boxes[i].frame.adjusted(-2, -2, 2, 2).contains(QPointF(x, y)))
            return {{QStringLiteral("id"), boxes[i].id}, {QStringLiteral("part"), QStringLiteral("text")}};
    return {};
}

QVariantMap SheetView::imageAt(double x, double y) const {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (page.isEmpty() || !m_plan)
        return {};
    const QList<Plan::PageImage> &images = m_plan->pageImages();
    const double grip = std::max(8.0, dpmm * 2);
    // The last drawn lies on top.
    for (int i = int(images.size()) - 1; i >= 0; --i) {
        const Plan::PageImage &image = images[i];
        if (image.page != kind() || image.index != reportIndex())
            continue;
        const QRectF r(page.topLeft() + image.rect.topLeft() * dpmm, image.rect.size() * dpmm);
        if (QLineF(r.bottomRight(), QPointF(x, y)).length() <= grip)
            return {{QStringLiteral("id"), image.id}, {QStringLiteral("part"), QStringLiteral("corner")}};
        if (r.contains(QPointF(x, y)))
            return {{QStringLiteral("id"), image.id}, {QStringLiteral("part"), QStringLiteral("body")}};
    }
    return {};
}

QRectF SheetView::imageRect(const QString &id) const {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (page.isEmpty() || !m_plan)
        return {};
    for (const Plan::PageImage &image : m_plan->pageImages())
        if (image.id == id && image.page == kind() && image.index == reportIndex())
            return QRectF(page.topLeft() + image.rect.topLeft() * dpmm, image.rect.size() * dpmm);
    return {};
}

QPointF SheetView::toPage(double x, double y) const {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (page.isEmpty())
        return {};
    return (QPointF(x, y) - page.topLeft()) / dpmm;
}

QString SheetView::itemAt(double x, double y) const {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (!drawing() || page.isEmpty() || !m_plan)
        return {};
    const QString key = kind(), view = Plan::pageView(key);
    // Only what the page shows can be picked on it.
    const Plan::PageScope scope(m_plan, key);
    const QTransform back = m_plan->sheetTransform(page, dpmm, nullptr, nullptr, key).inverted();
    const QPointF p = back.map(QPointF(x, y)), q = back.map(QPointF(x + 8, y));
    const double tolerance = QLineF(p, q).length();
    if (view == QLatin1String("top"))
        return m_plan->itemAt(p.x(), p.y(), tolerance);
    // An elevation's transform maps (across, up): up is its y.
    return m_plan->itemInView(view, p.x(), p.y(), tolerance);
}

QString SheetView::legendAt(double x, double y) const {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (!drawing() || page.isEmpty())
        return {};
    QImage scratch(1, 1, QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&scratch);
    QList<QPair<QString, QRectF>> entries;
    m_plan->paintSheet(painter, page, dpmm, &entries, kind());
    for (const auto &[key, rect] : std::as_const(entries))
        if (rect.contains(QPointF(x, y)))
            return key;
    return {};
}

bool SheetView::blockAt(double x, double y) const {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (!drawing() || page.isEmpty() || !m_plan->blockOnPlan(kind()))
        return false;
    return m_plan->sheetBlock(page, dpmm, nullptr, kind()).contains(QPointF(x, y));
}

void SheetView::moveBlockBy(double dx, double dy) {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (page.isEmpty() || !this->drawing() || !m_plan->blockOnPlan(kind()))
        return;
    QRectF drawing;
    m_plan->sheetTransform(page, dpmm, nullptr, &drawing, kind());
    const QRectF block = m_plan->sheetBlock(page, dpmm, nullptr, kind());
    // Its share of the room left, as sheetBlock places it.
    const double roomX = drawing.width() - block.width() - 4 * dpmm, roomY = drawing.height() - block.height() - 4 * dpmm;
    const QPointF place = m_plan->blockPlace(kind());
    m_plan->moveBlock(QPointF(roomX > 0 ? (block.left() + dx - drawing.left() - 2 * dpmm) / roomX : place.x(),
                              roomY > 0 ? (block.top() + dy - drawing.top() - 2 * dpmm) / roomY : place.y()),
                      kind());
}

namespace {
// The block's edge that resizes it: its left one, or its right one when it
// sits on the left of the drawing.
bool resizesOnTheLeft(const Plan &plan, const QString &view) {
    return !plan.blockOnPlan(view) || plan.blockPlace(view).x() >= 0.5;
}
} // namespace

bool SheetView::blockEdgeAt(double x, double y) const {
    return !blockHandleAt(x, y).isEmpty();
}

namespace {
// Its height's edge: the top when it sits low on the plan, else the bottom.
bool resizesAtTheTop(const Plan &plan, const QString &view) {
    return plan.blockOnPlan(view) && plan.blockPlace(view).y() >= 0.5;
}
} // namespace

QString SheetView::blockHandleAt(double x, double y) const {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (!drawing() || page.isEmpty())
        return QString();
    const QString view = kind();
    const QRectF frame = m_plan->sheetBlockFrame(page, dpmm, view);
    const double side = resizesOnTheLeft(*m_plan, view) ? frame.left() : frame.right();
    const double end = resizesAtTheTop(*m_plan, view) ? frame.top() : frame.bottom();
    // A few pixels either side of it, or more when the sheet is large on screen.
    const double reach = std::max(5.0, 1.5 * dpmm);
    const bool onSide = std::abs(x - side) <= reach, onEnd = std::abs(y - end) <= reach;
    const bool alongSide = y >= frame.top() - reach && y <= frame.bottom() + reach;
    const bool alongEnd = x >= frame.left() - reach && x <= frame.right() + reach;
    if (onSide && onEnd)
        return QStringLiteral("corner");
    if (onSide && alongSide)
        return QStringLiteral("side");
    if (onEnd && alongEnd)
        return QStringLiteral("end");
    return QString();
}

void SheetView::resizeBlockBy(const QString &handle, double x, double y) {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (!drawing() || page.isEmpty())
        return;
    const QString view = kind();
    const QRectF frame = m_plan->sheetBlockFrame(page, dpmm, view);
    if (frame.width() <= 0 || frame.height() <= 0)
        return;
    const double width = resizesOnTheLeft(*m_plan, view) ? frame.right() - x : x - frame.left();
    const double height = resizesAtTheTop(*m_plan, view) ? frame.bottom() - y : y - frame.top();
    if (handle == QLatin1String("side")) {
        m_plan->resizeBlockWidth(m_plan->blockWidth(view) * width / frame.width(), view);
    } else if (handle == QLatin1String("end")) {
        m_plan->resizeBlockHeight(std::max(1.0, height) / dpmm, view);
    } else if (handle == QLatin1String("corner")) {
        // All of it, text too, as its width goes; a height set goes with it.
        const double ratio = width / frame.width();
        const double before = m_plan->blockSize(view);
        m_plan->resizeBlock(before * ratio, view);
        if (m_plan->blockHeight(view) > 0)
            m_plan->resizeBlockHeight(m_plan->blockHeight(view) * m_plan->blockSize(view) / before, view);
    }
}

void SheetView::resizeBlockTo(double x) {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (!drawing() || page.isEmpty())
        return;
    const QString view = kind();
    const QRectF block = m_plan->sheetBlock(page, dpmm, nullptr, view);
    const double width = resizesOnTheLeft(*m_plan, view) ? block.right() - x : x - block.left();
    if (block.width() <= 0)
        return;
    m_plan->resizeBlock(m_plan->blockSize(view) * width / block.width(), view);
}

bool SheetView::drawingAt(double x, double y) const {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (!drawing() || page.isEmpty())
        return false;
    QRectF frame;
    m_plan->sheetTransform(page, dpmm, nullptr, &frame, kind());
    return frame.contains(QPointF(x, y));
}

void SheetView::moveDrawingBy(double dx, double dy) {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (!drawing() || page.isEmpty())
        return;
    const QTransform back = m_plan->sheetTransform(page, dpmm, nullptr, nullptr, kind()).inverted();
    m_plan->moveSheetBy(back.map(QPointF(dx, dy)) - back.map(QPointF(0, 0)), kind());
}

QString SheetView::reportColumnAt(double x, double y) const {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (kind() != QLatin1String("report") || page.isEmpty())
        return {};
    const auto [top, bottom] = Plan::reportHeading(page.top(), dpmm);
    if (y < top || y > bottom)
        return {};
    for (const Plan::ReportColumnEdge &c : m_plan->reportColumnEdges(page.width()))
        if (x >= page.left() + c.left && x < page.left() + c.right)
            return c.key;
    return {};
}

int SheetView::reportSlotAt(double x) const {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (!m_plan || page.isEmpty())
        return 0;
    // Before the first column whose middle is past x.
    const QList<Plan::ReportColumnEdge> edges = m_plan->reportColumnEdges(page.width());
    for (int i = 0; i < edges.size(); ++i)
        if (x < page.left() + (edges[i].left + edges[i].right) / 2)
            return i;
    return int(edges.size());
}

QRectF SheetView::reportColumnRect(const QString &key) const {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (!m_plan || page.isEmpty())
        return {};
    const auto [top, bottom] = Plan::reportHeading(page.top(), dpmm);
    for (const Plan::ReportColumnEdge &c : m_plan->reportColumnEdges(page.width()))
        if (c.key == key)
            return QRectF(page.left() + c.left, top, c.right - c.left, bottom - top);
    return {};
}

QRectF SheetView::reportSlotRect(int slot) const {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (!m_plan || page.isEmpty())
        return {};
    const auto [top, bottom] = Plan::reportHeading(page.top(), dpmm);
    const QList<Plan::ReportColumnEdge> edges = m_plan->reportColumnEdges(page.width());
    const double x = page.left() + (slot < edges.size() ? edges.value(slot).left : page.width());
    return QRectF(x - 1.5, top, 3, bottom - top);
}

QPointF SheetView::toPaper(double x, double y) const {
    double dpmm = 1;
    content(&dpmm);
    return QPointF(x / dpmm, -y / dpmm);
}

QPointF SheetView::toPlan(double x, double y) const {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (page.isEmpty())
        return {};
    return m_plan->sheetTransform(page, dpmm, nullptr, nullptr, drawing() ? kind() : QStringLiteral("top")).inverted().map(QPointF(x, y));
}

void SheetView::paint(QPainter *painter) {
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (page.isEmpty())
        return;
    const QRectF sheet = page.adjusted(-kMargin * dpmm, -kMargin * dpmm, kMargin * dpmm, kMargin * dpmm);
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(Qt::NoPen);
    if (!m_thumbnail) {
        painter->setBrush(QColor(0, 0, 0, 60));
        painter->drawRect(sheet.translated(3, 4));
    }
    painter->setBrush(Qt::white);
    painter->drawRect(sheet);
    m_plan->paintSheetPage(*painter, page, dpmm, kind(), reportIndex());
}

namespace {
// The camera, the point it turns about (where it looks, as far off as the rig's middle).
struct SketchCam {
    QVector3D eye, look, target;
    double distance = 1;
};
SketchCam sketchCam(const Plan &plan, int sketch) {
    const QVariantMap m = plan.sketchCamera(sketch);
    SketchCam c{m.value(QStringLiteral("eye")).value<QVector3D>(), m.value(QStringLiteral("look")).value<QVector3D>()};
    const QVector3D middle = m.value(QStringLiteral("middle")).value<QVector3D>();
    c.distance = std::max(1000.0, double(QVector3D::dotProduct(middle - c.eye, c.look)));
    c.target = c.eye + c.look * float(c.distance);
    return c;
}
} // namespace

void SheetView::orbitSketch(double dx, double dy) {
    if (!m_plan)
        return;
    SketchCam c = sketchCam(*m_plan, reportIndex());
    // Round the vertical through the rig, then up and down, never past straight down or level.
    QVector3D back = -c.look;
    back = QQuaternion::fromAxisAndAngle(0, 0, 1, float(-dx * 0.3)).rotatedVector(back);
    const QVector3D right = QVector3D::crossProduct(-back, QVector3D(0, 0, 1)).normalized();
    const QVector3D tipped = QQuaternion::fromAxisAndAngle(right, float(-dy * 0.3)).rotatedVector(back);
    const double elevation = qRadiansToDegrees(std::asin(std::clamp(double(tipped.z()), -1.0, 1.0)));
    if (elevation > -10 && elevation < 85)
        back = tipped;
    m_plan->moveSketchCamera(c.target + back * float(c.distance), -back, reportIndex());
}

void SheetView::panSketch(double dx, double dy) {
    if (!m_plan)
        return;
    double dpmm = 1;
    const QRectF page = content(&dpmm);
    if (page.height() <= 0)
        return;
    const SketchCam c = sketchCam(*m_plan, reportIndex());
    // A pixel is this many mm at the rig's distance (the page's height is the 45° lens).
    const double mm = 2 * c.distance * std::tan(qDegreesToRadians(22.5)) / page.height();
    const QVector3D right = QVector3D::crossProduct(c.look, QVector3D(0, 0, 1)).normalized();
    const QVector3D up = QVector3D::crossProduct(right, c.look);
    const QVector3D move = (-right * float(dx) + up * float(dy)) * float(mm);
    m_plan->moveSketchCamera(c.eye + move, c.look, reportIndex());
}

void SheetView::zoomSketch(double factor) {
    if (!m_plan)
        return;
    const SketchCam c = sketchCam(*m_plan, reportIndex());
    const double distance = std::clamp(c.distance * factor, 1500.0, 200000.0);
    m_plan->moveSketchCamera(c.target - c.look * float(distance), c.look, reportIndex());
}
