#include "canvaswidget.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QWheelEvent>
#include <QtMath>

namespace {
constexpr int kHandleRadius = 6;
constexpr int kMinBoxSize = 8;
}

// 初始化画布鼠标跟踪、尺寸和焦点策略。
CanvasWidget::CanvasWidget(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setMinimumSize(640, 480);
    setFocusPolicy(Qt::StrongFocus);
    setAutoFillBackground(false);
}

// 图片与标注数据入口
// 设置当前图片并清空画布选择和临时状态。
void CanvasWidget::setImage(const QImage &image)
{
    m_originalImage = image;
    m_annotations.clear();
    m_selectedIndex = -1;
    m_hoveredIndex = -1;
    m_previewRect = QRect();
    m_editMode = EditMode::Idle;
    resetView();
    updateScaledImage();
    update();
}

// 设置当前图片的标注列表。
void CanvasWidget::setAnnotations(const QList<AnnotationBox> &annotations)
{
    m_annotations = annotations;
    if (m_selectedIndex >= m_annotations.size()) {
        m_selectedIndex = -1;
    }
    update();
}

// 返回当前画布上的所有标注。
QList<AnnotationBox> CanvasWidget::annotations() const
{
    return m_annotations;
}

// 清空当前图片的所有标注。
void CanvasWidget::clearAllAnnotations()
{
    if (m_annotations.isEmpty()) {
        return;
    }

    m_annotations.clear();
    setSelectedIndex(-1);
    emit annotationsChanged();
    emit statusMessage(tr("当前图片标注已清空"));
    update();
}

// 删除当前选中的标注框。
void CanvasWidget::removeSelectedAnnotation()
{
    if (m_selectedIndex < 0 || m_selectedIndex >= m_annotations.size()) {
        return;
    }

    m_annotations.removeAt(m_selectedIndex);
    setSelectedIndex(-1);
    emit annotationsChanged();
    emit statusMessage(tr("已删除选中标注框"));
    update();
}

// 设置新建标注框使用的类别。
void CanvasWidget::setSelectedClass(int classIndex, const QString &className)
{
    m_currentClassIndex = classIndex;
    m_currentClassName = className;
}

// 更新当前选中框的类别信息。
bool CanvasWidget::updateSelectedAnnotationClass(int classIndex, const QString &className)
{
    if (m_selectedIndex < 0 || m_selectedIndex >= m_annotations.size()) {
        return false;
    }

    AnnotationBox &box = m_annotations[m_selectedIndex];
    box.classIndex = classIndex;
    box.className = className;
    emit annotationsChanged();
    emit selectionChanged(m_selectedIndex, box);
    emit statusMessage(tr("已更新选中框类别为 %1").arg(annotationSummary(box)));
    update();
    return true;
}

// 判断画布是否已加载图片。
bool CanvasWidget::hasImage() const
{
    return !m_originalImage.isNull();
}

// 返回当前选中标注的索引。
int CanvasWidget::selectedAnnotationIndex() const
{
    return m_selectedIndex;
}

void CanvasWidget::zoomIn()
{
    if (m_originalImage.isNull()) {
        return;
    }
    m_zoomFactor = qMin<qreal>(m_zoomFactor * 1.25, 12.0);
    update();
}

void CanvasWidget::zoomOut()
{
    if (m_originalImage.isNull()) {
        return;
    }
    m_zoomFactor = qMax<qreal>(m_zoomFactor / 1.25, 0.1);
    update();
}

void CanvasWidget::rotateLeft()
{
    if (m_originalImage.isNull()) {
        return;
    }
    m_rotationDegrees = (m_rotationDegrees + 270) % 360;
    update();
}

void CanvasWidget::rotateRight()
{
    if (m_originalImage.isNull()) {
        return;
    }
    m_rotationDegrees = (m_rotationDegrees + 90) % 360;
    update();
}

void CanvasWidget::resetView()
{
    m_zoomFactor = 1.0;
    m_rotationDegrees = 0;
    m_panOffset = QPointF();
    m_isPanning = false;
    unsetCursor();
    update();
}

