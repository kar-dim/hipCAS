#include "ImageCompareView.h"
#include <algorithm>
#include <cmath>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QResizeEvent>
#include <QWheelEvent>

namespace {
constexpr double kMinZoom = 0.05;
constexpr double kMaxZoom = 16.0;
constexpr double kNearestThreshold = 1.5;
constexpr double kSplitHitHalfWidth = 10.0;
} // namespace

ImageCompareView::ImageCompareView(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(320, 200);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void ImageCompareView::setOriginalImage(const QImage& original) {
    m_originalPixmap = original.isNull() ? QPixmap() : QPixmap::fromImage(original);
    m_processedPixmap = QPixmap();
    m_logicalSize = m_originalPixmap.size();
    fitToWindow();
    update();
}

void ImageCompareView::setProcessedImage(const QImage& processed) {
    const QSize oldSize = m_logicalSize;
    m_processedPixmap = processed.isNull() ? QPixmap() : QPixmap::fromImage(processed);
    m_logicalSize = !m_processedPixmap.isNull() ? m_processedPixmap.size() : m_originalPixmap.size();

    // keep same image region on screen when upscale changes
    if (!oldSize.isEmpty() && !m_logicalSize.isEmpty() && oldSize != m_logicalSize) {
        if (m_fitMode) {
            fitToWindow();
        } else {
            const double sx = static_cast<double>(m_logicalSize.width()) / static_cast<double>(oldSize.width());
            const double sy = static_cast<double>(m_logicalSize.height()) / static_cast<double>(oldSize.height());
            m_imageCenter = QPointF(m_imageCenter.x() * sx, m_imageCenter.y() * sy);
            setZoom(m_zoom / sx);
        }
    }
    update();
}

void ImageCompareView::setSplitEnabled(const bool enabled) {
    m_splitEnabled = enabled;
    update();
}

void ImageCompareView::setShowOriginalOverride(const bool showOriginal) {
    if (m_showOriginalOverride != showOriginal) {
        m_showOriginalOverride = showOriginal;
        update();
    }
}

double ImageCompareView::fitZoom() const {
    const double sx = static_cast<double>(width() - 24) / static_cast<double>(m_logicalSize.width());
    const double sy = static_cast<double>(height() - 24) / static_cast<double>(m_logicalSize.height());
    return std::min({sx, sy, kMaxZoom});
}

void ImageCompareView::setZoom(const double zoom) {
    // allow zooming below kMinZoom to fit very large images
    m_zoom = std::clamp(zoom, std::min(kMinZoom, fitZoom()), kMaxZoom);
    emit zoomChanged(m_zoom);
    update();
}

void ImageCompareView::fitToWindow() {
    if (m_logicalSize.isEmpty() || width() <= 32 || height() <= 32)
        return;
    m_fitMode = true;
    m_imageCenter = QPointF(m_logicalSize.width() * 0.5, m_logicalSize.height() * 0.5);
    setZoom(fitZoom());
}

void ImageCompareView::zoomOriginal1to1() {
    if (m_logicalSize.isEmpty())
        return;
    m_fitMode = false;
    m_imageCenter = QPointF(m_logicalSize.width() * 0.5, m_logicalSize.height() * 0.5);
    setZoom(1.0);
}

void ImageCompareView::zoomStep(const double factor) {
    if (m_logicalSize.isEmpty())
        return;
    m_fitMode = false;
    setZoom(m_zoom * factor);
}

QPointF ImageCompareView::screenToImage(const QPointF& screenPos) const {
    const QPointF center(width() * 0.5, height() * 0.5);
    return m_imageCenter + (screenPos - center) / m_zoom;
}

QRectF ImageCompareView::canvasRect() const {
    const QPointF center(width() * 0.5, height() * 0.5);
    const QPointF topLeft = center - m_imageCenter * m_zoom;
    return QRectF(topLeft, QSizeF(m_logicalSize.width() * m_zoom, m_logicalSize.height() * m_zoom));
}

double ImageCompareView::splitScreenX(const QRectF& rect) const { return rect.left() + rect.width() * m_splitRatio; }

bool ImageCompareView::hitTestSplitHandle(const QPointF& pos, const QRectF& rect) const {
    if (!m_splitEnabled || m_showOriginalOverride || m_originalPixmap.isNull() || m_processedPixmap.isNull())
        return false;
    const double sx = splitScreenX(rect);
    return std::abs(pos.x() - sx) <= kSplitHitHalfWidth && pos.y() >= rect.top() && pos.y() <= rect.bottom();
}

void ImageCompareView::drawBadge(QPainter& painter, const QRectF& anchor, const QString& text, const bool alignRight) const {
    painter.save();
    QFont badgeFont = font();
    badgeFont.setPointSize(9);
    badgeFont.setBold(true);
    painter.setFont(badgeFont);

    const QFontMetrics fm(badgeFont);
    const int padX = 8;
    const int padY = 4;
    const int tw = fm.horizontalAdvance(text) + padX * 2;
    const int th = fm.height() + padY * 2;
    const double y = std::max(8.0, anchor.top() + 8.0);
    const double x = alignRight ? (std::min(static_cast<double>(width()) - 8.0, anchor.right() - 8.0) - tw) : std::max(8.0, anchor.left() + 8.0);

    const QRectF pill(x, y, tw, th);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QColor(255, 255, 255, 45));
    painter.setBrush(QColor(14, 14, 14, 205));
    painter.drawRoundedRect(pill, 4.0, 4.0);
    painter.setPen(QColor(235, 235, 235));
    painter.drawText(pill, Qt::AlignCenter, text);
    painter.restore();
}

