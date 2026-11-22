#include "connecteditui.h"

#include <QAction>
#include <QComboBox>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QList>
#include <QSerialPortInfo>
#include <QSignalBlocker>
#include <QTabBar>
#include <QSizePolicy>

#include "apptheme.h"
#include "db/connectdao.h"
#include "ui_connecteditui.h"
#include "components/messagedialog.h"

namespace {

// 密码框默认显示星号，右侧的睁眼/闭眼图标用来切换明文。
void setupPasswordToggle(QLineEdit *edit) {
  if (!edit) {
    return;
  }
  edit->setEchoMode(QLineEdit::Password);
  QAction *toggle = edit->addAction(QIcon(QStringLiteral(":/icons/eye.png")),
                                    QLineEdit::TrailingPosition);
  if (!toggle) {
    return;
  }
  toggle->setCheckable(true);
  toggle->setToolTip(QObject::tr("显示密码"));
  QObject::connect(toggle, &QAction::toggled, edit,
                   [edit, toggle](bool visible) {
                     edit->setEchoMode(visible ? QLineEdit::Normal
                                               : QLineEdit::Password);
                     toggle->setIcon(QIcon(
                         visible ? QStringLiteral(":/icons/eye-off.png")
                                 : QStringLiteral(":/icons/eye.png")));
                     toggle->setToolTip(visible ? QObject::tr("隐藏密码")
                                                : QObject::tr("显示密码"));
                   });
}

void selectComboValue(QComboBox *combo, int value, bool numericText) {
  const int index = combo->findData(value);
  if (index >= 0) {
    combo->setCurrentIndex(index);
    return;
  }
  if (combo->isEditable()) {
    combo->setCurrentIndex(-1);
    combo->setEditText(numericText ? QString::number(value) : QString());
  } else if (combo->count() > 0) {
    combo->setCurrentIndex(0);
  }
}

// Unix 下显示 /dev/ttyUSB0 这样的完整路径，Windows 下显示 COM3。
QString deviceNameFor(const QSerialPortInfo &port) {
#ifndef Q_OS_WIN
  const QString location = port.systemLocation();
  if (!location.isEmpty()) {
    return location;
  }
#endif
  return port.portName();
}

// 兼容只保存了设备名（ttyUSB0 / COM3）的旧配置，也允许用户手写完整路径。
int findPortIndex(const QComboBox *combo, const QString &value) {
  if (value.isEmpty()) {
    return -1;
  }
  const int index = combo->findData(value);
  if (index >= 0) {
    return index;
  }
  const QString bare = value.mid(value.lastIndexOf('/') + 1);
  if (bare.isEmpty()) {
    return -1;
  }
  for (int i = 0; i < combo->count(); ++i) {
    const QString item = combo->itemData(i).toString();
    if (item.mid(item.lastIndexOf('/') + 1) == bare) {
      return i;
    }
  }
  return -1;
}

void setLayoutWidgetsVisible(QLayout *layout, bool visible) {
  if (!layout) {
    return;
  }
  for (int i = 0; i < layout->count(); ++i) {
    QLayoutItem *item = layout->itemAt(i);
    if (QWidget *widget = item->widget()) {
      widget->setVisible(visible);
    } else if (QLayout *child = item->layout()) {
      setLayoutWidgetsVisible(child, visible);
    }
  }
}

}  // namespace

ConnectEditUI::ConnectEditUI(QWidget *parent, QString title)
    : AppDialog(parent), ui(new Ui::ConnectEditUI) {
  QWidget *content = new QWidget;
  ui->setupUi(content);
  // 内容区底部按钮上方也加一条分割线，和标题栏保持一致。
  QFrame *footerSeparator = new QFrame(content);
  footerSeparator->setObjectName(QStringLiteral("appDialogFooterSeparator"));
  footerSeparator->setFixedHeight(1);
  ui->dialogLayout->insertWidget(ui->dialogLayout->count() - 1,
                                 footerSeparator);
  setContentWidget(content);
  // ui->setupUi(content) 里的 connectSlotsByName 作用在内容控件上，
  // 找不到 ConnectEditUI 自己的 on_* 槽；内容挂到 AppDialog 后再按对话框
  // 重新做一次自动连接，否则保存/取消、选择密钥等按钮都不会响应。
  QMetaObject::connectSlotsByName(this);
  setTitleText(title);
  setupPasswordToggle(ui->password);
  setupPasswordToggle(ui->passPhrase);
  setupPasswordToggle(ui->vncPassword);
  setupPasswordToggle(ui->rdpPassword);
  setAttribute(Qt::WA_DeleteOnClose);
  ui->save->setIcon(QIcon(":/icons/save.png"));
  ui->cancel->setIcon(QIcon(":/icons/cancel.png"));
  ui->save->setDefault(true);
  ui->save->setAutoDefault(true);
  markPrimaryButton(ui->save);
  ui->cancel->setAutoDefault(false);
  ui->selectPrivateKeyFileButton->setAutoDefault(false);
  ui->selectPublicKeyFileButton->setAutoDefault(false);
  ui->serialRefreshButton->setAutoDefault(false);
  setupConnectTypes();
  setupSerialOptions();
  alignFormLabelColumns();
  refreshSerialPorts();
  refreshPage();
}

