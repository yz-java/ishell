#ifndef NATIVECONSOLE_H
#define NATIVECONSOLE_H

#include <QWidget>

#include "connectinfo.h"

class ConnectionStatusOverlay;
class QAction;
class QSplitter;
class SSHClient;
class SshFilePanel;
class TerminalWidget;

// SSH console tab: SSHClient (libssh2) + the native TerminalWidget
// (libvterm + QPainter).  The old QWebEngineView + xterm.js console is gone.
class NativeConsole : public QWidget {
  Q_OBJECT

 public:
  NativeConsole(QWidget *parent, ConnectInfo *info);
  ~NativeConsole() override;

  SSHClient *sshClient() const { return sshClient_; }

 signals:
  // Emitted when the user chooses to close the tab from the status card.
  void closeRequested();

 protected:
  void closeEvent(QCloseEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;

 private:
  void startSession();
  void stopSession();
  void setFilePanelVisible(bool visible);
  QString connectionLabel() const;

  ConnectInfo connectInfo_;
  SSHClient *sshClient_ = nullptr;
  TerminalWidget *terminal_ = nullptr;
  ConnectionStatusOverlay *statusOverlay_ = nullptr;
  QSplitter *splitter_ = nullptr;
  SshFilePanel *filePanel_ = nullptr;
  QAction *filesAction_ = nullptr;
  bool channelOpen_ = false;
};

#endif  // NATIVECONSOLE_H
