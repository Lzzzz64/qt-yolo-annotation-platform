#ifndef CANVASWIDGET_H
#define CANVASWIDGET_H

#include <QImage>
#include <QList>
#include <QPoint>
#include <QRect>
#include <QTransform>
#include <QWidget>

struct AnnotationBox {
    QRect rect;
    int classIndex = -1;
    QString className;
    double confidence = -1.0;
};

class CanvasWidget : public QWidget
{
    Q_OBJECT

public:
    explicit CanvasWidget(QWidget *parent = nullptr);

    // 图片与标注数据
    void setImage(const QImage &image);
    void setAnnotations(const QList<AnnotationBox> &annotations);
    QList<AnnotationBox> annotations() const;
    void clearAllAnnotations();
    void removeSelectedAnnotation();

    // 当前类别和选中标注
    void setSelectedClass(int classIndex, const QString &className);
    bool updateSelectedAnnotationClass(int classIndex, const QString &className);
    bool hasImage() const;
    int selectedAnnotationIndex() const;

public slots:
    void zoomIn();
    void zoomOut();
    void rotateLeft();
    void rotateRight();
    void resetView();

signals:
    void annotationsChanged();
    void selectionChanged(int index, const AnnotationBox &box);
    void selectionCleared();
    void statusMessage(const QString &message);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    // 标注编辑状态
    enum class EditMode {
        Idle,
        Drawing,
        Moving,
        Resizing
    };

    enum class ResizeHandle {
        None,
        Left,
        Right,
        Top,
        Bottom,
        TopLeft,
        TopRight,
        BottomLeft,
        BottomRight
    };

    // 图片显示坐标和标注命中检测
    void updateScaledImage();
    QRect imageDisplayRect() const;
    QRectF transformedImageBounds() const;
    QTransform imageToScreenTransform() const;
    qreal fittedScale() const;
    bool screenPointInsideImage(const QPoint &screenPoint) const;
    QRect mapImageToScreenRect(const QRect &imageRect) const;
    QPoint mapScreenToImagePoint(const QPoint &screenPoint) const;
    QRect normalizedClampedRect(const QRect &imageRect) const;
    int hitTest(const QPoint &screenPos) const;
    ResizeHandle resizeHandleAt(const QRect &screenRect, const QPoint &screenPos) const;
    void setSelectedIndex(int index);
    QRect resizedRect(const QRect &original, const QPoint &anchor, ResizeHandle handle) const;
    void syncCursor(const QPoint &screenPos);
    QString annotationSummary(const AnnotationBox &box) const;

    QImage m_originalImage;
    QImage m_scaledImage;
    QList<AnnotationBox> m_annotations;
    int m_selectedIndex = -1;
    int m_hoveredIndex = -1;

    // 当前新建标注使用的类别
    int m_currentClassIndex = -1;
    QString m_currentClassName;

    // 鼠标拖拽过程中的临时状态
    EditMode m_editMode = EditMode::Idle;
    ResizeHandle m_activeHandle = ResizeHandle::None;

    QPoint m_pressImagePoint;
    QPoint m_lastImagePoint;
    QRect m_previewRect;
    QRect m_originalRectBeforeEdit;

    qreal m_zoomFactor = 1.0;
    int m_rotationDegrees = 0;
    QPointF m_panOffset;
    bool m_isPanning = false;
    QPoint m_lastPanScreenPoint;
};

#endif // CANVASWIDGET_H
