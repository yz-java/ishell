#include "sftpclient.h"

#include <QAbstractSocket>
#include <QDateTime>
#include <QDebug>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QHostInfo>
#include <QQueue>
#include <QSocketNotifier>

#include <cstring>

#ifdef WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace {

const int kBufferSize = 1024 * 1024;
const int kIoTimeoutMs = 10000;
const int kMaxTimeouts = 3;
const int kConnectTimeoutSeconds = 30;

// 进度上报间隔与速率统计窗口。
const int kProgressIntervalMs = 100;
const int kRateWindowMs = 1500;

// 取消检查粒度：runWithRetry() 把 socket 等待切这么长，保证点击“取消”后
// 最多 kCancelPollMs 就能从 select() 里出来，同时不改变整体超时语义。
const int kCancelPollMs = 200;

// 滑动窗口速率计。
//
// 只保留最近 kRateWindowMs 内的 (时间戳, 累计字节) 采样，用首尾差值算平均
// 速率：既比单次瞬时值平稳，又不会像"总字节 / 总耗时"那样在传输后期对速度
// 变化完全无反应。样本数在 100ms 节流下最多十几个。
class RateMeter {
 public:
  void reset() {
    clock_.invalidate();
    samples_.clear();
  }

  void addSample(qint64 totalBytes) {
    if (!clock_.isValid()) {
      clock_.start();
    }
    const qint64 now = clock_.elapsed();
    samples_.enqueue(qMakePair(now, totalBytes));
    while (samples_.size() > 2 && now - samples_.first().first > kRateWindowMs) {
      samples_.dequeue();
    }
  }

  // 返回 < 0 表示样本不足，还算不出速率。
  qint64 bytesPerSecond() const {
    if (samples_.size() < 2) {
      return -1;
    }
    const qint64 elapsedMs = samples_.last().first - samples_.first().first;
    if (elapsedMs <= 0) {
      return -1;
    }
    const qint64 bytes = samples_.last().second - samples_.first().second;
    return bytes * 1000 / elapsedMs;
  }

 private:
  QElapsedTimer clock_;
  QQueue<QPair<qint64, qint64>> samples_;
};

// libssh2 的全局初始化只需要执行一次。
bool ensureLibssh2Initialized() {
  static const int initResult = libssh2_init(0);
  return initResult == 0;
}

int socketLastError() {
#ifdef WIN32
  return WSAGetLastError();
#else
  return errno;
#endif
}

QString socketErrorString(int error) {
#ifdef WIN32
  return QStringLiteral("socket 错误 %1").arg(error);
#else
  return QString::fromLocal8Bit(std::strerror(error));
#endif
}

}  // namespace

SFTPClient::SFTPClient(const ConnectInfo &info)
    : QThread(), connectInfo(info) {
  qRegisterMetaType<FileInfo_S>("FileInfo_S");
  qRegisterMetaType<QList<FileInfo_S>>("QList<FileInfo_S>");

  QObject::connect(this, &SFTPClient::asyncSftpUpload, this,
                   &SFTPClient::sftpUpload);
  QObject::connect(this, &SFTPClient::asyncSftpDownload, this,
                   &SFTPClient::sftpDownload);
  QObject::connect(this, &SFTPClient::asyncScpUpload, this,
                   &SFTPClient::scpUpload);
  QObject::connect(this, &SFTPClient::asyncScpDownload, this,
                   &SFTPClient::scpDownload);
  QObject::connect(this, &SFTPClient::asyncOpendir, this, &SFTPClient::opendir);
  this->moveToThread(this);
}

SFTPClient::~SFTPClient() { stop(); }

void SFTPClient::run() {
  if (!ensureLibssh2Initialized()) {
    emit errorMsg(QStringLiteral("libssh2 初始化失败"));
    return;
  }

  if (!connectToHost() || stopRequested.load() || !openSession() ||
      stopRequested.load() || !auth() || stopRequested.load() ||
      !initSftpSession() || stopRequested.load()) {
    cleanupSession();
    return;
  }

  socketNotifier =
      new QSocketNotifier(sock.load(), QSocketNotifier::Exception, this);
  QObject::connect(socketNotifier, &QSocketNotifier::activated, this,
                   [this](int) {
                     if (socketNotifier) {
                       socketNotifier->setEnabled(false);
                     }
                     sessionReady.store(false);
                     emit disconnected();
                     // 连接已不可用，结束事件循环让 run() 清理会话。
                     quit();
                   });

  exec();

  if (socketNotifier) {
    socketNotifier->setEnabled(false);
    delete socketNotifier;
    socketNotifier = nullptr;
  }
  sessionReady.store(false);
  cleanupSession();
}

bool SFTPClient::connectToHost() {
  if (stopRequested.load()) {
    return false;
  }
  const QString hostName = connectInfo.hostName.trimmed();
  if (hostName.isEmpty()) {
    emit errorMsg(QStringLiteral("主机地址不能为空"));
    return false;
  }

  const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) {
    emit errorMsg(QStringLiteral("Socket 创建失败: ") +
                  socketErrorString(socketLastError()));
    return false;
  }
  sock.store(fd);

  int enable = 1;
  setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE,
             reinterpret_cast<const char *>(&enable), sizeof(enable));
  setsockopt(fd, IPPROTO_TCP, TCP_NODELAY,
             reinterpret_cast<const char *>(&enable), sizeof(enable));