void ImageCompareView::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.fillRect(rect(), QColor(10, 10, 10));

    if (m_originalPixmap.isNull() && m_processedPixmap.isNull()) {
        painter.setPen(QColor(130, 130, 130));
        QFont hintFont = font();
        hintFont.setPointSize(11);
        painter.setFont(hintFont);
        painter.drawText(rect(), Qt::AlignCenter, "Open an image (Ctrl+O) or drag & drop a file here");
        return;
    }

    const QRectF target = canvasRect();
    painter.setRenderHint(QPainter::SmoothPixmapTransform, m_zoom < kNearestThreshold);

    painter.setPen(QColor(42, 42, 42));
    painter.drawRect(target.adjusted(-1.0, -1.0, 1.0, 1.0));

    if (m_showOriginalOverride && !m_originalPixmap.isNull()) {
        painter.drawPixmap(target, m_originalPixmap, QRectF(m_originalPixmap.rect()));
        drawBadge(painter, target, "Original (Space)", false);
        return;
    }

    const bool canSplit = m_splitEnabled && !m_originalPixmap.isNull() && !m_processedPixmap.isNull();
    if (canSplit) {
        const double sx = splitScreenX(target);

        // map original to upscaled target rect for aligned split
        painter.save();
        painter.setClipRect(QRectF(0.0, 0.0, std::max(0.0, sx), static_cast<double>(height())));
        painter.drawPixmap(target, m_originalPixmap, QRectF(m_originalPixmap.rect()));
        painter.restore();

        painter.save();
        painter.setClipRect(QRectF(sx, 0.0, std::max(0.0, static_cast<double>(width()) - sx), static_cast<double>(height())));
        painter.drawPixmap(target, m_processedPixmap, QRectF(m_processedPixmap.rect()));
        painter.restore();

        painter.save();
        painter.setRenderHint(QPainter::Antialiasing, true);
        const double topY = std::max(0.0, target.top());
        const double botY = std::min(static_cast<double>(height()), target.bottom());
        painter.setPen(QPen(QColor(240, 124, 31, 235), 2.0));
        painter.drawLine(QPointF(sx, topY), QPointF(sx, botY));

        const double handleY = std::clamp(height() * 0.5, topY + 20.0, std::max(topY + 20.0, botY - 20.0));
        const QPointF handleCenter(sx, handleY);
        painter.setBrush(QColor(18, 18, 18, 235));
        painter.setPen(QPen(QColor(240, 124, 31), 2.0));
        painter.drawEllipse(handleCenter, 13.0, 13.0);

        painter.setPen(QPen(QColor(245, 245, 245), 1.8));
        painter.drawLine(QPointF(sx - 5.0, handleY), QPointF(sx - 2.0, handleY - 3.0));
        painter.drawLine(QPointF(sx - 5.0, handleY), QPointF(sx - 2.0, handleY + 3.0));
        painter.drawLine(QPointF(sx + 5.0, handleY), QPointF(sx + 2.0, handleY - 3.0));
        painter.drawLine(QPointF(sx + 5.0, handleY), QPointF(sx + 2.0, handleY + 3.0));
        painter.restore();

        if (sx - target.left() > 70.0)
            drawBadge(painter, target, "Original", false);
        if (target.right() - sx > 80.0)
            drawBadge(painter, target, "AMD FSR", true);
    } else {
        const QPixmap& active = !m_processedPixmap.isNull() ? m_processedPixmap : m_originalPixmap;
        painter.drawPixmap(target, active, QRectF(active.rect()));
    }
}

void ImageCompareView::wheelEvent(QWheelEvent* event) {
    if (m_logicalSize.isEmpty())
        return;
    const double delta = event->angleDelta().y();
    if (delta == 0.0)
        return;

    const double factor = delta > 0.0 ? 1.15 : (1.0 / 1.15);
    const QPointF cursorPos = event->position();
    const QPointF imgBefore = screenToImage(cursorPos);
    m_fitMode = false;
    setZoom(m_zoom * factor);
    const QPointF viewCenter(width() * 0.5, height() * 0.5);
    m_imageCenter = imgBefore - (cursorPos - viewCenter) / m_zoom;
}

void ImageCompareView::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || m_logicalSize.isEmpty())
        return;

    m_lastMousePos = event->position();
    const QRectF target = canvasRect();
    if (hitTestSplitHandle(m_lastMousePos, target)) {
        m_draggingSplit = true;
        setCursor(Qt::SplitHCursor);
    } else {
        m_draggingPan = true;
        setCursor(Qt::ClosedHandCursor);
    }
}

void ImageCompareView::mouseMoveEvent(QMouseEvent* event) {
    const QPointF pos = event->position();
    const QRectF target = canvasRect();

    if (m_draggingSplit && target.width() > 1.0) {
        m_splitRatio = std::clamp((pos.x() - target.left()) / target.width(), 0.0, 1.0);
        update();
        return;
    }

    if (m_draggingPan) {
        const QPointF delta = pos - m_lastMousePos;
        m_lastMousePos = pos;
        m_fitMode = false;
        m_imageCenter -= delta / m_zoom;
        update();
        return;
    }

    if (hitTestSplitHandle(pos, target))
        setCursor(Qt::SplitHCursor);
    else if (!m_logicalSize.isEmpty())
        setCursor(Qt::OpenHandCursor);
    else
        setCursor(Qt::ArrowCursor);
}

void ImageCompareView::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton)
        return;
    m_draggingSplit = false;
    m_draggingPan = false;
    const QRectF target = canvasRect();
    if (hitTestSplitHandle(event->position(), target))
        setCursor(Qt::SplitHCursor);
    else if (!m_logicalSize.isEmpty())
        setCursor(Qt::OpenHandCursor);
    else
        setCursor(Qt::ArrowCursor);
}

void ImageCompareView::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (m_fitMode)
        fitToWindow();
}
