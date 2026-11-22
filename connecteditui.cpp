#include "connecteditui.h"

#include <QComboBox>
#include <QFileDialog>
#include <QIntValidator>
#include <QList>
#include <QSerialPortInfo>
#include <QSignalBlocker>
#include <QSizePolicy>

#include "apptheme.h"
#include "db/connectdao.h"
#include "ui_connecteditui.h"
#include "components/messagedialog.h"

namespace {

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

}  // namespace

ConnectEditUI::ConnectEditUI(QWidget *parent, QString title)
    : QDialog(parent), ui(new Ui::ConnectEditUI) {
  ui->setupUi(this);
  setAttribute(Qt::WA_DeleteOnClose);
  setWindowTitle(title);
  setWindowFlags(windowFlags() &
                 ~Qt::WindowMaximizeButtonHint); // 禁止最大化按钮
  setFixedSize(this->width(), this->height());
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
  refreshSerialPorts();
  refreshPage();
}

void ConnectEditUI::setupConnectTypes() {
  // 用下拉列表代替原来的四个页签，选中项通过 QStackedWidget 切换内容。
  const char *const kTypes[] = {"SSH 认证", "VNC 认证", "RDP 认证", "串口"};
  for (const char *type : kTypes) {
    ui->connectType->addItem(QString::fromUtf8(type));
  }
  ui->connectType->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  ui->connectionStack->setSizePolicy(QSizePolicy::Preferred,
                                     QSizePolicy::Expanding);
  connect(ui->connectType,
          QOverload<int>::of(&QComboBox::currentIndexChanged), this,
          &ConnectEditUI::on_connectType_currentIndexChanged);
  ui->connectType->setCurrentIndex(0);
  ui->connectionStack->setCurrentIndex(0);
  updateHostFieldVisibility(0);
}

void ConnectEditUI::on_connectType_currentIndexChanged(int index) {
  if (index >= 0 && index < ui->connectionStack->count()) {
    ui->connectionStack->setCurrentIndex(index);
    updateHostFieldVisibility(index);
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
  ui->connectType->setCurrentIndex(typeIndex);
  ui->connectionStack->setCurrentIndex(typeIndex);
  updateHostFieldVisibility(typeIndex);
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
      MessageDialog::success(this, "提示", "资源添加成功");
    }
  } else {
    bool result = ConnectDao::GetInstance()->updateConnectById(info);
    if (result) {
      emit updateSuccess(info);
      MessageDialog::success(this, "提示", "资源更新成功");
      this->close();
    }
  }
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