#ifdef Q_OS_UNIX
  // 连接空闲 10 秒后开始探测，间隔 10 秒，探测 3 次。
  int keepIdle = 10;
  int keepInterval = 10;
  int keepCount = 3;
#ifdef TCP_KEEPIDLE
  setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &keepIdle, sizeof(keepIdle));
#elif defined(TCP_KEEPALIVE)
  setsockopt(fd, IPPROTO_TCP, TCP_KEEPALIVE, &keepIdle, sizeof(keepIdle));
#endif
#ifdef TCP_KEEPINTVL
  setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &keepInterval,
             sizeof(keepInterval));
#endif
#ifdef TCP_KEEPCNT
  setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &keepCount, sizeof(keepCount));
#endif

  unsigned long nonBlocking = 1;
  ioctl(fd, FIONBIO, &nonBlocking);
#else
  u_long nonBlocking = 1;
  ioctlsocket(fd, FIONBIO, &nonBlocking);
#endif

  QHostAddress address;
  if (!address.setAddress(hostName)) {
    const QHostInfo hostInfo = QHostInfo::fromName(hostName);
    for (const QHostAddress &candidate : hostInfo.addresses()) {
      if (candidate.protocol() == QAbstractSocket::IPv4Protocol) {
        address = candidate;
        break;
      }
    }
    if (address.isNull()) {
      emit errorMsg(QStringLiteral("无法解析主机地址 %1（当前仅支持 IPv4）")
                        .arg(hostName));
      return false;
    }
  }
  if (address.protocol() != QAbstractSocket::IPv4Protocol) {
    emit errorMsg(QStringLiteral("暂不支持 IPv6 地址: ") + hostName);
    return false;
  }

  struct sockaddr_in sin;
  std::memset(&sin, 0, sizeof(sin));
  sin.sin_family = AF_INET;
  sin.sin_port = htons(static_cast<quint16>(connectInfo.port));
  sin.sin_addr.s_addr = htonl(address.toIPv4Address());

  const int connectResult =
      ::connect(fd, reinterpret_cast<struct sockaddr *>(&sin), sizeof(sin));
  if (connectResult != 0) {
    const int error = socketLastError();
#ifdef WIN32
    const bool inProgress =
        (error == WSAEINPROGRESS || error == WSAEWOULDBLOCK);
#else
    const bool inProgress =
        (error == EINPROGRESS || error == EWOULDBLOCK);
#endif
    if (!inProgress) {
      emit errorMsg(QStringLiteral("网络连接失败: ") +
                    socketErrorString(error));
      return false;
    }

    fd_set writeSet;
    FD_ZERO(&writeSet);
    FD_SET(fd, &writeSet);
    struct timeval timeout;
    timeout.tv_sec = kConnectTimeoutSeconds;
    timeout.tv_usec = 0;
    const int selected = select(fd + 1, nullptr, &writeSet, nullptr, &timeout);
    if (selected == 0) {
      emit errorMsg(QStringLiteral("网络连接超时!"));
      return false;
    }
    if (selected < 0) {
      emit errorMsg(QStringLiteral("网络连接失败: ") +
                    socketErrorString(socketLastError()));
      return false;
    }

    int socketError = 0;
#ifdef WIN32
    int socketErrorLength = sizeof(socketError);
#else
    socklen_t socketErrorLength = sizeof(socketError);
#endif
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR,
                   reinterpret_cast<char *>(&socketError),
                   &socketErrorLength) != 0 ||
        socketError != 0) {
      emit errorMsg(QStringLiteral("网络连接失败: ") +
                    socketErrorString(socketError != 0 ? socketError
                                                       : socketLastError()));
      return false;
    }
  }

  return true;
}

bool SFTPClient::openSession() {
  session = libssh2_session_init();
  if (!session) {
    emit errorMsg(QStringLiteral("创建 SSH 会话失败"));
    return false;
  }
  libssh2_session_set_blocking(session, 0);
  libssh2_session_set_timeout(session, 30000);

  const int rc = runWithRetry(
      [this]() { return libssh2_session_handshake(session, sock.load()); });
  if (rc != 0) {
    emit errorMsg(QStringLiteral("SSH 握手失败: ") + lastErrorString());
    return false;
  }
  return true;
}

bool SFTPClient::auth() {
  const QByteArray username = connectInfo.username.toUtf8();
  const AuthType authType = static_cast<AuthType>(connectInfo.authType);
  int rc = 0;

  if (authType == AuthType::Password) {
    const QByteArray password = connectInfo.password.toUtf8();
    rc = runWithRetry([this, &username, &password]() {
      return libssh2_userauth_password(session, username.constData(),
                                       password.constData());
    });
  } else if (authType == AuthType::PublicKey) {
    const QByteArray publicKey = connectInfo.publicKeyPath.toUtf8();
    const QByteArray privateKey = connectInfo.privateKeyPath.toUtf8();
    const QByteArray passPhrase = connectInfo.passPhrase.toUtf8();
    rc = runWithRetry([this, &username, &publicKey, &privateKey, &passPhrase]() {
      return libssh2_userauth_publickey_fromfile(
          session, username.constData(), publicKey.constData(),
          privateKey.constData(), passPhrase.constData());
    });
  } else {
    emit errorMsg(QStringLiteral("未知的认证类型: %1")
                      .arg(connectInfo.authType));
    return false;
  }

  if (rc != 0) {
    const QString detail = lastErrorString();
    emit errorMsg(detail.isEmpty()
                      ? QStringLiteral("认证失败（错误码 %1）").arg(rc)
                      : QStringLiteral("认证失败: %1（错误码 %2）")
                            .arg(detail)
                            .arg(rc));
    return false;
  }
  emit authSuccess();
  return true;
}

