#include "ptyprocess.h"

#include <QSocketNotifier>
#include <QVector>

#ifdef Q_OS_UNIX

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#if defined(Q_OS_LINUX) || defined(Q_OS_ANDROID)
#include <pty.h>
#elif defined(Q_OS_MACOS) || defined(Q_OS_FREEBSD) || defined(Q_OS_NETBSD) || \
    defined(Q_OS_OPENBSD)
#include <util.h>
#else
#include <pty.h>
#endif

#else

#include <stdlib.h>

#endif

PtyProcess::PtyProcess(QObject *parent) : QObject(parent) {}

PtyProcess::~PtyProcess() {
  terminate();
  closeMasterFd();
}

bool PtyProcess::start(const QString &program, const QStringList &arguments,
                       int columns, int rows, const QString &termType,
                       const QString &workingDirectory) {
#ifdef Q_OS_UNIX
  if (isRunning()) {
    return false;
  }

  QByteArray programBytes = program.toLocal8Bit();
  QByteArray termBytes = termType.toLocal8Bit();
  QByteArray workingDirectoryBytes = workingDirectory.toLocal8Bit();
  QVector<QByteArray> argumentBytes;
  argumentBytes.append(programBytes);
  for (const QString &argument : arguments) {
    argumentBytes.append(argument.toLocal8Bit());
  }
  QVector<char *> argv;
  for (QByteArray &argument : argumentBytes) {
    argv.append(argument.data());
  }
  argv.append(nullptr);

  struct winsize windowSize;
  memset(&windowSize, 0, sizeof(windowSize));
  windowSize.ws_col = static_cast<unsigned short>(qMax(1, columns));
  windowSize.ws_row = static_cast<unsigned short>(qMax(1, rows));

  int masterFd = -1;
  const pid_t pid = ::forkpty(&masterFd, nullptr, nullptr, &windowSize);
  if (pid < 0) {
    return false;
  }

  if (pid == 0) {
    // Child: only async-signal-safe work until execvp().
    ::setenv("TERM", termBytes.constData(), 1);
    ::setenv("COLORTERM", "truecolor", 1);
    if (!workingDirectoryBytes.isEmpty() &&
        ::chdir(workingDirectoryBytes.constData()) != 0) {
      // Keep the inherited working directory if the home path is unavailable.
    }
    ::execvp(programBytes.constData(), argv.data());
    ::_exit(127);
  }

  masterFd_ = masterFd;
  childPid_ = pid;
  const int flags = ::fcntl(masterFd_, F_GETFL);
  if (flags >= 0) {
    ::fcntl(masterFd_, F_SETFL, flags | O_NONBLOCK);
  }

  notifier_ = new QSocketNotifier(masterFd_, QSocketNotifier::Read, this);
  connect(notifier_, &QSocketNotifier::activated, this, &PtyProcess::onReadable);
  return true;
#else
  Q_UNUSED(program);
  Q_UNUSED(arguments);
  Q_UNUSED(columns);
  Q_UNUSED(rows);
  Q_UNUSED(termType);
  Q_UNUSED(workingDirectory);
  return false;
#endif
}

void PtyProcess::write(const QByteArray &bytes) {
#ifdef Q_OS_UNIX
  if (masterFd_ < 0 || bytes.isEmpty()) {
    return;
  }
  qint64 offset = 0;
  while (offset < bytes.size()) {
    const ssize_t written =
        ::write(masterFd_, bytes.constData() + offset, size_t(bytes.size() - offset));
    if (written > 0) {
      offset += written;
      continue;
    }
    if (written < 0 && (errno == EINTR)) {
      continue;
    }
    break;  // EAGAIN: the child is not reading; drop the rest for now
  }
#else
  Q_UNUSED(bytes);
#endif
}

void PtyProcess::resize(int columns, int rows) {
#ifdef Q_OS_UNIX
  if (masterFd_ < 0) {
    return;
  }
  struct winsize windowSize;
  memset(&windowSize, 0, sizeof(windowSize));
  windowSize.ws_col = static_cast<unsigned short>(qMax(1, columns));
  windowSize.ws_row = static_cast<unsigned short>(qMax(1, rows));
  ::ioctl(masterFd_, TIOCSWINSZ, &windowSize);
#else
  Q_UNUSED(columns);
  Q_UNUSED(rows);
#endif
}

void PtyProcess::terminate() {
#ifdef Q_OS_UNIX
  if (childPid_ > 0) {
    ::kill(pid_t(childPid_), SIGHUP);
    int status = 0;
    ::waitpid(pid_t(childPid_), &status, WNOHANG);
    childPid_ = 0;
  }
#endif
}

void PtyProcess::onReadable() {
#ifdef Q_OS_UNIX
  if (masterFd_ < 0) {
    return;
  }
  char buffer[8192];
  while (true) {
    const ssize_t count = ::read(masterFd_, buffer, sizeof(buffer));
    if (count > 0) {
      emit readyRead(QByteArray(buffer, int(count)));
      continue;
    }
    if (count == 0) {
      closeMasterFd();
      emit exited(0);
      return;
    }
    if (errno == EINTR) {
      continue;
    }
    if (errno == EAGAIN || errno == EWOULDBLOCK) {
      return;
    }
    closeMasterFd();
    emit exited(-1);
    return;
  }
#endif
}

void PtyProcess::closeMasterFd() {
#ifdef Q_OS_UNIX
  if (notifier_) {
    notifier_->setEnabled(false);
    notifier_->deleteLater();
    notifier_ = nullptr;
  }
  if (masterFd_ >= 0) {
    ::close(masterFd_);
    masterFd_ = -1;
  }
#endif
}
