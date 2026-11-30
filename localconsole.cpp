#ifdef _WIN32
// 必须早于任何 Qt / Windows 头定义，避免拉起旧版 winsock.h 以及 min/max 宏。
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#include "localconsole.h"

#include <QDir>
#include <QFileInfo>
#include <QResizeEvent>
#include <QStringList>
#include <QVector>

#include "terminal/terminalsettings.h"
#include "terminal/termwidget.h"

#ifdef Q_OS_WIN
#include <QProcess>
#include <QProcessEnvironment>
#include <windows.h>

namespace {

// cmd.exe 通过管道输出的是本机 OEM 代码页（中文系统为 936/GBK）字节，
// 而 TerminalWidget 按 UTF-8 解析，直接透传就会把中文显示成乱码。
UINT consoleCodePage() {
  static const UINT codePage = GetOEMCP();
  return codePage;
}

// 末尾若停在一个双字节字符的首字节上，返回需要留到下一块的字节数。
int oemIncompleteTail(const QByteArray &data) {
  int index = 0;
  const int size = data.size();
  while (index < size) {
    if (IsDBCSLeadByteEx(consoleCodePage(),
                         static_cast<BYTE>(data.at(index)))) {
      if (index + 1 >= size) {
        return size - index;
      }
      index += 2;
    } else {
      ++index;
    }
  }
  return 0;
}

// 末尾若停在一个不完整的 UTF-8 序列上，返回需要留到下一块的字节数。
int utf8IncompleteTail(const QByteArray &data) {
  const int size = data.size();
  int index = size - 1;
  int back = 0;
  while (index >= 0 && back < 3 &&
         (static_cast<unsigned char>(data.at(index)) & 0xC0) == 0x80) {
    --index;
    ++back;
  }
  if (index < 0) {
    return 0;
  }
  const unsigned char lead = static_cast<unsigned char>(data.at(index));
  int expected = 0;
  if ((lead & 0x80) == 0x00) {
    expected = 1;
  } else if ((lead & 0xE0) == 0xC0) {
    expected = 2;
  } else if ((lead & 0xF0) == 0xE0) {
    expected = 3;
  } else if ((lead & 0xF8) == 0xF0) {
    expected = 4;
  } else {
    return 0;
  }
  const int available = size - index;
  return available < expected ? available : 0;
}

QByteArray oemToUtf8(const QByteArray &data, QByteArray *carry) {
  if (!carry) {
    return data;
  }
  QByteArray buffer = *carry + data;
  carry->clear();
  if (buffer.isEmpty()) {
    return QByteArray();
  }

  const int incomplete = oemIncompleteTail(buffer);
  if (incomplete > 0) {
    *carry = buffer.right(incomplete);
    buffer.chop(incomplete);
  }
  if (buffer.isEmpty()) {
    return QByteArray();
  }

  const UINT codePage = consoleCodePage();
  const int wideLength = MultiByteToWideChar(codePage, 0, buffer.constData(),
                                             buffer.size(), nullptr, 0);
  if (wideLength <= 0) {
    return buffer;  // 转换失败时原样透传，行为与修复前一致
  }
  QVector<wchar_t> wide(wideLength);
  MultiByteToWideChar(codePage, 0, buffer.constData(), buffer.size(),
                      wide.data(), wideLength);
  return QString::fromWCharArray(wide.constData(), wideLength).toUtf8();
}

QByteArray utf8ToOem(const QByteArray &data, QByteArray *carry) {
  if (!carry) {
    return data;
  }
  QByteArray buffer = *carry + data;
  carry->clear();
  if (buffer.isEmpty()) {
    return QByteArray();
  }

  const int incomplete = utf8IncompleteTail(buffer);
  if (incomplete > 0) {
    *carry = buffer.right(incomplete);
    buffer.chop(incomplete);
  }
  if (buffer.isEmpty()) {
    return QByteArray();
  }

  const QString text = QString::fromUtf8(buffer);
  const UINT codePage = consoleCodePage();
  const int byteLength = WideCharToMultiByte(
      codePage, 0, reinterpret_cast<const wchar_t *>(text.utf16()),
      text.size(), nullptr, 0, nullptr, nullptr);
  if (byteLength <= 0) {
    return buffer;
  }
  QByteArray converted(byteLength, Qt::Uninitialized);
  WideCharToMultiByte(codePage, 0,
                      reinterpret_cast<const wchar_t *>(text.utf16()),
                      text.size(), converted.data(), byteLength, nullptr,
                      nullptr);
  return converted;
}

}  // namespace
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
      // cmd.exe 输出的是 OEM 代码页字节，转成 UTF-8 再交给终端渲染。
      terminal_->feed(
          oemToUtf8(process_->readAllStandardOutput(), &outputCarry_));
    }
  });
  // Qt 5 declares both finished(int) and finished(int, ExitStatus), so the
  // signal needs to be disambiguated for the new-style connect syntax.
  connect(process_, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
          this, [this](int, QProcess::ExitStatus) { notifyExited(); });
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
  // 把退格规范成 BS。终端送来的是 UTF-8，需转回 OEM 代码页再写入。
  QByteArray toProcess = bytes;
  toProcess.replace('\r', "\r\n");
  toProcess.replace(char(0x7f), "\b");
  process_->write(utf8ToOem(toProcess, &inputCarry_));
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