bool SFTPClient::initSftpSession() {
  runWithRetry([this]() {
    sftp_session = libssh2_sftp_init(session);
    if (sftp_session) {
      return 0;
    }
    const int error = libssh2_session_last_errno(session);
    return error == 0 ? -1 : error;
  });

  if (!sftp_session) {
    emit errorMsg(QStringLiteral("初始化 SFTP 会话失败: ") + lastErrorString());
    return false;
  }

  sessionReady.store(true);
  emit initSftpSessionSuccess();
  return true;
}

int SFTPClient::waitSocket(int timeoutMs) const {
  const int fd = sock.load();
  if (fd < 0 || !session) {
    return -1;
  }

  fd_set fdSet;
  FD_ZERO(&fdSet);
  FD_SET(fd, &fdSet);

  struct timeval timeout;
  timeout.tv_sec = timeoutMs / 1000;
  timeout.tv_usec = (timeoutMs % 1000) * 1000;

  const int direction = libssh2_session_block_directions(session);
  fd_set *readSet = (direction & LIBSSH2_SESSION_BLOCK_INBOUND) ? &fdSet : nullptr;
  fd_set *writeSet =
      (direction & LIBSSH2_SESSION_BLOCK_OUTBOUND) ? &fdSet : nullptr;
  if (!readSet && !writeSet) {
    // 方向未知时同时等待读/写，避免无谓地睡满整个超时时间。
    readSet = &fdSet;
    writeSet = &fdSet;
  }
  return select(fd + 1, readSet, writeSet, nullptr, &timeout);
}

int SFTPClient::runWithRetry(const std::function<int()> &operation) {
  int rc = 0;
  int timeouts = 0;
  qint64 idleMs = 0;
  while ((rc = operation()) == LIBSSH2_ERROR_EAGAIN) {
    if (stopRequested.load() || transferCancelRequested.load()) {
      return rc;
    }
    // 分段等待 socket，保证“取消”最多 kCancelPollMs 后就能从 select() 出来；
    // 累计等待满 kIoTimeoutMs 才计一次超时，整体超时语义与分块前一致。
    QElapsedTimer slice;
    slice.start();
    const int waitResult = waitSocket(kCancelPollMs);
    if (waitResult > 0) {
      timeouts = 0;
      idleMs = 0;
    } else if (waitResult == 0) {
      idleMs += slice.elapsed();
      if (idleMs >= kIoTimeoutMs) {
        idleMs = 0;
        if (++timeouts >= kMaxTimeouts) {
          qWarning() << "SFTPClient: 网络操作超时";
          return -1;
        }
      }
    } else {
#ifdef WIN32
      if (socketLastError() == WSAEINTR) {
        continue;
      }
#else
      if (errno == EINTR) {
        continue;
      }
#endif
      return -1;
    }
  }
  return rc;
}

bool SFTPClient::isReady() const {
  return isRunning() && sessionReady.load();
}

bool SFTPClient::runBlocking(const std::function<bool()> &operation) {
  if (QThread::currentThread() == this) {
    return operation();
  }
  if (!isRunning() || !sessionReady.load()) {
    return false;
  }

  bool result = false;
  const bool invoked =
      QMetaObject::invokeMethod(this, [&operation]() { return operation(); },
                                Qt::BlockingQueuedConnection, &result);
  return invoked && result;
}

void SFTPClient::cancelTransfer() { transferCancelRequested.store(true); }

QString SFTPClient::transferCancelledMessage() {
  return QStringLiteral("传输已取消");
}

QString SFTPClient::lastErrorString() const {
  if (!session) {
    return QString();
  }
  char *message = nullptr;
  int messageLength = 0;
  libssh2_session_last_error(session, &message, &messageLength, 0);
  if (!message || messageLength <= 0) {
    return QString();
  }
  return QString::fromUtf8(message, messageLength);
}

