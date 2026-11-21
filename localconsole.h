#ifndef LOCALCONSOLE_H
#define LOCALCONSOLE_H

#include <QWidget>

class PtyProcess;
class TerminalWidget;

#ifdef Q_OS_WIN
class QProcess;
#endif

// 主窗口默认页：本机默认命令行。
//
// Unix 通过 forkpty() 启动 $SHELL（找不到时回退到 /bin/bash 或 /bin/sh），
// Windows 通过 QProcess 启动 COMSPEC（cmd.exe）。终端渲染和输入仍复用
// TerminalWidget，字体/配色/回滚行数跟随“设置 → 终端”。
class LocalConsole : public QWidget {
  Q_OBJECT

 public:
  explicit LocalConsole(QWidget *parent = nullptr);
  ~LocalConsole() override;

  QString shellPath() const { return shellPath_; }

 protected:
  void resizeEvent(QResizeEvent *event) override;
  void showEvent(QShowEvent *event) override;

 private:
  void startShell();
  void sendInput(const QByteArray &bytes);
  void resizeShell(int columns, int rows);
  void notifyExited();
  static QString defaultShellPath();

  TerminalWidget *terminal_ = nullptr;
  QString shellPath_;
  bool exitNoticeShown_ = false;

#ifdef Q_OS_WIN
  QProcess *process_ = nullptr;
#else
  PtyProcess *pty_ = nullptr;
#endif
};

#endif  // LOCALCONSOLE_H
