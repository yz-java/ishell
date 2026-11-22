#include "confirmdialog.h"

#include "../apptheme.h"

#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

ConfirmDialog::ConfirmDialog(QWidget *parent, QString title)
    : ConfirmDialog(parent, title, "修改", "取消") {}

ConfirmDialog::ConfirmDialog(QWidget *parent, QString title,
                             QString okButtonName)
    : ConfirmDialog(parent, title, okButtonName, "取消") {}

ConfirmDialog::ConfirmDialog(QWidget *parent, QString title,
                             QString okButtonName, QString cancelButtonName)
    : AppDialog(parent) {
  setTitleText(title.isEmpty() ? tr("请输入") : title);
  setModal(true);

  QWidget *content = new QWidget;
  QVBoxLayout *contentLayout = new QVBoxLayout(content);
  contentLayout->setContentsMargins(22, 12, 22, 12);
  contentLayout->setSpacing(0);
  inputEdit = new QLineEdit(content);
  contentLayout->addWidget(inputEdit);
  setContentWidget(content);

  QWidget *footer = new QWidget;
  QHBoxLayout *footerLayout = new QHBoxLayout(footer);
  footerLayout->setContentsMargins(0, 0, 0, 0);
  footerLayout->setSpacing(10);
  QPushButton *cancelButton = new QPushButton(cancelButtonName, footer);
  cancelButton->setAutoDefault(false);
  cancelButton->setMinimumWidth(84);
  connect(cancelButton, &QPushButton::clicked, this,
          [this]() { this->close(); });
  okButton = new QPushButton(okButtonName, footer);
  okButton->setAutoDefault(true);
  okButton->setDefault(true);
  okButton->setMinimumWidth(84);
  markPrimaryButton(okButton);
  connect(okButton, &QPushButton::clicked, this, [this]() {
    const QString input = inputEdit->text();
    if (inputValidator && !inputValidator(input)) {
      // 校验失败时保持弹窗打开，方便用户直接修改。
      inputEdit->setFocus();
      return;
    }
    emit confirmEditEvent(input);
    this->close();
  });
  footerLayout->addStretch(1);
  footerLayout->addWidget(cancelButton);
  footerLayout->addWidget(okButton);
  setFooterWidget(footer);

}

void ConfirmDialog::setTitleText(QString titleText) {
  AppDialog::setTitleText(titleText);
  adjustSize();
}

void ConfirmDialog::setEditText(QString editText) {
  inputEdit->setText(editText);
}

void ConfirmDialog::setOkButtonName(QString buttonName) {
  okButton->setText(buttonName);
  adjustSize();
}

void ConfirmDialog::setPasswordMode(bool enabled) {
  inputEdit->setEchoMode(enabled ? QLineEdit::Password : QLineEdit::Normal);
}

void ConfirmDialog::setInputValidator(
    std::function<bool(const QString &)> validator) {
  inputValidator = validator;
}
