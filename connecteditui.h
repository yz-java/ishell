#ifndef CONNECTEDITUI_H
#define CONNECTEDITUI_H

#include <connectinfo.h>

#include "components/appdialog.h"

#ifdef WIN32
#pragma execution_character_set("utf-8")
#endif

namespace Ui {
class ConnectEditUI;
}

class ConnectEditUI : public AppDialog
{
    Q_OBJECT

public:
    ConnectEditUI(QWidget *parent = nullptr,QString title="");
    ~ConnectEditUI();

    ConnectInfo info;

    void refreshPage();
    void setConnectInfo(ConnectInfo info);

private slots:
    void on_authType_currentIndexChanged(int index);

    void on_selectPrivateKeyFileButton_clicked();

    void on_save_clicked();

    void on_selectPublicKeyFileButton_clicked();

    void on_cancel_clicked();

    void on_serialRefreshButton_clicked();

    void onConnectTypeChanged(int index);

private:
    Ui::ConnectEditUI *ui;

    // 串口下拉框的选项和当前值都依赖运行时探测，统一在代码里初始化。
    void setupConnectTypes();
    void showProtocolContent(int index);
    void setupSerialOptions();
    // 各表单行的标签列宽彼此独立，这里统一成同一个宽度，避免输入框左右错位。
    void alignFormLabelColumns();
    void refreshSerialPorts();
    // 主机只有 SSH / VNC / RDP 需要，选择串口时隐藏该行。
    void updateHostFieldVisibility(int typeIndex);
    // 保存成功后收起编辑窗口，再在父窗口提示，避免提示框压在编辑窗口上。
    void showSuccessAndClose(const QString &text);

signals:
    void addSuccess(ConnectInfo info);

    void updateSuccess(ConnectInfo info);
};

#endif // CONNECTEDITUI_H