void SFTPClient::opendir(const QString &sftpPath) {
  const QString dirPath = normalizeRemotePath(sftpPath);
  if (!sessionReady.load()) {
    emit directoryLoadFailed(dirPath, QStringLiteral("SFTP 会话未就绪"));
    return;
  }

  QByteArray pathBytes = dirPath.toUtf8();
  LIBSSH2_SFTP_HANDLE *handle = nullptr;
  runWithRetry([this, &handle, &pathBytes]() {
    handle = libssh2_sftp_opendir(sftp_session, pathBytes.constData());
    if (handle) {
      return 0;
    }
    const int error = libssh2_session_last_errno(session);
    return error == 0 ? -1 : error;
  });

  if (!handle) {
    emit directoryLoadFailed(
        dirPath, QStringLiteral("无法打开目录 %1: %2")
                     .arg(dirPath, lastErrorString()));
    return;
  }

  QList<FileInfo_S> entries;
  entries.reserve(256);
  bool succeeded = true;
  QString failure;

  while (!stopRequested.load()) {
    char fileName[1024] = {0};
    char longEntry[1024] = {0};
    LIBSSH2_SFTP_ATTRIBUTES attrs;
    std::memset(&attrs, 0, sizeof(attrs));

    const int rc = runWithRetry([this, handle, &fileName, &longEntry, &attrs]() {
      return libssh2_sftp_readdir_ex(handle, fileName, sizeof(fileName),
                                     longEntry, sizeof(longEntry), &attrs);
    });
    if (rc == 0) {
      break;
    }
    if (rc < 0) {
      succeeded = false;
      failure = lastErrorString();
      break;
    }

    const QString name = QString::fromUtf8(fileName);
    if (name.isEmpty() || name == QLatin1String(".") ||
        name == QLatin1String("..")) {
      continue;
    }

    const qint64 size =
        (attrs.flags & LIBSSH2_SFTP_ATTR_SIZE)
            ? static_cast<qint64>(attrs.filesize)
            : 0;
    const qint64 mtime =
        (attrs.flags & LIBSSH2_SFTP_ATTR_ACMODTIME)
            ? static_cast<qint64>(attrs.mtime)
            : 0;
    const unsigned long mode = (attrs.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS)
                                   ? attrs.permissions
                                   : 0;
    unsigned long uid = 0;
    unsigned long gid = 0;
    if (attrs.flags & LIBSSH2_SFTP_ATTR_UIDGID) {
      uid = attrs.uid;
      gid = attrs.gid;
    }

    FileInfo_S info =
        makeFileInfo(dirPath, name, size, mtime, mode, uid, gid,
                     QString::fromUtf8(longEntry));

    // 符号链接保留自身类型，只额外记录目标类型：
    // 这样既能显示目录图标，又不会在删除时误删链接指向的目录。
    if (info.fileType == RemoteFileSymlink) {
      LIBSSH2_SFTP_ATTRIBUTES targetAttrs;
      std::memset(&targetAttrs, 0, sizeof(targetAttrs));
      if (getFileStat(info.filePath, &targetAttrs) &&
          (targetAttrs.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS)) {
        info.targetFileType = fileTypeFromMode(targetAttrs.permissions);
      }
    }

    entries.append(info);
  }

  runWithRetry([this, handle]() { return libssh2_sftp_close(handle); });

  if (stopRequested.load()) {
    return;
  }
  if (!succeeded) {
    emit directoryLoadFailed(
        dirPath, QStringLiteral("读取目录 %1 失败: %2").arg(dirPath, failure));
    return;
  }
  emit directoryLoaded(dirPath, entries);
}

bool SFTPClient::getFileStat(const QString &filePath,
                             LIBSSH2_SFTP_ATTRIBUTES *attrs) {
  if (!attrs || !sessionReady.load()) {
    return false;
  }
  QByteArray pathBytes = filePath.toUtf8();
  return runWithRetry([this, &pathBytes, attrs]() {
           return libssh2_sftp_stat(sftp_session, pathBytes.constData(), attrs);
         }) == 0;
}

bool SFTPClient::mkdir(const QString &path) {
  const QString dirPath = normalizeRemotePath(path);
  if (!isRunning() || !sessionReady.load()) {
    emit errorMsg(QStringLiteral("SFTP 会话未就绪"));
    return false;
  }
  const bool succeeded = runBlocking([this, dirPath]() {
    if (!sessionReady.load()) {
      return false;
    }
    QByteArray pathBytes = dirPath.toUtf8();
    return runWithRetry([this, &pathBytes]() {
             return libssh2_sftp_mkdir(
                 sftp_session, pathBytes.constData(),
                 LIBSSH2_SFTP_S_IRWXU | LIBSSH2_SFTP_S_IRGRP |
                     LIBSSH2_SFTP_S_IXGRP | LIBSSH2_SFTP_S_IROTH |
                     LIBSSH2_SFTP_S_IXOTH);
           }) == 0;
  });

  if (!succeeded) {
    emit errorMsg(QStringLiteral("创建文件夹失败: ") + dirPath);
  } else {
    emit successMsg(QStringLiteral("文件夹创建成功"));
  }
  return succeeded;
}

bool SFTPClient::removeFile(const QString &path) {
  const QString filePath = normalizeRemotePath(path);
  return runBlocking([this, filePath]() {
    if (!sessionReady.load()) {
      return false;
    }
    QByteArray pathBytes = filePath.toUtf8();
    return runWithRetry([this, &pathBytes]() {
             return libssh2_sftp_unlink(sftp_session, pathBytes.constData());
           }) == 0;
  });
}

bool SFTPClient::rmdir(const QString &path, bool reportError) {
  const QString dirPath = normalizeRemotePath(path);
  if (!isRunning() || !sessionReady.load()) {
    if (reportError) {
      emit errorMsg(QStringLiteral("SFTP 会话未就绪"));
    }
    return false;
  }
  const bool succeeded = runBlocking([this, dirPath]() {
    return sessionReady.load() && removeDirectoryRecursive(dirPath);
  });

  if (!succeeded && reportError) {
    emit errorMsg(QStringLiteral("删除失败: ") + dirPath);
  }
  return succeeded;
}

