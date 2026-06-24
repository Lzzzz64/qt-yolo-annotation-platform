#ifndef ANNOTATIONDATA_H
#define ANNOTATIONDATA_H

#include <QRect>
#include <QList>
#include <QString>

// 单个标注框数据
struct SingleBox {
    QRect rect;       // 像素坐标矩形框
    int classIndex;   // 绑定的类别索引
};

// 单张图片的所有标注数据
struct ImageAnnotation {
    QString imagePath;        // 图片路径
    QList<SingleBox> boxes;   // 所有标注框
    bool isAnnotated = false; // 是否已标注
};

#endif // ANNOTATIONDATA_H