#pragma once

#include <QPointer>
#include <QQuickPaintedItem>
#include <QVariantMap>

#include "plan.h"

// The printed sheet, as it comes out: the plan with its title block, then the
// fixture report's pages. Its labels can be picked up and moved on it.
class SheetView : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(Plan *plan READ plan WRITE setPlan NOTIFY planChanged)
    // Which of the plan's sheet pages (Plan::sheetPageList) is shown.
    Q_PROPERTY(int page READ page WRITE setPage NOTIFY pageChanged)
    Q_PROPERTY(int pageCount READ pageCount NOTIFY pageCountChanged)
    // Every page's kind, in order.
    Q_PROPERTY(QStringList pages READ pages NOTIFY pageChanged)
    // What it is: "top", "front", "side", "3d" or "report"; a drawing is
    // one of the first three, with the title block.
    Q_PROPERTY(QString kind READ kind NOTIFY pageChanged)
    Q_PROPERTY(bool drawing READ drawing NOTIFY pageChanged)
    // The view a drawing page shows, a copy's too: "top", "front" or "side"
    // (else its kind).
    Q_PROPERTY(QString view READ view NOTIFY pageChanged)
    // On a report: which of its pages, and how many it has.
    Q_PROPERTY(int reportIndex READ reportIndex NOTIFY pageChanged)
    Q_PROPERTY(int reportCount READ reportCount NOTIFY pageChanged)
    // A small picture of its page, for the list of pages: no room round it, no shadow.
    Q_PROPERTY(bool thumbnail READ thumbnail WRITE setThumbnail NOTIFY pageChanged)

public:
    explicit SheetView(QQuickItem *parent = nullptr);

    Plan *plan() const { return m_plan; }
    bool thumbnail() const { return m_thumbnail; }
    void setThumbnail(bool on);
    void setPlan(Plan *plan);
    int page() const { return m_page; }
    void setPage(int page);
    int pageCount() const { return m_pageCount; }
    QStringList pages() const { return m_pages; }
    QString kind() const { return m_pages.value(m_page); }
    bool drawing() const;
    QString view() const { return Plan::pageView(kind()); }
    // Which page of its kind this is, and how many that kind has (a report's pages).
    int reportIndex() const { return std::max(0, int(m_pages.mid(0, m_page).count(kind()))); }
    int reportCount() const { return int(m_pages.count(kind())); }
    // How many pages of a kind there are.
    Q_INVOKABLE int countOf(const QString &kind) const { return int(m_pages.count(kind)); }
    // A page of that kind, the first one unless `index` says.
    Q_INVOKABLE void show(const QString &kind, int index = 0);
    void paint(QPainter *painter) override;
    // Zooming keeps the sheet point under (x, y) in place; reset fits it again.
    Q_INVOKABLE void zoomAt(double factor, double x, double y);
    Q_INVOKABLE void panBy(double dx, double dy);
    Q_INVOKABLE void reset();
    // On the plan's page: the label under (x, y), {uuid, part} or empty; and
    // the plan point there, in mm.
    Q_INVOKABLE QVariantMap labelAt(double x, double y) const;
    // The legend entry in the title block there (its key), or nothing.
    Q_INVOKABLE QString legendAt(double x, double y) const;
    // On a drawing page: the fixture, pipe or shape under (x, y) that it shows, or nothing.
    Q_INVOKABLE QString itemAt(double x, double y) const;
    // On a drawing page: its note at (x, y), {id, part} with part "text" or
    // "tip" (its arrow's end), or empty.
    Q_INVOKABLE QVariantMap noteAt(double x, double y) const;
    // A picture put on this page (Plan::PageImage) at (x, y): {id, part} with
    // part "corner" (its bottom right, to resize it) or "body", or empty;
    // one's place in pixels; and a point of the page in mm from its printed
    // area's top left, y down (where pictures are put).
    Q_INVOKABLE QVariantMap imageAt(double x, double y) const;
    Q_INVOKABLE QRectF imageRect(const QString &id) const;
    Q_INVOKABLE QPointF toPage(double x, double y) const;
    Q_INVOKABLE QPointF toPlan(double x, double y) const;
    // A point on the paper, mm, +y up: what a label on the sheet moves by.
    Q_INVOKABLE QPointF toPaper(double x, double y) const;
    // On the plan's page, the title block when it is on the plan: whether
    // (x, y) is on it, and moving it by (dx, dy) pixels.
    Q_INVOKABLE bool blockAt(double x, double y) const;
    // On a report page: the column whose heading is at (x, y), or nothing;
    // where one dropped at x goes (Plan::moveReportColumn's slot); and, in
    // pixels, a column's heading and the edge before a slot.
    Q_INVOKABLE QString reportColumnAt(double x, double y) const;
    Q_INVOKABLE int reportSlotAt(double x) const;
    Q_INVOKABLE QRectF reportColumnRect(const QString &key) const;
    Q_INVOKABLE QRectF reportSlotRect(int slot) const;
    Q_INVOKABLE void moveBlockBy(double dx, double dy);
    // The title block's edge that resizes it, on the plan or beside it: the
    // side towards the drawing. Whether (x, y) is on it, and that edge taken
    // to x (between Plan::beginBlockMove and endBlockMove).
    Q_INVOKABLE bool blockEdgeAt(double x, double y) const;
    // Which of its handles is at (x, y): "side" (its width alone), "end" (its
    // height alone: its bottom, or its top when it sits low on the plan),
    // "corner" (all of it, text too) or nothing; and that handle taken to (x, y).
    Q_INVOKABLE QString blockHandleAt(double x, double y) const;
    Q_INVOKABLE void resizeBlockBy(const QString &handle, double x, double y);
    // Whether (x, y) is in the frame of the drawing; the drawing moved in it
    // by (dx, dy) pixels (between Plan::beginSheetMove and endSheetMove).
    Q_INVOKABLE bool drawingAt(double x, double y) const;
    Q_INVOKABLE void moveDrawingBy(double dx, double dy);
    Q_INVOKABLE void resizeBlockTo(double x);
    // On the 3D page, its camera: turned about the rig by a drag of (dx, dy)
    // pixels, moved sideways with it, or brought nearer (factor < 1).
    Q_INVOKABLE void orbitSketch(double dx, double dy);
    Q_INVOKABLE void panSketch(double dx, double dy);
    Q_INVOKABLE void zoomSketch(double factor);

signals:
    void planChanged();
    void pageChanged();
    void pageCountChanged();

private:
    // The paper inside its margins, in item pixels, and pixels per paper mm.
    QRectF content(double *dpmm) const;
    void countPages();

    QPointer<Plan> m_plan;
    double m_zoom = 1;
    QPointF m_pan;
    int m_page = 0;
    int m_pageCount = 1;
    QStringList m_pages;
    bool m_thumbnail = false;
    int m_wanted = 0; // the page asked for: a thumbnail keeps to it as the pages come and go
};
