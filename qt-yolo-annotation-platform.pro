QT += core gui widgets sql

TARGET = qt-yolo-annotation-platform
TEMPLATE = app

SOURCES += \
    main.cpp \
    mainwindow.cpp \
    canvaswidget.cpp \
    labeldialog.cpp

HEADERS += \
    mainwindow.h \
    canvaswidget.h \
    labeldialog.h

FORMS += \
    mainwindow.ui

QMAKE_CXXFLAGS += -std=c++17