void ConnectEditUI::setupConnectTypes() {
  // 用页签切换 SSH / VNC / RDP / 串口；协议字段直接放在对话框布局里，
  // 不再套 QStackedWidget 页面，切换时只显示当前协议的字段。
  const char *const kTypes[] = {"SSH 认证", "VNC 认证", "RDP 认证", "串口"};
  for (const char *type : kTypes) {
    ui->connectTypeTabs->addTab(QString::fromUtf8(type));
  }
  ui->connectTypeTabs->setExpanding(true);
  ui->connectTypeTabs->setDrawBase(false);
  ui->dialogLayout->setSpacing(6);
  ui->nameLayout->setContentsMargins(0, 0, 0, 0);
  ui->generalLayout->setContentsMargins(0, 0, 0, 0);
  QLayout *const protocolLayouts[] = {ui->sshLayout, ui->vncLayout,
                                      ui->rdpLayout, ui->serialGridLayout};
  for (QLayout *layout : protocolLayouts) {
    layout->setContentsMargins(0, 0, 0, 0);
  }
  connect(ui->connectTypeTabs, &QTabBar::currentChanged, this,
          &ConnectEditUI::onConnectTypeChanged);
  ui->connectTypeTabs->setCurrentIndex(0);
  showProtocolContent(0);
}

void ConnectEditUI::onConnectTypeChanged(int index) {
  if (index >= 0 && index < 4) {
    showProtocolContent(index);
  }
}

void ConnectEditUI::showProtocolContent(int index) {
  if (index < 0 || index > 3) {
    return;
  }
  setLayoutWidgetsVisible(ui->sshLayout, index == 0);
  setLayoutWidgetsVisible(ui->vncLayout, index == 1);
  setLayoutWidgetsVisible(ui->rdpLayout, index == 2);
  setLayoutWidgetsVisible(ui->serialGridLayout, index == 3);
  updateHostFieldVisibility(index);
  adjustSize();
  if (isVisible()) {
    centerOnParent();
  }
}

void ConnectEditUI::updateHostFieldVisibility(int typeIndex) {
  // 串口没有主机概念，隐藏整行，避免用户误以为需要填写。
  const bool showHost = typeIndex != 3;
  ui->label_2->setVisible(showHost);
  ui->hostName->setVisible(showHost);
}

void ConnectEditUI::setupSerialOptions() {
  // QComboBox 默认不是横向 Expanding，在表单里会缩成 sizeHint 宽度并把
  // 多余空间留给标签，导致各行输入框左边界对不齐。
  const QList<QComboBox *> combos = {
      ui->serialPortName, ui->serialBaudRate, ui->serialDataBits,
      ui->serialParity,   ui->serialStopBits, ui->serialFlowControl};
  for (QComboBox *combo : combos) {
    combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  }

  static const int kBaudRates[] = {1200,  2400,  4800,  9600,   19200,  38400,
                                   57600, 115200, 230400, 460800, 921600};
  for (int rate : kBaudRates) {
    ui->serialBaudRate->addItem(QString::number(rate), rate);
  }
  ui->serialBaudRate->setValidator(
      new QIntValidator(1, 20000000, ui->serialBaudRate));

  const struct {
    const char *text;
    int value;
  } kDataBits[] = {{"5", 5}, {"6", 6}, {"7", 7}, {"8", 8}};
  for (const auto &item : kDataBits) {
    ui->serialDataBits->addItem(QString::fromLatin1(item.text), item.value);
  }

  const struct {
    const char *text;
    int value;
  } kParity[] = {{"无", 0}, {"奇校验", 1}, {"偶校验", 2}, {"标记", 3}, {"空格", 4}};
  for (const auto &item : kParity) {
    ui->serialParity->addItem(QString::fromUtf8(item.text), item.value);
  }

  const struct {
    const char *text;
    int value;
  } kStopBits[] = {{"1", 0}, {"1.5", 1}, {"2", 2}};
  for (const auto &item : kStopBits) {
    ui->serialStopBits->addItem(QString::fromLatin1(item.text), item.value);
  }

  const struct {
    const char *text;
    int value;
  } kFlowControl[] = {{"无", 0},
                      {"硬件 (RTS/CTS)", 1},
                      {"软件 (XON/XOFF)", 2}};
  for (const auto &item : kFlowControl) {
    ui->serialFlowControl->addItem(QString::fromUtf8(item.text), item.value);
  }
}

