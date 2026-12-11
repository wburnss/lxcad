#pragma once

#include <QPointer>
#include <QQuickPaintedItem>
#include <QVariantMap>

class Plan;

// The printed sheet, as it comes out: the plan with its title block, then the
// fixture report's pages. Its labels can be picked up and moved on it.
class SheetView : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(Plan *plan READ plan WRITE setPlan NOTIFY planChanged)
    // 0 is the plan, 1 the 3D drawing; 2 and on are the report's pages.
    Q_PROPERTY(int page READ page WRITE setPage NOTIFY pageChanged)
    Q_PROPERTY(int pageCount READ pageCount NOTIFY pageCountChanged)

public:
    explicit SheetView(QQuickItem *parent = nullptr);

    Plan *plan() const { return m_plan; }
    void setPlan(Plan *plan);
    int page() const { return m_page; }
    void setPage(int page);
    int pageCount() const { return m_pageCount; }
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
    Q_INVOKABLE QPointF toPlan(double x, double y) const;
    // On the plan's page, the title block when it is on the plan: whether
    // (x, y) is on it, and moving it by (dx, dy) pixels.
    Q_INVOKABLE bool blockAt(double x, double y) const;
    Q_INVOKABLE void moveBlockBy(double dx, double dy);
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
};
