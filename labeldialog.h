#ifndef LABELDIALOG_H
#define LABELDIALOG_H

#include <QDialog>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

class LabelDialog : public QDialog
{
    Q_OBJECT
public:
    explicit LabelDialog(QWidget *parent = nullptr);
    // 获取用户输入的标签
    QString getLabel() const;

private:
    QLineEdit *m_lineEdit;
};

#endif // LABELDIALOG_H