void ConnectEditUI::alignFormLabelColumns() {
  // 名称、主机和各协议字段分别放在不同的 QGridLayout 里，每个网格的列宽
  // 独立计算：SSH 页的“认证方式：/私钥密码：”比“主机：”宽，会把该页的
  // 输入框整体右移，看上去主机输入框比下面的更宽。统一首列宽度后，所有行
  // 的输入框左右边界都会落在同一条线上。
  const QList<QGridLayout *> formLayouts = {
      ui->nameLayout, ui->generalLayout, ui->sshLayout, ui->vncLayout,
      ui->rdpLayout, ui->serialGridLayout};

  int labelColumnWidth = 0;
  for (QGridLayout *layout : formLayouts) {
    for (int i = 0; i < layout->count(); ++i) {
      QLabel *label = qobject_cast<QLabel *>(layout->itemAt(i)->widget());
      if (!label) {
        continue;
      }
      int row = 0;
      int column = 0;
      int rowSpan = 1;
      int columnSpan = 1;
      layout->getItemPosition(i, &row, &column, &rowSpan, &columnSpan);
      if (column != 0 || columnSpan != 1) {
        continue;  // 跨列的提示文字不参与对齐。
      }
      label->ensurePolished();
      labelColumnWidth = qMax(labelColumnWidth, label->sizeHint().width());
    }
  }
  if (labelColumnWidth <= 0) {
    return;
  }
  for (QGridLayout *layout : formLayouts) {
    layout->setColumnMinimumWidth(0, labelColumnWidth);
  }
}

void ConnectEditUI::refreshSerialPorts() {
  QString current = ui->serialPortName->currentData().toString();
  if (current.isEmpty()) {
    current = ui->serialPortName->currentText().trimmed();
  }

  const QSignalBlocker blocker(ui->serialPortName);
  ui->serialPortName->clear();
  const QList<QSerialPortInfo> ports = QSerialPortInfo::availablePorts();
  for (const QSerialPortInfo &port : ports) {
    const QString name = deviceNameFor(port);
    ui->serialPortName->addItem(name, name);
    QString tip = name;
    if (!port.description().isEmpty()) {
      tip += QStringLiteral("\n") + port.description();
    }
    if (!port.manufacturer().isEmpty()) {
      tip += QStringLiteral("\n") + port.manufacturer();
    }
    ui->serialPortName->setItemData(ui->serialPortName->count() - 1, tip,
                                    Qt::ToolTipRole);
  }
  if (ports.isEmpty()) {
    ui->serialPortName->setToolTip(tr("未检测到串口设备，可直接输入设备路径"));
  } else {
    ui->serialPortName->setToolTip(
        tr("选择或输入串口设备，例如 /dev/ttyUSB0 或 COM3"));
  }

  const int index = findPortIndex(ui->serialPortName, current);
  if (index >= 0) {
    ui->serialPortName->setCurrentIndex(index);
  } else if (!current.isEmpty()) {
    ui->serialPortName->setCurrentIndex(-1);
    ui->serialPortName->setEditText(current);
  } else if (ui->serialPortName->count() > 0) {
    ui->serialPortName->setCurrentIndex(0);
  }
}

void ConnectEditUI::refreshPage() {
  ui->name->setText(info.name);
  ui->hostName->setText(info.hostName);
  ui->sshPort->setText(QString::number(info.port));
  ui->authType->setCurrentIndex(info.authType - 1);
  ui->userName->setText(info.username);
  ui->password->setText(info.password);
  ui->publickKeyFilePath->setText(info.publicKeyPath);
  ui->privateKeyFilePath->setText(info.privateKeyPath);
  ui->passPhrase->setText(info.passPhrase);
  int authType = 0;
  if (info.authType - 1 > 0) {
    authType = info.authType - 1;
  }
  ui->authType->setCurrentIndex(authType);
  ui->vncUserName->setText(info.vncUserName);
  ui->vncPassword->setText(info.vncPassword);
  ui->vncPort->setText(QString::number(info.vncPort));

  ui->rdpUserName->setText(info.rdpUserName);
  ui->rdpPassword->setText(info.rdpPassword);
  ui->rdpPort->setText(QString::number(info.rdpPort));

  const int portIndex = findPortIndex(ui->serialPortName, info.serialPortName);
  if (portIndex >= 0) {
    ui->serialPortName->setCurrentIndex(portIndex);
  } else {
    ui->serialPortName->setCurrentIndex(-1);
    ui->serialPortName->setEditText(info.serialPortName);
  }
  selectComboValue(ui->serialBaudRate, info.serialBaudRate, true);
  selectComboValue(ui->serialDataBits, info.serialDataBits, true);
  selectComboValue(ui->serialParity, info.serialParity, false);
  selectComboValue(ui->serialStopBits, info.serialStopBits, false);
  selectComboValue(ui->serialFlowControl, info.serialFlowControl, false);

  // 只配置了串口的资产（没有主机）打开编辑时直接显示串口配置，其余默认 SSH。
  int typeIndex = 0;
  if (info.hostName.trimmed().isEmpty() &&
      !info.serialPortName.trimmed().isEmpty()) {
    typeIndex = 3;
  }
  ui->connectTypeTabs->setCurrentIndex(typeIndex);
  showProtocolContent(typeIndex);
}

