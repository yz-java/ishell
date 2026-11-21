#ifndef PTYPROCESS_H
#define PTYPROCESS_H

#include <QByteArray>
#include <QObject>
#include <QStringList>

class QSocketNotifier;

// Minimal local pty helper (Unix only): forkpty() + QSocketNotifier.
// This is what the demo uses to run a real $SHELL without any SSH layer.
class PtyProcess : public QObject {
  Q_OBJECT

 public:
  explicit PtyProcess(QObject *parent = nullptr);
  ~PtyProcess() override;

  bool start(const QString &program, const QStringList &arguments, int columns,
             int rows,
             const QString &termType = QStringLiteral("xterm-256color"),
             const QString &workingDirectory = QString());
  bool isRunning() const { return masterFd_ >= 0; }

 public slots:
  void write(const QByteArray &bytes);
  void resize(int columns, int rows);
  void terminate();

 signals:
  void readyRead(const QByteArray &bytes);
  void exited(int status);

 private slots:
  void onReadable();

 private:
  void closeMasterFd();

  int masterFd_ = -1;
  qint64 childPid_ = 0;
  QSocketNotifier *notifier_ = nullptr;
};

#endif  // PTYPROCESS_H
