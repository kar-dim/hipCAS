#pragma once

#include <QImage>
#include <QPixmap>
#include <QPointF>
#include <QRectF>
#include <QSize>
#include <QWidget>

// zoomable image viewport with draggable split compare and hold-Space original view
class ImageCompareView : public QWidget {
    Q_OBJECT

  public:
    explicit ImageCompareView(QWidget* parent = nullptr);

    void setOriginalImage(const QImage& original); // clears processed image and fits view
    void setProcessedImage(const QImage& processed);
    void setSplitEnabled(bool enabled);
    void setShowOriginalOverride(bool showOriginal);
    double zoomFactor() const { return m_zoom; }

    void fitToWindow();
    void zoomOriginal1to1();
    void zoomStep(double factor);

  signals:
    void zoomChanged(double zoom);

  protected:
    void paintEvent(QPaintEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

  private:
    double fitZoom() const;
    void setZoom(double zoom);
    QRectF canvasRect() const;
    double splitScreenX(const QRectF& rect) const;
    bool hitTestSplitHandle(const QPointF& pos, const QRectF& rect) const;
    QPointF screenToImage(const QPointF& screenPos) const;
    void drawBadge(class QPainter& painter, const QRectF& anchor, const QString& text, bool alignRight) const;

    QPixmap m_originalPixmap;
    QPixmap m_processedPixmap;
    QSize m_logicalSize;

    double m_zoom = 1.0;
    QPointF m_imageCenter;
    bool m_fitMode = true; // cleared on manual zoom or pan

    bool m_splitEnabled = true;
    double m_splitRatio = 0.5;
    bool m_showOriginalOverride = false;

    bool m_draggingSplit = false;
    bool m_draggingPan = false;
    QPointF m_lastMousePos;
};
