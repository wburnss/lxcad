#pragma once

#include <QColor>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QTimer>

#include "plan.h"
#include "planrenderer.h"

// The plan on screen. It draws through PlanRenderer, as the PDF does, and
// converts between window pixels and plan millimetres for the QML that
// handles the mouse.
class PlanView : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(Plan *plan READ plan WRITE setPlan NOTIFY planChanged)
    Q_PROPERTY(double pxPerMeter READ pxPerMeter WRITE setPxPerMeter NOTIFY viewChanged)
    Q_PROPERTY(double centerX READ centerX WRITE setCenterX NOTIFY viewChanged)
    Q_PROPERTY(double centerY READ centerY WRITE setCenterY NOTIFY viewChanged)
    Q_PROPERTY(QColor background MEMBER m_background NOTIFY styleChanged)
    Q_PROPERTY(QColor foreground MEMBER m_foreground NOTIFY styleChanged)
    Q_PROPERTY(QColor muted MEMBER m_muted NOTIFY styleChanged)
    Q_PROPERTY(QColor accent MEMBER m_accent NOTIFY styleChanged)
    Q_PROPERTY(QColor conflict MEMBER m_conflict NOTIFY styleChanged)
    Q_PROPERTY(bool showPatch MEMBER m_showPatch NOTIFY styleChanged)
    Q_PROPERTY(bool showHanging MEMBER m_showHanging NOTIFY styleChanged)
    // From above, its tilted structures laid level, as on the ground.
    Q_PROPERTY(bool laidFlat MEMBER m_laidFlat NOTIFY styleChanged)
    // What the next click places: a preview under the pointer.
    Q_PROPERTY(QString ghostType MEMBER m_ghostType NOTIFY overlayChanged)
    Q_PROPERTY(QPointF ghostAt MEMBER m_ghostAt NOTIFY overlayChanged)
    // A pipe being drawn, from its first click to the pointer, in plan mm.
    Q_PROPERTY(bool pipePreview MEMBER m_pipePreview NOTIFY overlayChanged)
    Q_PROPERTY(QPointF pipeFrom MEMBER m_pipeFrom NOTIFY overlayChanged)
    // Or the shape the two clicks draw: "line", "arrow", "rect", "ellipse", "box", "drape".
    Q_PROPERTY(QString pipeShape MEMBER m_pipeShape NOTIFY overlayChanged)
    Q_PROPERTY(QPointF pipeTo MEMBER m_pipeTo NOTIFY overlayChanged)
    // The truss series the preview is a section of, drawn as it will be laid.
    Q_PROPERTY(QString pipeTruss MEMBER m_pipeTruss NOTIFY overlayChanged)
    // It meets the end of a truss already there.
    Q_PROPERTY(bool pipeSnapped MEMBER m_pipeSnapped NOTIFY overlayChanged)
    // A point what is drawn or moved holds on, with a magnet by it; none when not shown.
    Q_PROPERTY(QPointF snapMark MEMBER m_snapMark NOTIFY overlayChanged)
    Q_PROPERTY(bool snapShown MEMBER m_snapShown NOTIFY overlayChanged)
    // A corner rather than a section: its turn and legs (pipeFrom its node, pipeTo its first leg's end).
    Q_PROPERTY(double pipeCorner MEMBER m_pipeCorner NOTIFY overlayChanged)
    Q_PROPERTY(int pipeWays MEMBER m_pipeWays NOTIFY overlayChanged)
    // An outline of the drawing under the plan, picked out (plan mm): what a click makes a volume of.
    Q_PROPERTY(QVariantList outline MEMBER m_outline NOTIFY overlayChanged)
    // It is an open line, not an outline: drawn along, not filled.
    Q_PROPERTY(bool outlineOpen MEMBER m_outlineOpen NOTIFY overlayChanged)
    // More picked out the same way: { points, open } each.
    Q_PROPERTY(QVariantList outlines MEMBER m_outlines NOTIFY overlayChanged)
    // What would be laid, shown dashed before it is: outlines (lists of points, plan mm).
    Q_PROPERTY(QVariantList footprints MEMBER m_footprints NOTIFY overlayChanged)
    // Which drawings show: "+uuid" that one alone, "-uuid" all but it, empty all.
    Q_PROPERTY(QString underlayFocus MEMBER m_underlayFocus NOTIFY styleChanged)
    // A selection rectangle, in window pixels.
    Q_PROPERTY(QRectF band MEMBER m_band NOTIFY overlayChanged)
    // What it shows: "top" the plan; "front" or "side" an elevation, whose
    // view coordinates are (across, up) in mm.
    Q_PROPERTY(QString view MEMBER m_view NOTIFY viewChanged)

public:
    explicit PlanView(QQuickItem *parent = nullptr);

    Plan *plan() const { return m_plan; }
    void setPlan(Plan *plan);
    double pxPerMeter() const { return m_pxPerMeter; }
    void setPxPerMeter(double value);
    double centerX() const { return m_center.x(); }
    void setCenterX(double value);
    double centerY() const { return m_center.y(); }
    void setCenterY(double value);

    Q_INVOKABLE QPointF toPlan(double x, double y) const;
    Q_INVOKABLE QPointF toView(double x, double y) const;
    Q_INVOKABLE void zoomAt(double factor, double x, double y);
    Q_INVOKABLE void panBy(double dx, double dy);
    Q_INVOKABLE void fit();
    // A plan point snapped to `step` millimetres.
    Q_INVOKABLE QPointF snapped(double x, double y, double step) const;
    // The label under (x, y) in view pixels: { uuid, part } ("name", "id",
    // "patch"), or empty.
    Q_INVOKABLE QVariantMap labelAt(double x, double y) const;

    void paint(QPainter *painter) override;

signals:
    void planChanged();
    void viewChanged();
    void styleChanged();
    void overlayChanged();

private:
    QTransform transform() const;
    PlanStyle style() const;

    QPointer<Plan> m_plan;
    double m_pxPerMeter = 40;
    QPointF m_center{0, 3000};
    QColor m_background = Qt::black, m_foreground = Qt::white, m_muted = Qt::gray, m_accent = QColor(0xFF, 0xD6, 0x0A),
           m_conflict = Qt::red;
    bool m_showPatch = true;
    bool m_showHanging = false;
    bool m_laidFlat = false;
    const Plan &shown() const;
    bool shownFlat() const;
    QString m_ghostType;
    QPointF m_ghostAt;
    bool m_pipePreview = false;
    QPointF m_pipeFrom, m_pipeTo;
    QString m_pipeShape;
    QString m_pipeTruss;
    bool m_pipeSnapped = false;
    QPointF m_snapMark;
    bool m_snapShown = false;
    double m_pipeCorner = 0;
    int m_pipeWays = 0;
    QRectF m_band;
    QVariantList m_outline;
    bool m_outlineOpen = false;
    QVariantList m_outlines, m_footprints;
    QString m_underlayFocus;
    // The drawings under the plan, drawn once into a picture: for what view
    // (`m_underlayKey`), and with which transform; drawn again a moment after
    // the view stops moving, the old one moved with it meanwhile.
    QImage m_underlayImage;
    QByteArray m_underlayKey, m_underlayContent;
    QTransform m_underlayTransform;
    QTimer *m_underlayTimer = nullptr;
    QByteArray underlayContentKey() const;
    void renderUnderlay();
    QString m_view = QStringLiteral("top");
};
