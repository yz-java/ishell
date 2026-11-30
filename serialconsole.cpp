#include "serialconsole.h"

#include <QAction>
#include <QCloseEvent>
#include <QLabel>
#include <QResizeEvent>
#include <QSerialPort>
#include <QToolBar>
#include <QVBoxLayout>

#include "components/connectionstatusoverlay.h"
#include "terminal/terminalsettings.h"
#include "terminal/termwidget.h"

namespace {

// 串口参数在 ConnectInfo 中使用自有编号，这里集中转换成 QSerialPort 的枚举。
QSerialPort::DataBits toDataBits(int bits) {
  switch (bits) {
    case 5:
      return QSerialPort::Data5;
    case 6:
      return QSerialPort::Data6;
    case 7:
      return QSerialPort::Data7;
    default:
      return QSerialPort::Data8;
  }
}

QSerialPort::Parity toParity(int parity) {
  switch (parity) {
    case 1:
      return QSerialPort::OddParity;
    case 2:
      return QSerialPort::EvenParity;
    case 3:
      return QSerialPort::MarkParity;
    case 4:
      return QSerialPort::SpaceParity;
    default:
      return QSerialPort::NoParity;
  }
}

QSerialPort::StopBits toStopBits(int stopBits) {
  switch (stopBits) {
    case 1:
      return QSerialPort::OneAndHalfStop;
    case 2:
      return QSerialPort::TwoStop;
    default:
      return QSerialPort::OneStop;
  }
}

QSerialPort::FlowControl toFlowControl(int flowControl) {
  switch (flowControl) {
    case 1:
      return QSerialPort::HardwareControl;
    case 2:
      return QSerialPort::SoftwareControl;
    default:
      return QSerialPort::NoFlowControl;
  }
}

// “115200 8N1”风格的参数摘要，工具栏和状态卡片共用。
QString serialSummary(const ConnectInfo &info) {
  QString parity = QStringLiteral("N");
  switch (info.serialParity) {
    case 1:
      parity = QStringLiteral("O");
      break;
    case 2:
      parity = QStringLiteral("E");
      break;
    case 3:
      parity = QStringLiteral("M");
      break;
    case 4:
      parity = QStringLiteral("S");
      break;
    default:
      break;
  }
  QString stopBits = QStringLiteral("1");
  if (info.serialStopBits == 1) {
    stopBits = QStringLiteral("1.5");
  } else if (info.serialStopBits == 2) {
    stopBits = QStringLiteral("2");
  }
  QString summary = QStringLiteral("%1 %2%3%4")
                        .arg(info.serialBaudRate)
                        .arg(info.serialDataBits)
                        .arg(parity, stopBits);
  if (info.serialFlowControl == 1) {
    summary += QStringLiteral(" · RTS/CTS");
  } else if (info.serialFlowControl == 2) {
    summary += QStringLiteral(" · XON/XOFF");
  }
  return summary;
}

// 本地回显只用于设备本身不回显的场景。方向键等转义序列不回显，
// 回车和退格转换成终端能正确显示的字节。
QByteArray echoedBytes(const QByteArray &input) {
  if (input.contains('\x1b')) {
    return QByteArray();
  }
  QByteArray echo;
  for (int i = 0; i < input.size(); ++i) {
    const char ch = input.at(i);
    if (ch == '\r') {
      echo += "\r\n";
    } else if (ch == 0x7f || ch == '\b') {
      echo += "\b \b";
    } else if (ch == '\t') {
      echo += '\t';
    } else if (ch == 0x03) {
      echo += "^C\r\n";
    } else if (static_cast<unsigned char>(ch) >= 0x20) {
      echo.append(ch);
    }
  }
  return echo;
}

}  // namespace

