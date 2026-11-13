#ifndef NATIVECONSOLE_H
#define NATIVECONSOLE_H

#include <QWidget>

#include "connectinfo.h"

class SSHClient;
class TerminalWidget;

// SSH console tab: SSHClient (libssh2) + the native TerminalWidget
// (libvterm + QPainter).  The old QWebEngineView + xterm.js console is gone.
class NativeConsole : public QWidget {
  Q_OBJECT

 public:
  NativeConsole(QWidget *parent, ConnectInfo *info);
  ~NativeConsole() override;

  SSHClient *sshClient() const { return sshClient_; }

 protected:
  void closeEvent(QCloseEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;

 private:
  void startSession();
  void appendNotice(const QString &text, const char *color);
  void stopSession();

  ConnectInfo connectInfo_;
  SSHClient *sshClient_ = nullptr;
  TerminalWidget *terminal_ = nullptr;
  bool channelOpen_ = false;
};

#endif  // NATIVECONSOLE_H