bool SFTPClient::removeDirectoryRecursive(const QString &path) {
  if (!sessionReady.load() || stopRequested.load()) {
    return false;
  }

  QByteArray pathBytes = path.toUtf8();
  LIBSSH2_SFTP_HANDLE *handle = nullptr;
  runWithRetry([this, &handle, &pathBytes]() {
    handle = libssh2_sftp_opendir(sftp_session, pathBytes.constData());
    if (handle) {
      return 0;
    }
    const int error = libssh2_session_last_errno(session);
    return error == 0 ? -1 : error;
  });
  if (!handle) {
    return false;
  }

  bool succeeded = true;
  while (!stopRequested.load()) {
    char fileName[1024] = {0};
    LIBSSH2_SFTP_ATTRIBUTES attrs;
    std::memset(&attrs, 0, sizeof(attrs));

    const int rc = runWithRetry([this, handle, &fileName, &attrs]() {
      return libssh2_sftp_readdir(handle, fileName, sizeof(fileName), &attrs);
    });
    if (rc == 0) {
      break;
    }
    if (rc < 0) {
      succeeded = false;
      break;
    }

    const QString name = QString::fromUtf8(fileName);
    if (name == QLatin1String(".") || name == QLatin1String("..")) {
      continue;
    }

    const QString childPath = joinRemotePath(path, name);
    if (LIBSSH2_SFTP_S_ISDIR(attrs.permissions) &&
        !LIBSSH2_SFTP_S_ISLNK(attrs.permissions)) {
      if (!removeDirectoryRecursive(childPath)) {
        succeeded = false;
        break;
      }
    } else if (!removeFile(childPath)) {
      succeeded = false;
      break;
    }
  }

  runWithRetry([this, handle]() { return libssh2_sftp_close(handle); });

  if (!succeeded || stopRequested.load()) {
    return false;
  }

  return runWithRetry([this, &pathBytes]() {
           return libssh2_sftp_rmdir(sftp_session, pathBytes.constData());
         }) == 0;
}

bool SFTPClient::rename(const QString &sourceName, const QString &targetName) {
  const QString sourcePath = normalizeRemotePath(sourceName);
  const QString targetPath = normalizeRemotePath(targetName);
  if (!isRunning() || !sessionReady.load()) {
    emit errorMsg(QStringLiteral("SFTP 会话未就绪"));
    return false;
  }
  const bool succeeded = runBlocking([this, sourcePath, targetPath]() {
    if (!sessionReady.load()) {
      return false;
    }
    QByteArray sourceBytes = sourcePath.toUtf8();
    QByteArray targetBytes = targetPath.toUtf8();
    return runWithRetry([this, &sourceBytes, &targetBytes]() {
             return libssh2_sftp_rename(sftp_session, sourceBytes.constData(),
                                        targetBytes.constData());
           }) == 0;
  });

  if (!succeeded) {
    emit errorMsg(QStringLiteral("重命名失败: ") + sourcePath);
  }
  return succeeded;
}

void SFTPClient::sftpUpload(const QString &filePath, const QString &remotePath) {
  transferCancelRequested.store(false);
  if (!sessionReady.load()) {
    emit fileUploadFailed(QStringLiteral("SFTP 会话未就绪"));
    return;
  }

  QFile file(filePath);
  if (!file.open(QIODevice::ReadOnly)) {
    emit fileUploadFailed(QStringLiteral("本地文件打开失败: ") + filePath);
    return;
  }

  const QString targetPath = normalizeRemotePath(remotePath);
  QByteArray targetBytes = targetPath.toUtf8();
  LIBSSH2_SFTP_HANDLE *handle = nullptr;
  runWithRetry([this, &handle, &targetBytes]() {
    handle = libssh2_sftp_open(
        sftp_session, targetBytes.constData(),
        LIBSSH2_FXF_WRITE | LIBSSH2_FXF_CREAT | LIBSSH2_FXF_TRUNC,
        LIBSSH2_SFTP_S_IRUSR | LIBSSH2_SFTP_S_IWUSR |
            LIBSSH2_SFTP_S_IRGRP | LIBSSH2_SFTP_S_IROTH);
    if (handle) {
      return 0;
    }
    const int error = libssh2_session_last_errno(session);
    return error == 0 ? -1 : error;
  });

  if (!handle) {
    file.close();
    emit fileUploadFailed(QStringLiteral("无法创建远端文件 %1: %2")
                              .arg(targetPath, lastErrorString()));
    return;
  }

  const qint64 totalSize = file.size();
  qint64 sentSize = 0;
  bool succeeded = true;
  QString failure;
  QByteArray buffer(kBufferSize, 0);
  QElapsedTimer progressTimer;
  progressTimer.start();
  bool firstProgress = true;
  RateMeter rateMeter;

  while (!stopRequested.load() && !transferCancelRequested.load()) {
    const qint64 readSize = file.read(buffer.data(), buffer.size());
    if (readSize < 0) {
      succeeded = false;
      failure = QStringLiteral("读取本地文件失败");
      break;
    }
    if (readSize == 0) {
      break;
    }

    char *data = buffer.data();
    qint64 remaining = readSize;
    while (remaining > 0) {
      const int rc = runWithRetry([this, handle, data, remaining]() {
        return static_cast<int>(
            libssh2_sftp_write(handle, data, static_cast<size_t>(remaining)));
      });
      if (rc < 0) {
        succeeded = false;
        failure = lastErrorString();
        if (failure.isEmpty()) {
          failure = QStringLiteral("远端写入失败");
        }
        break;
      }
      if (rc == 0) {
        succeeded = false;
        failure = QStringLiteral("远端写入无进展");
        break;
      }
      data += rc;
      remaining -= rc;
      sentSize += rc;

      if (firstProgress || progressTimer.elapsed() >= kProgressIntervalMs) {
        firstProgress = false;
        progressTimer.restart();
        rateMeter.addSample(sentSize);
        emit fileUploadProgress(totalSize, sentSize,
                                rateMeter.bytesPerSecond());
      }
    }
    if (!succeeded) {
      break;
    }
  }

  // exchange 取值并清标志：取消只影响本次传输，不能让后续的 opendir/
  // mkdir 等操作在 runWithRetry 里被立刻打断。
  const bool cancelled = transferCancelRequested.exchange(false);
  if (stopRequested.load()) {
    succeeded = false;
    failure = QStringLiteral("上传已取消");
  } else if (cancelled) {
    succeeded = false;
    failure = transferCancelledMessage();
  } else if (succeeded && totalSize > 0 && sentSize != totalSize) {
    succeeded = false;
    failure = QStringLiteral("上传不完整");
  }

  runWithRetry([this, handle]() { return libssh2_sftp_close(handle); });
  file.close();

  if (!succeeded) {
    // 远端文件已被创建/截断，失败时删除半成品，避免留下损坏文件。
    runWithRetry([this, &targetBytes]() {
      return libssh2_sftp_unlink(sftp_session, targetBytes.constData());
    });
    emit fileUploadFailed(failure.isEmpty() ? QStringLiteral("上传失败")
                                            : failure);
    return;
  }

  rateMeter.addSample(sentSize);
  emit fileUploadProgress(totalSize, sentSize,
                          rateMeter.bytesPerSecond());
  emit fileUploadSuccess();
}

