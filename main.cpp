// #include "mainwindow.h"
// #include <QApplication>

// int main(int argc, char *argv[])
// {
//     QApplication a(argc, argv);
//     MainWindow w;
//     w.show();
//     return a.exec();
// }

#include "mainwindow.h"

#include <QApplication>
#include <QSqlDatabase>   // 加上
#include <QDebug>         // 加上

// 创建 Qt 应用、输出数据库驱动信息并显示主窗口。
int main(int argc, char *argv[])
{
    QApplication a(argc, argv);

    // 👇 就放在这里！！！
    qDebug() << "支持的驱动：" << QSqlDatabase::drivers();

    MainWindow w;
    w.show();
    return a.exec();
}
