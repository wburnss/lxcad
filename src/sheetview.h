#pragma once

#include <QPointer>
#include <QQuickPaintedItem>

class Plan;

// The printed sheet as it will come out of the PDF export, fitted to the
// item, redrawn as the plan changes.
class SheetView : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(Plan *plan READ plan WRITE setPlan NOTIFY planChanged)

public:
    explicit SheetView(QQuickItem *parent = nullptr);

    Plan *plan() const { return m_plan; }
    void setPlan(Plan *plan);
    void paint(QPainter *painter) override;
    // Zooming keeps the sheet point under (x, y) in place; reset fits it again.
    Q_INVOKABLE void zoomAt(double factor, double x, double y);
    Q_INVOKABLE void panBy(double dx, double dy);
    Q_INVOKABLE void reset();

signals:
    void planChanged();

private:
    QPointer<Plan> m_plan;
    double m_zoom = 1;
    QPointF m_pan;
};