void SFTPClient::sftpDownload(const QString &remotePath,
                             const QString &localPath) {
  transferCancelRequested.store(false);
  if (!sessionReady.load()) {
    emit fileDownloadFailed(QStringLiteral("SFTP 会话未就绪"));
    return;
  }

  const QString sourcePath = normalizeRemotePath(remotePath);
  QByteArray sourceBytes = sourcePath.toUtf8();
  LIBSSH2_SFTP_HANDLE *handle = nullptr;
  runWithRetry([this, &handle, &sourceBytes]() {
    handle = libssh2_sftp_open(sftp_session, sourceBytes.constData(),
                               LIBSSH2_FXF_READ, 0);
    if (handle) {
      return 0;
    }
    const int error = libssh2_session_last_errno(session);
    return error == 0 ? -1 : error;
  });

  if (!handle) {
    emit fileDownloadFailed(QStringLiteral("无法打开远端文件 %1: %2")
                                .arg(sourcePath, lastErrorString()));
    return;
  }

  LIBSSH2_SFTP_ATTRIBUTES attrs;
  std::memset(&attrs, 0, sizeof(attrs));
  const int statRc = runWithRetry([this, handle, &attrs]() {
    return libssh2_sftp_fstat(handle, &attrs);
  });
  if (statRc != 0) {
    runWithRetry([this, handle]() { return libssh2_sftp_close(handle); });
    emit fileDownloadFailed(QStringLiteral("读取远端文件属性失败: ") +
                            lastErrorString());
    return;
  }

  QFile file(localPath);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    runWithRetry([this, handle]() { return libssh2_sftp_close(handle); });
    emit fileDownloadFailed(QStringLiteral("本地文件打开失败: ") + localPath);
    return;
  }

  const qint64 totalSize = (attrs.flags & LIBSSH2_SFTP_ATTR_SIZE)
                               ? static_cast<qint64>(attrs.filesize)
                               : 0;
  qint64 receivedSize = 0;
  bool succeeded = true;
  QString failure;
  QByteArray buffer(kBufferSize, 0);
  QElapsedTimer progressTimer;
  progressTimer.start();
  bool firstProgress = true;
  RateMeter rateMeter;

  while (!stopRequested.load() && !transferCancelRequested.load()) {
    const int rc = runWithRetry([this, handle, &buffer]() {
      return static_cast<int>(libssh2_sftp_read(
          handle, buffer.data(), static_cast<size_t>(buffer.size())));
    });
    if (rc < 0) {
      succeeded = false;
      failure = lastErrorString();
      if (failure.isEmpty()) {
        failure = QStringLiteral("远端读取失败");
      }
      break;
    }
    if (rc == 0) {
      break;
    }

    if (file.write(buffer.constData(), rc) != rc) {
      succeeded = false;
      failure = QStringLiteral("写入本地文件失败");
      break;
    }
    receivedSize += rc;

    if (firstProgress || progressTimer.elapsed() >= kProgressIntervalMs) {
      firstProgress = false;
      progressTimer.restart();
      rateMeter.addSample(receivedSize);
      emit fileDownloadProgress(totalSize, receivedSize,
                                rateMeter.bytesPerSecond());
    }
  }

  file.close();
  runWithRetry([this, handle]() { return libssh2_sftp_close(handle); });

  // exchange 取值并清标志：取消只影响本次传输，不能让后续的 opendir/
  // mkdir 等操作在 runWithRetry 里被立刻打断。
  const bool cancelled = transferCancelRequested.exchange(false);
  if (stopRequested.load()) {
    succeeded = false;
    failure = QStringLiteral("下载已取消");
  } else if (cancelled) {
    succeeded = false;
    failure = transferCancelledMessage();
  } else if (succeeded && totalSize > 0 && receivedSize != totalSize) {
    succeeded = false;
    failure = QStringLiteral("下载不完整");
  }

  if (!succeeded) {
    QFile::remove(localPath);
    emit fileDownloadFailed(failure.isEmpty() ? QStringLiteral("下载失败")
                                              : failure);
    return;
  }

  rateMeter.addSample(receivedSize);
  emit fileDownloadProgress(totalSize, receivedSize,
                            rateMeter.bytesPerSecond());
  emit fileDownloadSuccess();
}