// 绘制图片、标注框、选中框控制点和新建框预览
// 绘制背景、图片、标注框、标签和缩放控制点。
void CanvasWidget::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.fillRect(rect(), QColor(245, 247, 250));

    if (m_originalImage.isNull()) {
        painter.setPen(QColor(120, 120, 120));
        painter.drawText(rect(), Qt::AlignCenter, tr("请先导入图片或图片文件夹"));
        return;
    }

    const QRect displayRect = imageDisplayRect();
    painter.fillRect(displayRect.adjusted(-1, -1, 1, 1), QColor(220, 225, 232));

    const QTransform imageTransform = imageToScreenTransform();
    painter.save();
    painter.setTransform(imageTransform);
    painter.drawImage(QPoint(0, 0), m_originalImage);
    painter.restore();

    for (int i = 0; i < m_annotations.size(); ++i) {
        const AnnotationBox &box = m_annotations.at(i);
        const QRect screenRect = mapImageToScreenRect(box.rect);

        QColor border = QColor(39, 174, 96);
        if (i == m_hoveredIndex) {
            border = QColor(243, 156, 18);
        }
        if (i == m_selectedIndex) {
            border = QColor(231, 76, 60);
        }

        QPen boxPen(border, i == m_selectedIndex ? 3 : 2);
        boxPen.setCosmetic(true);
        painter.save();
        painter.setTransform(imageTransform);
        painter.setPen(boxPen);
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(box.rect);
        painter.restore();

        const QString tag = annotationSummary(box);
        const QFontMetrics metrics(font());
        const int textWidth = metrics.horizontalAdvance(tag) + 10;
        QRect labelRect(screenRect.left(), qMax(displayRect.top(), screenRect.top() - 24), textWidth, 22);
        painter.fillRect(labelRect, border);
        painter.setPen(Qt::white);
        painter.drawText(labelRect.adjusted(5, 0, -5, 0), Qt::AlignVCenter | Qt::AlignLeft, tag);

        if (i == m_selectedIndex) {
            painter.setBrush(Qt::white);
            painter.setPen(QPen(border, 2));
            const QPoint topLeft = imageTransform.map(QPointF(box.rect.left(), box.rect.top())).toPoint();
            const QPoint topRight = imageTransform.map(QPointF(box.rect.right(), box.rect.top())).toPoint();
            const QPoint bottomLeft = imageTransform.map(QPointF(box.rect.left(), box.rect.bottom())).toPoint();
            const QPoint bottomRight = imageTransform.map(QPointF(box.rect.right(), box.rect.bottom())).toPoint();
            const QList<QPoint> handles = {
                topLeft,
                topRight,
                bottomLeft,
                bottomRight,
                imageTransform.map(QPointF(box.rect.left(), box.rect.center().y())).toPoint(),
                imageTransform.map(QPointF(box.rect.right(), box.rect.center().y())).toPoint(),
                imageTransform.map(QPointF(box.rect.center().x(), box.rect.top())).toPoint(),
                imageTransform.map(QPointF(box.rect.center().x(), box.rect.bottom())).toPoint()
            };
            for (const QPoint &handle : handles) {
                painter.drawEllipse(handle, kHandleRadius - 2, kHandleRadius - 2);
            }
        }
    }

    if (m_editMode == EditMode::Drawing && !m_previewRect.isNull()) {
        QPen previewPen(QColor(52, 152, 219), 2, Qt::DashLine);
        previewPen.setCosmetic(true);
        painter.save();
        painter.setTransform(imageTransform);
        painter.setPen(previewPen);
        painter.setBrush(QColor(52, 152, 219, 40));
        painter.drawRect(m_previewRect);
        painter.restore();
    }
}

// 窗口尺寸变化时重新缩放图片。
void CanvasWidget::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    updateScaledImage();
}

