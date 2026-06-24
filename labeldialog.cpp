#include "labeldialog.h"

// 创建类别输入对话框及其确认按钮。
LabelDialog::LabelDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle("输入目标类别");
    setFixedSize(280, 120);
    setModal(true); // 模态弹窗，阻塞主窗口

    // 输入框
    m_lineEdit = new QLineEdit(this);
    m_lineEdit->setPlaceholderText("请输入类别（如：person、car、cat）");
    m_lineEdit->setFont(QFont("微软雅黑", 10));

    // 确定按钮
    QPushButton *confirmBtn = new QPushButton("确定", this);
    confirmBtn->setFont(QFont("微软雅黑", 10));
    connect(confirmBtn, &QPushButton::clicked, this, &LabelDialog::accept);

    // 布局
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->addWidget(m_lineEdit);
    layout->addWidget(confirmBtn);
    layout->setContentsMargins(20, 20, 20, 20);
    setLayout(layout);
}

// 返回用户输入并去除首尾空白。
QString LabelDialog::getLabel() const
{
    return m_lineEdit->text().trimmed(); // 去除首尾空格
}