#include "localconsole.h"

#include <QDir>
#include <QFileInfo>
#include <QResizeEvent>
#include <QStringList>

#include "terminal/terminalsettings.h"
#include "terminal/termwidget.h"

#ifdef Q_OS_WIN
#include <QProcess>
#include <QProcessEnvironment>
#else
#include <pwd.h>
#include <unistd.h>

#include "terminal/ptyprocess.h"
#endif

LocalConsole::LocalConsole(QWidget *parent) : QWidget(parent) {
  setAttribute(Qt::WA_DeleteOnClose);
  setProperty("type", "local");

  terminal_ = new TerminalWidget(this);
  terminal_->setGeometry(rect());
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
          [this](const QByteArray &bytes) { sendInput(bytes); });
  connect(terminal_, &TerminalWidget::sizeChanged, this,
          [this](int columns, int rows) { resizeShell(columns, rows); });

  startShell();
  terminal_->setFocus();
}

LocalConsole::~LocalConsole() {
#ifdef Q_OS_WIN
  if (process_) {
    process_->kill();
    process_->waitForFinished(500);
  }
#endif
}

void LocalConsole::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  if (terminal_) {
    terminal_->setGeometry(rect());
  }
}

void LocalConsole::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  if (terminal_) {
    terminal_->setFocus();
  }
}

QString LocalConsole::defaultShellPath() {
#ifdef Q_OS_WIN
  const QString comspec = qEnvironmentVariable("COMSPEC");
  return comspec.isEmpty() ? QStringLiteral("cmd.exe") : comspec;
#else
  QString shell = qEnvironmentVariable("SHELL");
  if (shell.isEmpty()) {
    struct passwd *pw = getpwuid(getuid());
    if (pw && pw->pw_shell) {
      shell = QString::fromLocal8Bit(pw->pw_shell);
    }
  }
  if (shell.isEmpty() || !QFileInfo(shell).isExecutable()) {
    shell = QFileInfo(QStringLiteral("/bin/bash")).isExecutable()
                ? QStringLiteral("/bin/bash")
                : QStringLiteral("/bin/sh");
  }
  return shell;
#endif
}

void LocalConsole::startShell() {
  shellPath_ = defaultShellPath();
  exitNoticeShown_ = false;

#ifdef Q_OS_WIN
  process_ = new QProcess(this);
  process_->setProcessChannelMode(QProcess::MergedChannels);
  process_->setWorkingDirectory(QDir::homePath());

  QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
  environment.insert(QStringLiteral("TERM"),
                     TerminalSettings::instance()->termType());
  process_->setProcessEnvironment(environment);

  connect(process_, &QProcess::readyReadStandardOutput, this, [this]() {
    if (process_) {
      terminal_->feed(process_->readAllStandardOutput());
    }
  });
  connect(process_, &QProcess::finished, this,
          [this](int, QProcess::ExitStatus) { notifyExited(); });
  connect(process_, &QProcess::errorOccurred, this,
          [this](QProcess::ProcessError) {
            if (process_ && process_->state() == QProcess::NotRunning) {
              notifyExited();
            }
          });

  process_->start(shellPath_, QStringList());
  if (!process_->waitForStarted(1000)) {
    notifyExited();
  }
#else
  pty_ = new PtyProcess(this);
  connect(pty_, &PtyProcess::readyRead, terminal_, &TerminalWidget::feed);
  connect(pty_, &PtyProcess::exited, this, [this](int) { notifyExited(); });

  const bool started = pty_->start(
      shellPath_, QStringList(), terminal_->columns(), terminal_->rows(),
      TerminalSettings::instance()->termType(), QDir::homePath());
  if (!started) {
    const QByteArray message =
        QStringLiteral(
            "\r\n\x1b[31m无法启动本地终端：%1\r\n"
            "请检查系统默认 shell 是否存在并可执行。\x1b[0m\r\n")
            .arg(shellPath_)
            .toUtf8();
    terminal_->feed(message);
  }
#endif
}

void LocalConsole::sendInput(const QByteArray &bytes) {
  if (bytes.isEmpty()) {
    return;
  }

#ifdef Q_OS_WIN
  if (!process_ || process_->state() != QProcess::Running) {
    return;
  }
  // QProcess 使用管道而不是 PTY，cmd.exe 不会回显输入。这里做最小可用的
  // 本地回显：普通字符、回车和退格；转义序列（方向键等）不显示也不处理。
  if (!bytes.contains('\x1b')) {
    QByteArray echo;
    const int size = bytes.size();
    for (int i = 0; i < size; ++i) {
      const char ch = bytes.at(i);
      if (ch == '\r') {
        echo += "\r\n";
      } else if (ch == 0x7f) {
        echo += "\b \b";
      } else if (ch == 0x03) {
        echo += "^C\r\n";
      } else {
        echo.append(ch);
      }
    }
    terminal_->feed(echo);
  }
  // cmd.exe 从管道读取时按 Windows 文本行处理：把 Enter 规范成 CRLF，
  // 把退格规范成 BS。
  QByteArray toProcess = bytes;
  toProcess.replace('\r', "\r\n");
  toProcess.replace(char(0x7f), "\b");
  process_->write(toProcess);
#else
  if (pty_) {
    pty_->write(bytes);
  }
#endif
}

void LocalConsole::resizeShell(int columns, int rows) {
#ifndef Q_OS_WIN
  if (pty_) {
    pty_->resize(columns, rows);
  }
#else
  Q_UNUSED(columns);
  Q_UNUSED(rows);
#endif
}

void LocalConsole::notifyExited() {
  if (exitNoticeShown_) {
    return;
  }
  exitNoticeShown_ = true;
  terminal_->feed(
      QStringLiteral(
          "\r\n\x1b[90m[本地终端已退出，关闭该标签页可重新打开]\x1b[0m\r\n")
          .toUtf8());
}