// 鼠标交互：新建、选中、移动和缩放标注框
// 鼠标按下时开始选择、移动、缩放或新建标注框。
void CanvasWidget::mousePressEvent(QMouseEvent *event)
{
    if (m_originalImage.isNull()) {
        return;
    }

    if (event->button() == Qt::RightButton || event->button() == Qt::MiddleButton) {
        m_isPanning = true;
        m_lastPanScreenPoint = event->pos();
        setCursor(Qt::ClosedHandCursor);
        return;
    }

    if (event->button() != Qt::LeftButton) {
        return;
    }

    if (!screenPointInsideImage(event->pos())) {
        setSelectedIndex(-1);
        update();
        return;
    }

    const int hitIndex = hitTest(event->pos());
    if (hitIndex >= 0) {
        setSelectedIndex(hitIndex);
        const QRect screenRect = mapImageToScreenRect(m_annotations.at(hitIndex).rect);
        m_activeHandle = resizeHandleAt(screenRect, event->pos());
        m_pressImagePoint = mapScreenToImagePoint(event->pos());
        m_lastImagePoint = m_pressImagePoint;
        m_originalRectBeforeEdit = m_annotations.at(hitIndex).rect;
        m_editMode = (m_activeHandle == ResizeHandle::None) ? EditMode::Moving : EditMode::Resizing;
        update();
        return;
    }

    if (m_currentClassIndex < 0 || m_currentClassName.isEmpty()) {
        emit statusMessage(tr("请先在右侧类别下拉框中选择有效标签"));
        return;
    }

    setSelectedIndex(-1);
    m_editMode = EditMode::Drawing;
    m_pressImagePoint = mapScreenToImagePoint(event->pos());
    m_lastImagePoint = m_pressImagePoint;
    m_previewRect = QRect(m_pressImagePoint, m_pressImagePoint);
    update();
}

// 鼠标移动时更新绘制预览、移动框或缩放框。
void CanvasWidget::mouseMoveEvent(QMouseEvent *event)
{
    if (m_originalImage.isNull()) {
        return;
    }

    if (m_isPanning) {
        m_panOffset += event->pos() - m_lastPanScreenPoint;
        m_lastPanScreenPoint = event->pos();
        update();
        return;
    }

    const QPoint imagePoint = mapScreenToImagePoint(event->pos());
    m_hoveredIndex = hitTest(event->pos());

    if (m_editMode == EditMode::Drawing) {
        m_previewRect = normalizedClampedRect(QRect(m_pressImagePoint, imagePoint));
        update();
        return;
    }

    if (m_editMode == EditMode::Moving && m_selectedIndex >= 0) {
        const QPoint delta = imagePoint - m_lastImagePoint;
        QRect moved = m_annotations[m_selectedIndex].rect.translated(delta);
        moved = normalizedClampedRect(moved);
        if (moved.width() >= kMinBoxSize && moved.height() >= kMinBoxSize) {
            m_annotations[m_selectedIndex].rect = moved;
            m_lastImagePoint = imagePoint;
            emit annotationsChanged();
        }
        update();
        return;
    }

    if (m_editMode == EditMode::Resizing && m_selectedIndex >= 0) {
        QRect adjusted = resizedRect(m_originalRectBeforeEdit, imagePoint, m_activeHandle);
        adjusted = normalizedClampedRect(adjusted);
        if (adjusted.width() >= kMinBoxSize && adjusted.height() >= kMinBoxSize) {
            m_annotations[m_selectedIndex].rect = adjusted;
            emit annotationsChanged();
        }
        update();
        return;
    }

    syncCursor(event->pos());
    update();
}

// 鼠标释放时提交新建框或完成编辑。
void CanvasWidget::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_originalImage.isNull()) {
        return;
    }

    if ((event->button() == Qt::RightButton || event->button() == Qt::MiddleButton) && m_isPanning) {
        m_isPanning = false;
        syncCursor(event->pos());
        update();
        return;
    }

    if (event->button() != Qt::LeftButton) {
        return;
    }

    if (m_editMode == EditMode::Drawing) {
        const QRect rect = normalizedClampedRect(m_previewRect);
        if (rect.width() >= kMinBoxSize && rect.height() >= kMinBoxSize) {
            AnnotationBox box;
            box.rect = rect;
            box.classIndex = m_currentClassIndex;
            box.className = m_currentClassName;
            m_annotations.append(box);
            setSelectedIndex(m_annotations.size() - 1);
            emit annotationsChanged();
            emit statusMessage(tr("已新增标注框 %1").arg(annotationSummary(box)));
        }
        m_previewRect = QRect();
    } else if (m_editMode == EditMode::Moving || m_editMode == EditMode::Resizing) {
        if (m_selectedIndex >= 0 && m_selectedIndex < m_annotations.size()) {
            emit statusMessage(tr("已更新标注框 %1").arg(annotationSummary(m_annotations.at(m_selectedIndex))));
        }
    }

    m_editMode = EditMode::Idle;
    m_activeHandle = ResizeHandle::None;
    syncCursor(event->pos());
    update();
}