void SFTPClient::scpUpload(const QString &filePath,
                           const QString &remotePath) {
  transferCancelRequested.store(false);
  if (!sessionReady.load()) {
    emit fileUploadFailed(QStringLiteral("SFTP 会话未就绪"));
    return;
  }

  QFile file(filePath);
  if (!file.open(QIODevice::ReadOnly)) {
    emit fileUploadFailed(QStringLiteral("本地文件打开失败: ") + filePath);
    return;
  }

  const QFileInfo localInfo(filePath);
  const qint64 totalSize = file.size();
  const QString targetPath = normalizeRemotePath(remotePath);
  QByteArray targetBytes = targetPath.toUtf8();
  const int mode = localInfo.isExecutable() ? 0755 : 0644;
  qint64 mtime = 0;
  if (localInfo.lastModified().isValid()) {
    mtime = localInfo.lastModified().toSecsSinceEpoch();
  }
  qint64 atime = mtime;
  if (localInfo.lastRead().isValid()) {
    atime = localInfo.lastRead().toSecsSinceEpoch();
  }

  LIBSSH2_CHANNEL *channel = nullptr;
  runWithRetry([this, &channel, &targetBytes, mode, totalSize, mtime, atime]() {
    channel = libssh2_scp_send64(
        session, targetBytes.constData(), mode,
        static_cast<libssh2_int64_t>(totalSize),
        static_cast<time_t>(mtime), static_cast<time_t>(atime));
    if (channel) {
      return 0;
    }
    const int error = libssh2_session_last_errno(session);
    return error == 0 ? -1 : error;
  });

  if (!channel) {
    file.close();
    const QString detail = lastErrorString();
    emit fileUploadFailed(detail.isEmpty()
                              ? QStringLiteral("SCP 上传失败")
                              : QStringLiteral("SCP 上传失败: ") + detail);
    return;
  }

  QByteArray buffer(kBufferSize, 0);
  qint64 sentSize = 0;
  bool succeeded = true;
  QString failure;
  QElapsedTimer progressTimer;
  progressTimer.start();
  bool firstProgress = true;
  RateMeter rateMeter;

  while (!stopRequested.load() && !transferCancelRequested.load()) {
    const qint64 readSize = file.read(buffer.data(), buffer.size());
    if (readSize < 0) {
      succeeded = false;
      failure = QStringLiteral("读取本地文件失败");
      break;
    }
    if (readSize == 0) {
      break;
    }

    char *data = buffer.data();
    qint64 remaining = readSize;
    while (remaining > 0) {
      const int rc = runWithRetry([channel, data, remaining]() {
        return static_cast<int>(
            libssh2_channel_write(channel, data, static_cast<size_t>(remaining)));
      });
      if (rc < 0) {
        succeeded = false;
        failure = lastErrorString();
        if (failure.isEmpty()) {
          failure = QStringLiteral("SCP 写入失败");
        }
        break;
      }
      if (rc == 0) {
        succeeded = false;
        failure = QStringLiteral("SCP 写入无进展");
        break;
      }
      data += rc;
      remaining -= rc;
      sentSize += rc;
      if (firstProgress || progressTimer.elapsed() >= kProgressIntervalMs) {
        firstProgress = false;
        progressTimer.restart();
        rateMeter.addSample(sentSize);
        emit fileUploadProgress(totalSize, sentSize,
                                rateMeter.bytesPerSecond());
      }
    }
    if (!succeeded) {
      break;
    }
  }

  // exchange 取值并清标志：取消只影响本次传输，不能让后续的 opendir/
  // mkdir 等操作在 runWithRetry 里被立刻打断。
  const bool cancelled = transferCancelRequested.exchange(false);
  if (stopRequested.load()) {
    succeeded = false;
    failure = QStringLiteral("上传已取消");
  } else if (cancelled) {
    succeeded = false;
    failure = transferCancelledMessage();
  } else if (succeeded && totalSize > 0 && sentSize != totalSize) {
    succeeded = false;
    failure = QStringLiteral("SCP 上传不完整");
  }

  closeScpChannel(channel, succeeded);
  file.close();

  if (!succeeded) {
    // 远端可能已经创建了半成品文件，尽量通过 SFTP 删除。
    runWithRetry([this, &targetBytes]() {
      return libssh2_sftp_unlink(sftp_session, targetBytes.constData());
    });
    emit fileUploadFailed(failure.isEmpty() ? QStringLiteral("SCP 上传失败")
                                            : failure);
    return;
  }

  rateMeter.addSample(sentSize);
  emit fileUploadProgress(totalSize, sentSize,
                          rateMeter.bytesPerSecond());
  emit fileUploadSuccess();
}

