#ifndef SERIALCONSOLE_H
#define SERIALCONSOLE_H

#include <QByteArray>
#include <QWidget>

#include "connectinfo.h"

class ConnectionStatusOverlay;
class QAction;
class QLabel;
class QSerialPort;
class TerminalWidget;

// 串口会话页签：QSerialPort + 原生 TerminalWidget。
//
// 串口没有“登录”过程，打开设备成功即可收发数据；打开失败或设备中途断开时，
// 复用 SSH 会话的状态卡片给出中文原因和排查建议，并允许重试。
class SerialConsole : public QWidget {
  Q_OBJECT

 public:
  SerialConsole(QWidget *parent, const ConnectInfo &info);
  ~SerialConsole() override;

 signals:
  // 状态卡片里的“关闭标签页”走和页签关闭按钮相同的路径。
  void closeRequested();

 protected:
  void closeEvent(QCloseEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;

 private:
  void startSession();
  void stopSession();
  void writeToPort(const QByteArray &bytes);
  void handlePortError(int error);
  void showPortFailure(int error, const QString &detail);
  void updateParameterLabel();
  QString targetLabel() const;

  ConnectInfo info_;
  QSerialPort *port_ = nullptr;
  TerminalWidget *terminal_ = nullptr;
  ConnectionStatusOverlay *statusOverlay_ = nullptr;
  QAction *localEchoAction_ = nullptr;
  QLabel *parameterLabel_ = nullptr;
  bool sessionOpen_ = false;
  bool suppressErrors_ = false;
  bool localEcho_ = false;
};

#endif  // SERIALCONSOLE_H