void CanvasWidget::wheelEvent(QWheelEvent *event)
{
    if (m_originalImage.isNull()) {
        event->ignore();
        return;
    }

    const QPointF before = mapScreenToImagePoint(event->position().toPoint());
    const qreal factor = event->angleDelta().y() > 0 ? 1.15 : 1.0 / 1.15;
    m_zoomFactor = qBound<qreal>(0.1, m_zoomFactor * factor, 12.0);

    const QPointF afterScreen = imageToScreenTransform().map(before);
    m_panOffset += event->position() - afterScreen;
    event->accept();
    update();
}

// 鼠标离开画布时清除悬停状态。
void CanvasWidget::leaveEvent(QEvent *event)
{
    QWidget::leaveEvent(event);
    m_hoveredIndex = -1;
    if (m_editMode == EditMode::Idle) {
        unsetCursor();
    }
    update();
}

// 图片坐标和屏幕坐标之间的映射
// 按画布尺寸生成等比例缩放后的显示图片。
void CanvasWidget::updateScaledImage()
{
    if (m_originalImage.isNull()) {
        m_scaledImage = QImage();
        return;
    }

    m_scaledImage = m_originalImage;
}

// 计算缩放图片在画布中的显示区域。
QRect CanvasWidget::imageDisplayRect() const
{
    return transformedImageBounds().toAlignedRect();
}

QRectF CanvasWidget::transformedImageBounds() const
{
    if (m_originalImage.isNull()) {
        return QRectF();
    }

    const QTransform transform = imageToScreenTransform();
    QPolygonF polygon;
    polygon << transform.map(QPointF(0, 0))
            << transform.map(QPointF(m_originalImage.width(), 0))
            << transform.map(QPointF(m_originalImage.width(), m_originalImage.height()))
            << transform.map(QPointF(0, m_originalImage.height()));
    return polygon.boundingRect();
}

QTransform CanvasWidget::imageToScreenTransform() const
{
    QTransform transform;
    if (m_originalImage.isNull()) {
        return transform;
    }

    const qreal scale = fittedScale() * m_zoomFactor;
    transform.translate(width() / 2.0 + m_panOffset.x(), height() / 2.0 + m_panOffset.y());
    transform.rotate(m_rotationDegrees);
    transform.scale(scale, scale);
    transform.translate(-m_originalImage.width() / 2.0, -m_originalImage.height() / 2.0);
    return transform;
}

qreal CanvasWidget::fittedScale() const
{
    if (m_originalImage.isNull() || width() <= 0 || height() <= 0) {
        return 1.0;
    }

    const bool swapped = (m_rotationDegrees % 180) != 0;
    const qreal imageWidth = swapped ? m_originalImage.height() : m_originalImage.width();
    const qreal imageHeight = swapped ? m_originalImage.width() : m_originalImage.height();
    return qMin(width() / imageWidth, height() / imageHeight);
}

bool CanvasWidget::screenPointInsideImage(const QPoint &screenPoint) const
{
    if (m_originalImage.isNull()) {
        return false;
    }

    bool invertible = false;
    const QTransform inverse = imageToScreenTransform().inverted(&invertible);
    if (!invertible) {
        return false;
    }

    const QPointF imagePoint = inverse.map(QPointF(screenPoint));
    return QRectF(0, 0, m_originalImage.width(), m_originalImage.height()).contains(imagePoint);
}