void SFTPClient::scpDownload(const QString &remotePath,
                             const QString &localPath) {
  transferCancelRequested.store(false);
  if (!sessionReady.load()) {
    emit fileDownloadFailed(QStringLiteral("SFTP 会话未就绪"));
    return;
  }

  const QString sourcePath = normalizeRemotePath(remotePath);
  QByteArray sourceBytes = sourcePath.toUtf8();
  libssh2_struct_stat remoteStat;
  std::memset(&remoteStat, 0, sizeof(remoteStat));

  LIBSSH2_CHANNEL *channel = nullptr;
  runWithRetry([this, &channel, &sourceBytes, &remoteStat]() {
    channel = libssh2_scp_recv2(session, sourceBytes.constData(), &remoteStat);
    if (channel) {
      return 0;
    }
    const int error = libssh2_session_last_errno(session);
    return error == 0 ? -1 : error;
  });

  if (!channel) {
    const QString detail = lastErrorString();
    emit fileDownloadFailed(detail.isEmpty()
                                ? QStringLiteral("SCP 下载失败")
                                : QStringLiteral("SCP 下载失败: ") + detail);
    return;
  }

  const qint64 totalSize =
      remoteStat.st_size > 0 ? static_cast<qint64>(remoteStat.st_size) : 0;

  QFile file(localPath);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    closeScpChannel(channel, false);
    emit fileDownloadFailed(QStringLiteral("本地文件打开失败: ") + localPath);
    return;
  }

  QByteArray buffer(kBufferSize, 0);
  qint64 receivedSize = 0;
  bool succeeded = true;
  QString failure;
  QElapsedTimer progressTimer;
  progressTimer.start();
  bool firstProgress = true;
  RateMeter rateMeter;

  while (!stopRequested.load() && !transferCancelRequested.load()) {
    const int rc = runWithRetry([channel, &buffer]() {
      return static_cast<int>(libssh2_channel_read(
          channel, buffer.data(), static_cast<size_t>(buffer.size())));
    });
    if (rc < 0) {
      succeeded = false;
      failure = lastErrorString();
      if (failure.isEmpty()) {
        failure = QStringLiteral("SCP 读取失败");
      }
      break;
    }
    if (rc == 0) {
      break;
    }

    if (file.write(buffer.constData(), rc) != rc) {
      succeeded = false;
      failure = QStringLiteral("写入本地文件失败");
      break;
    }
    receivedSize += rc;
    if (firstProgress || progressTimer.elapsed() >= kProgressIntervalMs) {
      firstProgress = false;
      progressTimer.restart();
      rateMeter.addSample(receivedSize);
      emit fileDownloadProgress(totalSize, receivedSize,
                                rateMeter.bytesPerSecond());
    }
  }

  file.close();
  closeScpChannel(channel, false);

  // exchange 取值并清标志：取消只影响本次传输，不能让后续的 opendir/
  // mkdir 等操作在 runWithRetry 里被立刻打断。
  const bool cancelled = transferCancelRequested.exchange(false);
  if (stopRequested.load()) {
    succeeded = false;
    failure = QStringLiteral("下载已取消");
  } else if (cancelled) {
    succeeded = false;
    failure = transferCancelledMessage();
  } else if (succeeded && totalSize > 0 && receivedSize != totalSize) {
    succeeded = false;
    failure = QStringLiteral("SCP 下载不完整");
  }

  if (!succeeded) {
    QFile::remove(localPath);
    emit fileDownloadFailed(failure.isEmpty() ? QStringLiteral("SCP 下载失败")
                                              : failure);
    return;
  }

  rateMeter.addSample(receivedSize);
  emit fileDownloadProgress(totalSize, receivedSize,
                            rateMeter.bytesPerSecond());
  emit fileDownloadSuccess();
}

void SFTPClient::closeScpChannel(LIBSSH2_CHANNEL *channel, bool graceful) {
  if (!channel) {
    return;
  }
  if (graceful) {
    runWithRetry([channel]() { return libssh2_channel_send_eof(channel); });
    runWithRetry([channel]() { return libssh2_channel_wait_eof(channel); });
    runWithRetry([channel]() { return libssh2_channel_wait_closed(channel); });
  }

  // channel_free 在非阻塞模式下也可能返回 EAGAIN，需要继续等待。
  int rc = libssh2_channel_free(channel);
  while (rc == LIBSSH2_ERROR_EAGAIN && !stopRequested.load() &&
         !transferCancelRequested.load()) {
    if (waitSocket(kIoTimeoutMs) <= 0) {
      break;
    }
    rc = libssh2_channel_free(channel);
  }
}

void SFTPClient::cleanupSession() {
  sessionReady.store(false);

  if (sftp_session) {
    libssh2_sftp_shutdown(sftp_session);
    sftp_session = nullptr;
  }
  if (session) {
    libssh2_session_disconnect(session, "Session shutdown");
    libssh2_session_free(session);
    session = nullptr;
  }

  const int fd = sock.exchange(-1);
  if (fd >= 0) {
#ifdef WIN32
    closesocket(fd);
#else
    ::close(fd);
#endif
  }
}

void SFTPClient::stop() {
  if (stopRequested.exchange(true)) {
    if (QThread::currentThread() != this && isRunning()) {
      wait();
    }
    return;
  }

  sessionReady.store(false);

  // 唤醒可能阻塞在 select() 上的工作线程。
  const int fd = sock.load();
  if (fd >= 0) {
#ifdef WIN32
    ::shutdown(fd, SD_BOTH);
#else
    ::shutdown(fd, SHUT_RDWR);
#endif
  }

  if (QThread::currentThread() == this) {
    quit();
    return;
  }

  if (isRunning()) {
    quit();
    // 网络等待都有超时限制，这里等待线程自行收尾，避免析构运行中的 QThread。
    wait();
  } else {
    cleanupSession();
  }
}