ConnectEditUI::~ConnectEditUI() { delete ui; }

void ConnectEditUI::on_authType_currentIndexChanged(int index) {
  if (index == 0) {
    ui->privateKeyFilePath->clear();
    ui->privateKeyFilePath->setEnabled(false);
    ui->publickKeyFilePath->clear();
    ui->publickKeyFilePath->setEnabled(false);
    ui->passPhrase->clear();
    ui->passPhrase->setEnabled(false);
    ui->selectPrivateKeyFileButton->setEnabled(false);
    ui->selectPublicKeyFileButton->setEnabled(false);

    ui->password->setEnabled(true);
  }
  if (index == 1) {
    ui->password->clear();
    ui->password->setEnabled(false);

    ui->publickKeyFilePath->setEnabled(true);
    ui->privateKeyFilePath->setEnabled(true);
    ui->passPhrase->setEnabled(true);
    ui->selectPublicKeyFileButton->setEnabled(true);
    ui->selectPrivateKeyFileButton->setEnabled(true);
  }
}

void ConnectEditUI::on_selectPrivateKeyFileButton_clicked() {
  QString filePath =
      QFileDialog::getOpenFileName(this, tr("选择私钥文件"), "", tr("*"), 0,
                                   QFileDialog::DontUseNativeDialog);
  ui->privateKeyFilePath->setText(filePath);
}

void ConnectEditUI::on_save_clicked() {
  info.name = ui->name->text();
  info.hostName = ui->hostName->text();
  info.port = ui->sshPort->text().toUInt();
  info.authType = ui->authType->currentIndex() + 1;
  info.username = ui->userName->text();
  info.password = ui->password->text();
  info.publicKeyPath = ui->publickKeyFilePath->text();
  info.privateKeyPath = ui->privateKeyFilePath->text();
  info.passPhrase = ui->passPhrase->text();

  info.vncUserName = ui->vncUserName->text();
  info.vncPassword = ui->vncPassword->text();
  info.vncPort = ui->vncPort->text().toUInt();

  info.rdpUserName = ui->rdpUserName->text();
  info.rdpPassword = ui->rdpPassword->text();
  info.rdpPort = ui->rdpPort->text().toUInt();

  info.serialPortName = ui->serialPortName->currentText().trimmed();
  bool baudOk = false;
  const int baudRate = ui->serialBaudRate->currentText().trimmed().toInt(&baudOk);
  info.serialBaudRate = (baudOk && baudRate > 0) ? baudRate : 115200;
  info.serialDataBits = ui->serialDataBits->currentData().toInt();
  info.serialParity = ui->serialParity->currentData().toInt();
  info.serialStopBits = ui->serialStopBits->currentData().toInt();
  info.serialFlowControl = ui->serialFlowControl->currentData().toInt();
  info.normalizeSerialSettings();

  if (info.parentId == 0) {
    info.parentId = info.id;
    bool result = ConnectDao::GetInstance()->addConnectInfo(&info);
    if (result) {
      emit addSuccess(info);
      showSuccessAndClose("资源添加成功");
    }
  } else {
    bool result = ConnectDao::GetInstance()->updateConnectById(info);
    if (result) {
      emit updateSuccess(info);
      showSuccessAndClose("资源更新成功");
    }
  }
}

void ConnectEditUI::showSuccessAndClose(const QString &text) {
  // 先收起编辑窗口，再以它所属的窗口为父显示提示：成功提示不应该压在一个
  // 已经完成保存的编辑窗口上，否则看起来像编辑窗口没有退出。
  QWidget *owner = parentWidget();
  hide();
  MessageDialog::success(owner, "提示", text);
  this->close();
}

void ConnectEditUI::setConnectInfo(ConnectInfo info) {
  this->info = info;
  refreshPage();
}

void ConnectEditUI::on_selectPublicKeyFileButton_clicked() {
  QString filePath =
      QFileDialog::getOpenFileName(this, tr("选择公钥文件"), "", tr("*"), 0,
                                   QFileDialog::DontUseNativeDialog);
  ui->publickKeyFilePath->setText(filePath);
}

void ConnectEditUI::on_cancel_clicked() { this->close(); }

void ConnectEditUI::on_serialRefreshButton_clicked() { refreshSerialPorts(); }