// 将图片坐标系矩形映射到屏幕坐标。
QRect CanvasWidget::mapImageToScreenRect(const QRect &imageRect) const
{
    if (m_originalImage.isNull()) {
        return QRect();
    }

    return imageToScreenTransform().mapRect(QRectF(imageRect)).toAlignedRect();
}

// 将屏幕坐标点映射回图片坐标。
QPoint CanvasWidget::mapScreenToImagePoint(const QPoint &screenPoint) const
{
    if (m_originalImage.isNull()) {
        return QPoint();
    }

    bool invertible = false;
    const QTransform inverse = imageToScreenTransform().inverted(&invertible);
    if (!invertible) {
        return QPoint();
    }

    const QPointF imagePoint = inverse.map(QPointF(screenPoint));
    return QPoint(
        qBound(0, qRound(imagePoint.x()), m_originalImage.width() - 1),
        qBound(0, qRound(imagePoint.y()), m_originalImage.height() - 1)
    );
}

// 规范化矩形并限制在图片范围内。
QRect CanvasWidget::normalizedClampedRect(const QRect &imageRect) const
{
    if (m_originalImage.isNull()) {
        return QRect();
    }

    QRect rect = imageRect.normalized();
    rect.setLeft(qBound(0, rect.left(), m_originalImage.width() - 1));
    rect.setTop(qBound(0, rect.top(), m_originalImage.height() - 1));
    rect.setRight(qBound(0, rect.right(), m_originalImage.width() - 1));
    rect.setBottom(qBound(0, rect.bottom(), m_originalImage.height() - 1));
    return rect.normalized();
}

// 从上到下检测鼠标命中的标注框。
int CanvasWidget::hitTest(const QPoint &screenPos) const
{
    if (!screenPointInsideImage(screenPos)) {
        return -1;
    }

    const QPoint imagePoint = mapScreenToImagePoint(screenPos);
    for (int i = m_annotations.size() - 1; i >= 0; --i) {
        if (m_annotations.at(i).rect.contains(imagePoint)) {
            return i;
        }
    }
    return -1;
}

// 标注框缩放控制点和鼠标光标状态
// 判断鼠标命中了哪个缩放控制点。
CanvasWidget::ResizeHandle CanvasWidget::resizeHandleAt(const QRect &screenRect, const QPoint &screenPos) const
{
    Q_UNUSED(screenRect);
    if (m_selectedIndex < 0 || m_selectedIndex >= m_annotations.size()) {
        return ResizeHandle::None;
    }

    const QRect rect = m_annotations.at(m_selectedIndex).rect;
    const QTransform transform = imageToScreenTransform();
    const QPoint tlPoint = transform.map(QPointF(rect.left(), rect.top())).toPoint();
    const QPoint trPoint = transform.map(QPointF(rect.right(), rect.top())).toPoint();
    const QPoint blPoint = transform.map(QPointF(rect.left(), rect.bottom())).toPoint();
    const QPoint brPoint = transform.map(QPointF(rect.right(), rect.bottom())).toPoint();
    const QRect tl(tlPoint - QPoint(kHandleRadius, kHandleRadius), QSize(kHandleRadius * 2, kHandleRadius * 2));
    const QRect tr(trPoint - QPoint(kHandleRadius, kHandleRadius), QSize(kHandleRadius * 2, kHandleRadius * 2));
    const QRect bl(blPoint - QPoint(kHandleRadius, kHandleRadius), QSize(kHandleRadius * 2, kHandleRadius * 2));
    const QRect br(brPoint - QPoint(kHandleRadius, kHandleRadius), QSize(kHandleRadius * 2, kHandleRadius * 2));

    if (tl.contains(screenPos)) return ResizeHandle::TopLeft;
    if (tr.contains(screenPos)) return ResizeHandle::TopRight;
    if (bl.contains(screenPos)) return ResizeHandle::BottomLeft;
    if (br.contains(screenPos)) return ResizeHandle::BottomRight;

    const QPoint leftPoint = transform.map(QPointF(rect.left(), rect.center().y())).toPoint();
    const QPoint rightPoint = transform.map(QPointF(rect.right(), rect.center().y())).toPoint();
    const QPoint topPoint = transform.map(QPointF(rect.center().x(), rect.top())).toPoint();
    const QPoint bottomPoint = transform.map(QPointF(rect.center().x(), rect.bottom())).toPoint();
    const QRect leftHandle(leftPoint - QPoint(kHandleRadius, kHandleRadius), QSize(kHandleRadius * 2, kHandleRadius * 2));
    const QRect rightHandle(rightPoint - QPoint(kHandleRadius, kHandleRadius), QSize(kHandleRadius * 2, kHandleRadius * 2));
    const QRect topHandle(topPoint - QPoint(kHandleRadius, kHandleRadius), QSize(kHandleRadius * 2, kHandleRadius * 2));
    const QRect bottomHandle(bottomPoint - QPoint(kHandleRadius, kHandleRadius), QSize(kHandleRadius * 2, kHandleRadius * 2));

    if (leftHandle.contains(screenPos)) return ResizeHandle::Left;
    if (rightHandle.contains(screenPos)) return ResizeHandle::Right;
    if (topHandle.contains(screenPos)) return ResizeHandle::Top;
    if (bottomHandle.contains(screenPos)) return ResizeHandle::Bottom;
    return ResizeHandle::None;
}