SerialConsole::SerialConsole(QWidget *parent, const ConnectInfo &info)
    : QWidget(parent), info_(info) {
  setAttribute(Qt::WA_DeleteOnClose);
  setProperty("type", "serial");

  QVBoxLayout *rootLayout = new QVBoxLayout(this);
  rootLayout->setContentsMargins(0, 0, 0, 0);
  rootLayout->setSpacing(0);

  QToolBar *toolBar = new QToolBar(this);
  toolBar->setObjectName(QStringLiteral("sessionToolBar"));
  toolBar->setMovable(false);
  toolBar->setFloatable(false);
  toolBar->setIconSize(QSize(18, 18));
  toolBar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);

  QAction *reconnectAction = toolBar->addAction(
      QIcon(QStringLiteral(":/icons/refresh.png")), tr("重连"));
  reconnectAction->setToolTip(tr("关闭并重新打开当前串口"));
  connect(reconnectAction, &QAction::triggered, this,
          [this]() { startSession(); });

  localEchoAction_ = toolBar->addAction(tr("本地回显"));
  localEchoAction_->setCheckable(true);
  localEchoAction_->setToolTip(tr("设备不回显输入时，把键入内容显示在终端上"));
  connect(localEchoAction_, &QAction::toggled, this,
          [this](bool checked) { localEcho_ = checked; });

  QWidget *toolBarSpacer = new QWidget(toolBar);
  toolBarSpacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  toolBar->addWidget(toolBarSpacer);

  parameterLabel_ = new QLabel(targetLabel(), toolBar);
  parameterLabel_->setObjectName(QStringLiteral("sessionHostLabel"));
  parameterLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  toolBar->addWidget(parameterLabel_);

  rootLayout->addWidget(toolBar);

  terminal_ = new TerminalWidget(this);
  terminal_->setTerminalFont(TerminalSettings::instance()->font());
  terminal_->setScrollbackLimit(TerminalSettings::instance()->scrollbackLines());
  terminal_->setColorScheme(TerminalSettings::instance()->foregroundColor(),
                            TerminalSettings::instance()->backgroundColor());
  connect(TerminalSettings::instance(), &TerminalSettings::fontChanged, terminal_,
          [this](const QFont &font) { terminal_->setTerminalFont(font); });
  connect(TerminalSettings::instance(), &TerminalSettings::scrollbackLinesChanged,
          terminal_, [this](int lines) { terminal_->setScrollbackLimit(lines); });
  connect(TerminalSettings::instance(), &TerminalSettings::colorsChanged, terminal_,
          [this](const QColor &foreground, const QColor &background) {
            terminal_->setColorScheme(foreground, background);
          });

  connect(terminal_, &TerminalWidget::input, this,
          [this](const QByteArray &bytes) { writeToPort(bytes); });

  rootLayout->addWidget(terminal_, 1);

  statusOverlay_ = new ConnectionStatusOverlay(this);
  statusOverlay_->setGeometry(rect());
  statusOverlay_->raise();
  connect(statusOverlay_, &ConnectionStatusOverlay::retryRequested, this,
          [this]() { startSession(); });
  connect(statusOverlay_, &ConnectionStatusOverlay::closeRequested, this,
          [this]() { emit closeRequested(); });

  terminal_->setFocus();
  startSession();
}

SerialConsole::~SerialConsole() { stopSession(); }

void SerialConsole::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  if (statusOverlay_) {
    statusOverlay_->setGeometry(rect());
  }
}

void SerialConsole::closeEvent(QCloseEvent *event) {
  stopSession();
  event->accept();
}

QString SerialConsole::targetLabel() const {
  if (info_.serialPortName.trimmed().isEmpty()) {
    return tr("未配置串口");
  }
  return QStringLiteral("%1 · %2").arg(info_.serialPortName, serialSummary(info_));
}

void SerialConsole::updateParameterLabel() {
  if (parameterLabel_) {
    parameterLabel_->setText(targetLabel());
    parameterLabel_->setToolTip(targetLabel());
  }
}

