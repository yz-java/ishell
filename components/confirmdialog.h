#ifndef CONFIRMDIALOG_H
#define CONFIRMDIALOG_H
#include <functional>

#include <QLineEdit>

#include "appdialog.h"
#ifdef WIN32
#pragma execution_character_set("utf-8")
#endif

class ConfirmDialog : public AppDialog {
  Q_OBJECT
 public:
  ConfirmDialog(QWidget *parent = nullptr, QString title = "");

  ConfirmDialog(QWidget *parent, QString title, QString okButtonName);

  ConfirmDialog(QWidget *parent, QString title, QString okButtonName,
                QString cancelButtonName);

  void setTitleText(QString titleText);

  void setEditText(QString editText);

  void setOkButtonName(QString buttonName);

  // 备份/恢复密码等敏感输入用密码模式显示。
  void setPasswordMode(bool enabled);

  // 可选校验：返回 false 时弹窗保持打开，由调用方负责提示原因。
  void setInputValidator(std::function<bool(const QString &)> validator);

 private:
  QLineEdit *inputEdit;
  QPushButton *okButton;
  std::function<bool(const QString &)> inputValidator;

 signals:
  void confirmEditEvent(QString input);
};

#endif  // CONFIRMDIALOG_H