// 更新选中索引并发送选择变化信号。
void CanvasWidget::setSelectedIndex(int index)
{
    if (m_selectedIndex == index) {
        return;
    }

    m_selectedIndex = index;
    if (m_selectedIndex >= 0 && m_selectedIndex < m_annotations.size()) {
        emit selectionChanged(m_selectedIndex, m_annotations.at(m_selectedIndex));
    } else {
        emit selectionCleared();
    }
}

// 根据拖拽控制点计算缩放后的标注框。
QRect CanvasWidget::resizedRect(const QRect &original, const QPoint &anchor, ResizeHandle handle) const
{
    QRect rect = original;
    switch (handle) {
    case ResizeHandle::Left:
        rect.setLeft(anchor.x());
        break;
    case ResizeHandle::Right:
        rect.setRight(anchor.x());
        break;
    case ResizeHandle::Top:
        rect.setTop(anchor.y());
        break;
    case ResizeHandle::Bottom:
        rect.setBottom(anchor.y());
        break;
    case ResizeHandle::TopLeft:
        rect.setTopLeft(anchor);
        break;
    case ResizeHandle::TopRight:
        rect.setTopRight(anchor);
        break;
    case ResizeHandle::BottomLeft:
        rect.setBottomLeft(anchor);
        break;
    case ResizeHandle::BottomRight:
        rect.setBottomRight(anchor);
        break;
    case ResizeHandle::None:
        break;
    }
    return rect.normalized();
}

// 根据悬停位置切换鼠标光标。
void CanvasWidget::syncCursor(const QPoint &screenPos)
{
    const int index = hitTest(screenPos);
    if (index < 0) {
        unsetCursor();
        return;
    }

    const ResizeHandle handle = resizeHandleAt(mapImageToScreenRect(m_annotations.at(index).rect), screenPos);
    switch (handle) {
    case ResizeHandle::TopLeft:
    case ResizeHandle::BottomRight:
        setCursor(Qt::SizeFDiagCursor);
        return;
    case ResizeHandle::TopRight:
    case ResizeHandle::BottomLeft:
        setCursor(Qt::SizeBDiagCursor);
        return;
    case ResizeHandle::Left:
    case ResizeHandle::Right:
        setCursor(Qt::SizeHorCursor);
        return;
    case ResizeHandle::Top:
    case ResizeHandle::Bottom:
        setCursor(Qt::SizeVerCursor);
        return;
    case ResizeHandle::None:
        setCursor(Qt::SizeAllCursor);
        return;
    }
}

// 生成标注框显示用的类别和置信度文本。
QString CanvasWidget::annotationSummary(const AnnotationBox &box) const
{
    QString label = QString("%1:%2").arg(box.classIndex).arg(box.className);
    if (box.confidence >= 0.0) {
        label += QString(" %1").arg(box.confidence, 0, 'f', 2);
    }
    return label;
}