void SerialConsole::startSession() {
  stopSession();
  updateParameterLabel();
  terminal_->clearScrollback();
  statusOverlay_->showConnecting(targetLabel(),
                                 tr("正在打开串口，请稍候…"));

  if (info_.serialPortName.trimmed().isEmpty()) {
    statusOverlay_->showFailure(
        targetLabel(), tr("未配置串口设备"),
        tr("请右键该资源选择“编辑”，在“类型”下拉框选择“串口”并配置设备后重试。"));
    return;
  }

  if (!port_) {
    port_ = new QSerialPort(this);
  }
  port_->setPortName(info_.serialPortName);
  port_->setBaudRate(info_.serialBaudRate);
  port_->setDataBits(toDataBits(info_.serialDataBits));
  port_->setParity(toParity(info_.serialParity));
  port_->setStopBits(toStopBits(info_.serialStopBits));
  port_->setFlowControl(toFlowControl(info_.serialFlowControl));

  connect(port_, &QSerialPort::readyRead, this, [this]() {
    if (port_ && port_->isOpen()) {
      terminal_->feed(port_->readAll());
    }
  });
  connect(port_, &QSerialPort::errorOccurred, this,
          [this](QSerialPort::SerialPortError error) {
            handlePortError(static_cast<int>(error));
          });

  // open() 失败也会发出 errorOccurred，这里先屏蔽，统一由下面的返回值处理，
  // 避免同一错误弹出两次状态卡片。
  suppressErrors_ = true;
  const bool opened = port_->open(QIODevice::ReadWrite);
  suppressErrors_ = false;

  if (opened) {
    sessionOpen_ = true;
    statusOverlay_->hideOverlay();
    terminal_->setFocus();
    return;
  }

  const int error = static_cast<int>(port_->error());
  const QString detail = port_->errorString();
  stopSession();
  showPortFailure(error, detail);
}

void SerialConsole::stopSession() {
  sessionOpen_ = false;
  if (!port_) {
    return;
  }
  QSerialPort *port = port_;
  port_ = nullptr;
  port->disconnect(this);
  if (port->isOpen()) {
    port->flush();
    port->close();
  }
  port->deleteLater();
}

void SerialConsole::writeToPort(const QByteArray &bytes) {
  if (bytes.isEmpty()) {
    return;
  }
  if (localEcho_) {
    terminal_->feed(echoedBytes(bytes));
  }
  if (port_ && port_->isOpen()) {
    port_->write(bytes);
  }
}

void SerialConsole::handlePortError(int error) {
  if (!port_ || suppressErrors_ || !sessionOpen_) {
    return;
  }
  const QSerialPort::SerialPortError serialError =
      static_cast<QSerialPort::SerialPortError>(error);
  if (serialError == QSerialPort::NoError) {
    return;
  }
  // 读写过程中的个别瞬时错误由 QSerialPort 内部处理；只有设备断开、权限
  // 变化或设备消失才结束会话并展示状态卡片。
  if (serialError != QSerialPort::ResourceError &&
      serialError != QSerialPort::PermissionError &&
      serialError != QSerialPort::DeviceNotFoundError) {
    return;
  }
  const QString detail = port_->errorString();
  stopSession();
  showPortFailure(static_cast<int>(serialError), detail);
}

void SerialConsole::showPortFailure(int error, const QString &detail) {
  QString reason;
  QString hint;
  switch (static_cast<QSerialPort::SerialPortError>(error)) {
    case QSerialPort::DeviceNotFoundError:
      reason = tr("串口设备不存在");
      hint = tr(
          "请确认设备已连接、设备名正确。Linux 常见设备为 /dev/ttyUSB0、"
          "/dev/ttyACM0，Windows 常见设备为 COM3。");
      break;
    case QSerialPort::PermissionError:
      reason = tr("没有串口访问权限");
      hint = tr(
          "Linux 下请把当前用户加入 dialout 组（sudo usermod -aG dialout "
          "$USER）并重新登录；Windows 下请确认设备未被其他用户占用。");
      break;
    case QSerialPort::OpenError:
      reason = tr("无法打开串口");
      hint = tr(
          "串口可能正被其他程序占用（例如串口助手、ModemManager），"
          "请先关闭占用程序后重试。");
      break;
    case QSerialPort::ResourceError:
      reason = tr("串口设备已断开");
      hint = tr("USB 串口可能被拔出或驱动异常，请重新连接设备后重试。");
      break;
    case QSerialPort::UnsupportedOperationError:
      reason = tr("当前串口不支持该操作或参数");
      hint = tr("请检查波特率、数据位、校验位、停止位和流控是否被设备支持。");
      break;
    case QSerialPort::NotOpenError:
      reason = tr("串口未打开");
      hint = tr("请点击“重试”重新打开串口。");
      break;
    default:
      reason = tr("串口通信异常");
      hint = tr("请检查设备连接和通信参数后重试。");
      break;
  }
  statusOverlay_->showFailure(targetLabel(), reason, hint, detail);
}
