#ifndef SFTPCLIENT_H
#define SFTPCLIENT_H

#include <QList>
#include <QString>
#include <QThread>

#include <atomic>
#include <functional>

#include <libssh2.h>
#include <libssh2_sftp.h>

#include "connectinfo.h"
#include "fileinfo.h"

class QSocketNotifier;

/**
 * SFTP / SCP 客户端。
 *
 * 网络与 libssh2 只在工作线程（run()）中使用。mkdir/rmdir/removeFile/rename
 * 等同步接口虽然可以从 GUI 线程直接调用，但内部会通过 BlockingQueuedConnection
 * 切换到工作线程执行，避免 GUI 线程与工作线程同时操作同一个 libssh2 会话。
 * 目录读取、上传、下载则通过排队信号异步执行，结果以批量信号返回。
 */
class SFTPClient : public QThread {
  Q_OBJECT

 public:
  explicit SFTPClient(const ConnectInfo &connectInfo);
  ~SFTPClient() override;

  bool mkdir(const QString &path);
  bool rmdir(const QString &path, bool reportError = true);
  bool removeFile(const QString &path);
  bool rename(const QString &sourceName, const QString &targetName);

  // GUI 线程可安全调用：工作线程是否已就绪。
  bool isReady() const;

  // 停止工作线程并释放连接；可重复调用。
  void stop();

  // 取消当前正在进行的上传/下载，但保留连接，后续操作仍可使用同一会话。
  // GUI 线程可安全调用（只写一个原子量）；正在进行的工作会尽快在下一个
  // 分块边界或 socket 等待处退出，半成品文件按失败流程清理。
  void cancelTransfer();

  // 取消传输时 fileUploadFailed/fileDownloadFailed 携带的消息，界面据此
  // 区分“用户取消”与真正的错误。
  static QString transferCancelledMessage();

 public slots:
  void opendir(const QString &sftpPath);
  void sftpUpload(const QString &filePath, const QString &remotePath);
  void sftpDownload(const QString &remotePath, const QString &localPath);

  // 真正的 SCP 传输（libssh2_scp_send64 / libssh2_scp_recv2）。
  // 只支持单个文件，且要求远端提供 scp 命令。
  void scpUpload(const QString &filePath, const QString &remotePath);
  void scpDownload(const QString &remotePath, const QString &localPath);

 signals:
  void asyncOpendir(const QString &sftpPath);
  void asyncSftpUpload(const QString &filePath, const QString &remotePath);
  void asyncSftpDownload(const QString &remotePath, const QString &localPath);
  void asyncScpUpload(const QString &filePath, const QString &remotePath);
  void asyncScpDownload(const QString &remotePath, const QString &localPath);

  // 一次目录读取完成后批量返回，避免每个条目跨线程投递一次事件。
  void directoryLoaded(const QString &dirPath,
                       const QList<FileInfo_S> &entries);
  void directoryLoadFailed(const QString &dirPath, const QString &message);

  // 传输进度：bytesPerSecond 为工作线程按滑动窗口算出的平均速率（字节/秒），
  // < 0 表示样本还不足以估算。最多每 100ms 发一次，结束时再发一次。
  void fileUploadProgress(qint64 fileSize, qint64 currentSize,
                          qint64 bytesPerSecond);
  void fileUploadSuccess();
  void fileUploadFailed(const QString &message);
  void fileDownloadProgress(qint64 fileSize, qint64 currentSize,
                            qint64 bytesPerSecond);
  void fileDownloadSuccess();
  void fileDownloadFailed(const QString &message);

  void errorMsg(const QString &msg);
  void successMsg(const QString &msg);
  // 仅在建立连接阶段失败时发出，界面据此显示连接状态卡片；
  // errorMsg 仍用于已连接后的目录/文件操作错误。
  void connectionFailed(const QString &reason, const QString &hint,
                        const QString &detail);
  void connectSuccess();
  void authSuccess();
  void initSftpSessionSuccess();
  void disconnected();

 protected:
  void run() override;

 private:
  ConnectInfo connectInfo;

  std::atomic<int> sock{-1};
  std::atomic<bool> stopRequested{false};
  std::atomic<bool> sessionReady{false};
  std::atomic<bool> transferCancelRequested{false};

  LIBSSH2_SESSION *session = nullptr;
  LIBSSH2_SFTP *sftp_session = nullptr;
  QSocketNotifier *socketNotifier = nullptr;

  bool connectToHost();
  bool openSession();
  bool auth();
  bool initSftpSession();

  // 在 GUI 线程调用时切到工作线程执行；已在工作线程时直接执行。
  bool runBlocking(const std::function<bool()> &operation);

  // 处理 libssh2 的 EAGAIN：等待 socket 可读/可写后重试。
  int runWithRetry(const std::function<int()> &operation);
  int waitSocket(int timeoutMs) const;

  bool getFileStat(const QString &filePath, LIBSSH2_SFTP_ATTRIBUTES *attrs);
  bool removeDirectoryRecursive(const QString &path);
  void closeScpChannel(LIBSSH2_CHANNEL *channel, bool graceful);
  void cleanupSession();
  void reportConnectionFailure(const QString &reason, const QString &hint,
                               const QString &detail = QString());
  QString lastErrorString() const;
};

#endif  // SFTPCLIENT_H
