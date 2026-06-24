# Qt YOLO 标注与训练平台

这是一个基于 Qt 6、C++17 和 Python 开发的桌面端目标检测工具，整合了图片标注、YOLO 数据集导出、模型训练、ONNX INT8 量化、图片推理和实验记录等功能。

## 主要功能

- 导入单张图片或图片文件夹
- 创建、移动、缩放、删除矩形标注框
- 配置和修改目标类别
- 缩放、平移、旋转及重置图像视图
- 按指定比例生成 YOLO 训练集和验证集
- 自动生成标签文件和 `data.yaml`
- 在 Qt 界面中设置训练参数并实时查看日志
- 支持动态 INT8 和静态 INT8 ONNX 量化
- 支持单张图片及文件夹批量推理
- 显示检测框、类别和置信度
- 将训练与检测记录保存至 MySQL 和文本文件

## 技术栈

- Qt 6 Widgets、Qt SQL、QProcess、QPainter
- C++17
- Python 3
- Ultralytics YOLO
- ONNX Runtime
- MySQL
- qmake 与 MinGW

## 项目结构

```text
.
├── main.cpp
├── mainwindow.cpp/.h       # 主界面及业务流程
├── canvaswidget.cpp/.h     # 图像显示与标注交互
├── labeldialog.cpp/.h      # 类别输入对话框
├── mainwindow.ui
├── qt-yolo-annotation-platform.pro
└── scripts/
    ├── train_yolo.py       # 训练、验证与模型量化
    └── infer_yolo.py       # 单图和文件夹推理
```

## 环境要求

桌面端建议使用 Qt 6.11、MinGW 13 和支持 C++17 的编译器。Python 端需要安装项目依赖：

```bash
pip install -r requirements.txt
```

训练前请准备本地 YOLO 权重文件，并在界面的“基础模型”输入框中填写其完整路径。模型权重、训练结果、数据库和构建产物不会提交到仓库。

## 构建

在 Qt Creator 中打开 `qt-yolo-annotation-platform.pro` 后选择 Qt 6 MinGW 套件进行构建，也可以在配置好 Qt 环境变量后执行：

```bash
qmake qt-yolo-annotation-platform.pro
mingw32-make
```

## 基本使用流程

启动程序后导入图片并配置类别，在画布中绘制标注框。完成标注后，在数据集页面设置输出目录、数据集名称和验证集比例，导出 YOLO 数据集。随后在训练页面选择数据集、Python 解释器和基础模型，设置训练参数并启动训练。训练完成后，可以在检测页面选择生成的 PT 或 ONNX 模型，对图片或文件夹执行推理。

## 说明

本项目用于课程实践与目标检测工程流程学习。训练效果取决于数据集质量、模型配置和运行环境。
