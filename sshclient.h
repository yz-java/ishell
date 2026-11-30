#ifndef SSHCLIENT_H
#define SSHCLIENT_H

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <libssh2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

#include <QByteArray>
#include <QDebug>
#include <QMutex>
#include <QString>
#include <QThread>
#include <atomic>
#include <iostream>
using namespace std;

#define READ_BUF_SIZE 1024

#ifdef WIN32
#pragma execution_character_set("utf-8")
#else
#include <arpa/inet.h>
#include <libgen.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

class SSHClient : public QThread {
  Q_OBJECT
public:
  SSHClient(QString hostName, QString port, QString username, QString password);

  SSHClient(QString hostName, QString port, QString username,
            QString publicKeyPath, QString privateKeyPath, QString passPhrase);

  ~SSHClient();

  // TERM value sent in the pty request. Call before start() so the session
  // thread observes the value when it opens the channel.
  void setTerminalType(const QString &termType);

  int pty_rows = 0;

  int pty_cols = 0;

  bool connect();

  bool openSession();

  bool userauth();

  bool open_channel();

  void free_channel();

  void close_session();

  void close_connect();

  void stop();

  void exec(QString shell);

  // Raw byte path for the native terminal widget (no UTF-8 re-encoding).
  // Thread-safe: the data is queued and written from the session thread.
  void writeBytes(const QByteArray &bytes);

  // Thread-safe: the request is queued and applied from the session thread,
  // so it works even before the channel exists (applied when it opens).
  void setChannelRequestPtySize(int row, int column);

private:
  int sock = -1;

  unsigned long hostaddr = 0;

  int port = 22;

  QString hostName;

  QString username;

  QString password;

  QString publicKeyPath;

  QString privateKeyPath;

  QString passPhrase;

  int authType = 1;

  QString terminalType_ = QStringLiteral("xterm-256color");

  struct sockaddr_in sin;

  LIBSSH2_SESSION *session = NULL;

  LIBSSH2_CHANNEL *channel = NULL;

  QMutex ioMutex_;
  QByteArray pendingWrite_;
  bool hasPendingSize_ = false;
  int pendingRows_ = 0;
  int pendingCols_ = 0;

  /* For select on stdin */
  fd_set set;

  struct timeval timeval_out;

  void run() override;

  // Session-thread only: flush queued pty-size changes and writes.
  void applyPendingIo();

  bool ensureLibrary();
  void reportFailure(const QString &reason, const QString &hint,
                     const QString &detail = QString());
  void cleanupConnection();

  std::atomic<bool> stopRequested_{false};

signals:
  // reason: short user-facing reason; hint: what the user can check/do;
  // detail: technical libssh2 / errno text, kept out of the terminal output.
  void errorMsg(const QString &reason, const QString &hint,
                const QString &detail);
  void readChannelData(QString data);
  // Raw pty output, including bytes that are not valid UTF-8 yet.
  void channelDataBytes(const QByteArray &data);
  void connectSuccess();
  void disconnected(const QString &reason);
  void authSuccess();
  void openChannelSuccess();
};

#endif // SSHCLIENT_H