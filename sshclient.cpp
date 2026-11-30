#include "sshclient.h"

#include <QAbstractSocket>
#include <QElapsedTimer>
#include <QHostAddress>
#include <QHostInfo>

#include <cerrno>
#include <thread>

#ifdef Q_OS_UNIX
#include <netinet/tcp.h>
#endif

#define POLL_TIMEOUT 50

namespace {

const int kConnectTimeoutMs = 30000;
const int kHandshakeTimeoutMs = 30000;
const int kAuthTimeoutMs = 60000;
const int kChannelTimeoutMs = 30000;

#ifdef WIN32
const int kConnectionRefused = WSAECONNREFUSED;
const int kConnectionTimedOut = WSAETIMEDOUT;
const int kNetworkUnreachable = WSAENETUNREACH;
const int kHostUnreachable = WSAEHOSTUNREACH;
const int kConnectionReset = WSAECONNRESET;
const int kAccessDenied = WSAEACCES;
const int kConnectInProgress = WSAEINPROGRESS;
const int kWouldBlock = WSAEWOULDBLOCK;
#else
const int kConnectionRefused = ECONNREFUSED;
const int kConnectionTimedOut = ETIMEDOUT;
const int kNetworkUnreachable = ENETUNREACH;
const int kHostUnreachable = EHOSTUNREACH;
const int kConnectionReset = ECONNRESET;
const int kAccessDenied = EACCES;
const int kConnectInProgress = EINPROGRESS;
const int kWouldBlock = EWOULDBLOCK;
#endif

int lastSocketErrorNumber() {
#ifdef WIN32
  return WSAGetLastError();
#else
  return errno;
#endif
}

int waitSocketForSession(int socket_fd, LIBSSH2_SESSION *session,
                         int timeout_ms) {
  struct timeval timeout;
  int rc;
  fd_set fd;
  fd_set *writefd = NULL;
  fd_set *readfd = NULL;
  int dir;

  timeout.tv_sec = timeout_ms / 1000;
  timeout.tv_usec = (timeout_ms % 1000) * 1000;

  FD_ZERO(&fd);
  FD_SET(socket_fd, &fd);

  /* now make sure we wait in the correct direction */
  dir = libssh2_session_block_directions(session);

  if (dir & LIBSSH2_SESSION_BLOCK_INBOUND) {
    readfd = &fd;
  }
  if (dir & LIBSSH2_SESSION_BLOCK_OUTBOUND) {
    writefd = &fd;
  }

  rc = select(socket_fd + 1, readfd, writefd, NULL, &timeout);
  return rc;
}

int waitSocketWritable(int socket_fd, int timeout_ms) {
  struct timeval timeout;
  fd_set fd;

  timeout.tv_sec = timeout_ms / 1000;
  timeout.tv_usec = (timeout_ms % 1000) * 1000;

  FD_ZERO(&fd);
  FD_SET(socket_fd, &fd);
  return select(socket_fd + 1, NULL, &fd, NULL, &timeout);
}

// Wait for the next libssh2 non-blocking step, bounded by an overall budget
// instead of looping forever on a half-dead server.
bool waitForSession(int socket_fd, LIBSSH2_SESSION *session,
                    QElapsedTimer *timer, int budget_ms) {
  while (true) {
    const int remaining = budget_ms - int(timer->elapsed());
    if (remaining <= 0) {
      return false;
    }
    const int rc = waitSocketForSession(socket_fd, session, remaining);
    if (rc > 0) {
      return true;
    }
    if (rc == 0) {
      return false;
    }
#ifdef WIN32
    if (WSAGetLastError() != WSAEINTR) {
      return false;
    }
#else
    if (errno != EINTR) {
      return false;
    }
#endif
  }
}

QString errorNumberText(int error_number) {
#ifdef WIN32
  if (error_number >= 10000) {
    return QStringLiteral("Winsock 错误 %1").arg(error_number);
  }
#endif
  return QString::fromLocal8Bit(strerror(error_number));
}

QString sessionErrorText(LIBSSH2_SESSION *session, int *code_out = nullptr) {
  if (!session) {
    if (code_out) {
      *code_out = 0;
    }
    return QString();
  }
  char *message = nullptr;
  int length = 0;
  const int code = libssh2_session_last_error(session, &message, &length, 0);
  if (code_out) {
    *code_out = code;
  }
  if (!message || length <= 0) {
    return QString();
  }
  return QString::fromUtf8(message, length);
}

QString sessionErrorDetail(LIBSSH2_SESSION *session, int rc) {
  int code = rc;
  const QString text = sessionErrorText(session, &code);
  QString detail = QStringLiteral("libssh2 错误码：%1").arg(code);
  if (!text.isEmpty()) {
    detail += QStringLiteral("\n") + text;
  }
  return detail;
}

void describeSocketError(int error_number, QString *reason, QString *hint) {
  switch (error_number) {
    case kConnectionRefused:
      *reason = QStringLiteral("连接被拒绝");
      *hint = QStringLiteral(
          "目标端口没有 SSH 服务在监听。请确认 sshd 已启动、端口号正确，"
          "并检查服务器防火墙是否放行。");
      break;
    case kConnectionTimedOut:
      *reason = QStringLiteral("连接超时");
      *hint = QStringLiteral(
          "目标主机在限定时间内没有响应。请检查网络连通性、防火墙规则，"
          "或确认端口是否开放。");
      break;
    case kNetworkUnreachable:
      *reason = QStringLiteral("网络不可达");
      *hint = QStringLiteral(
          "本机没有通往目标主机的路由。请检查网络、VPN 或代理设置。");
      break;
    case kHostUnreachable:
      *reason = QStringLiteral("主机不可达");
      *hint = QStringLiteral(
          "目标主机无法访问。请确认地址是否正确、主机是否在线。");
      break;
    case kConnectionReset:
      *reason = QStringLiteral("连接被重置");
      *hint = QStringLiteral(
          "连接被目标主机或中间网络设备中断，请稍后重试。");
      break;
    case kAccessDenied:
      *reason = QStringLiteral("没有权限建立连接");
      *hint = QStringLiteral("本机防火墙或安全策略拒绝了该连接。");
      break;
    default:
      *reason = QStringLiteral("网络连接失败");
      *hint = QStringLiteral(
          "请检查主机地址、端口和网络设置后重试。");
      break;
  }
}

}  // namespace

SSHClient::SSHClient(QString hostName, QString portText, QString username,
                     const QString password)
    : QThread() {
  this->hostName = hostName;
  bool ok = false;
  this->port = portText.toInt(&ok);
  if (!ok) {
    this->port = -1;
  }
  this->username = username;
  this->password = password;
}

SSHClient::SSHClient(QString hostName, QString portText, QString username,
                     QString publicKeyPath, QString privateKeyPath,
                     QString passPhrase)
    : QThread() {
  this->hostName = hostName;
  bool ok = false;
  this->port = portText.toInt(&ok);
  if (!ok) {
    this->port = -1;
  }
  this->username = username;
  this->publicKeyPath = publicKeyPath;
  this->privateKeyPath = privateKeyPath;
  this->passPhrase = passPhrase;
  this->authType = 2;
}

SSHClient::~SSHClient() {
  stop();
  // The run() thread owns the libssh2 objects; wait for it to finish and let
  // it clean up before the QThread base class is destroyed.
  wait();
}

bool SSHClient::ensureLibrary() {
  static QMutex mutex;
  static bool initialized = false;
  static bool initializedOk = false;
  QMutexLocker locker(&mutex);
  if (!initialized) {
    initialized = true;
    initializedOk = libssh2_init(0) == 0;
  }
  if (!initializedOk) {
    reportFailure(QStringLiteral("SSH 组件初始化失败"),
                  QStringLiteral(
                      "请重新启动应用；若问题依旧，请检查 libssh2 是否正确安装。"));
  }
  return initializedOk;
}

void SSHClient::reportFailure(const QString &reason, const QString &hint,
                              const QString &detail) {
  if (stopRequested_) {
    return;
  }
  emit errorMsg(reason, hint, detail);
}

bool SSHClient::connect() {
  if (stopRequested_) {
    return false;
  }

  const QString host = hostName.trimmed();
  if (host.isEmpty()) {
    reportFailure(QStringLiteral("主机地址为空"),
                  QStringLiteral("请在连接配置中填写主机地址。"));
    return false;
  }
  if (port <= 0 || port > 65535) {
    reportFailure(QStringLiteral("端口号无效"),
                  QStringLiteral("端口号必须在 1–65535 之间，SSH 默认端口是 22。"),
                  QStringLiteral("当前端口：%1").arg(port));
    return false;
  }
  if (username.trimmed().isEmpty()) {
    reportFailure(QStringLiteral("用户名为空"),
                  QStringLiteral("请在连接配置中填写登录用户名。"));
    return false;
  }

  QString ipv4Text;
  const QHostAddress address(host);
  if (address.isNull()) {
    QHostInfo info = QHostInfo::fromName(host);
    if (stopRequested_) {
      return false;
    }
    if (info.error() != QHostInfo::NoError) {
      reportFailure(QStringLiteral("无法解析主机名“%1”").arg(host),
                    QStringLiteral(
                        "请检查主机地址拼写和 DNS 设置，或直接使用 IP 地址连接。"),
                    info.errorString());
      return false;
    }
    for (const QHostAddress &candidate : info.addresses()) {
      if (candidate.protocol() == QAbstractSocket::IPv4Protocol) {
        ipv4Text = candidate.toString();
        break;
      }
    }
    if (ipv4Text.isEmpty()) {
      reportFailure(
          QStringLiteral("无法解析主机名“%1”").arg(host),
          QStringLiteral(
              "解析结果中没有可用的 IPv4 地址；当前版本暂不支持 IPv6 连接，"
              "请改用服务器的 IPv4 地址或通过域名连接。"));
      return false;
    }
  } else if (address.protocol() == QAbstractSocket::IPv6Protocol) {
    reportFailure(QStringLiteral("暂不支持 IPv6 地址"),
                  QStringLiteral(
                      "请改用服务器的 IPv4 地址；IPv6 连接将在后续版本支持。"),
                  host);
    return false;
  } else {
    ipv4Text = address.toString();
  }

  hostaddr = inet_addr(ipv4Text.toUtf8().constData());
  if (hostaddr == INADDR_NONE) {
    reportFailure(QStringLiteral("主机地址无效"),
                  QStringLiteral("请检查地址格式，例如 192.168.1.10。"), host);
    return false;
  }

  sock = socket(AF_INET, SOCK_STREAM, 0);
  if (sock < 0) {
    const int error_number = lastSocketErrorNumber();
    reportFailure(QStringLiteral("无法创建网络连接"),
                  QStringLiteral("系统资源不足或网络栈异常，请稍后重试。"),
                  QStringLiteral("%1（errno %2）")
                      .arg(errorNumberText(error_number))
                      .arg(error_number));
    return false;
  }

#ifdef Q_OS_UNIX
  int keepalive = 1;
  // 如该连接在10秒内没有任何数据往来,则进行探测
  int keepidle = 10;
  //  探测尝试的次数.如果第1次探测包就收到响应了,则后2次的不再发.
  int keepcount = 3;
  //  每次间隔时间
  int keepintvl = 10;
  setsockopt(sock, SOL_SOCKET, SO_KEEPALIVE, &keepalive, sizeof(keepalive));
  setsockopt(sock, IPPROTO_TCP, TCP_KEEPIDLE, &keepidle, sizeof(keepidle));
  setsockopt(sock, IPPROTO_TCP, TCP_KEEPCNT, &keepcount, sizeof(keepcount));
  setsockopt(sock, IPPROTO_TCP, TCP_KEEPINTVL, &keepintvl, sizeof(keepintvl));

  unsigned long nonBlocking = 1;
  ioctl(sock, FIONBIO, &nonBlocking);  // 设置为非阻塞模式
#else
  u_long nonBlocking = 1;
  ioctlsocket(sock, FIONBIO, &nonBlocking);  // 设置为非阻塞模式
#endif

  memset(&sin, 0, sizeof(sin));
  sin.sin_family = AF_INET;
  sin.sin_port = htons(port);
  sin.sin_addr.s_addr = hostaddr;

  const int ret =
      ::connect(sock, (struct sockaddr *)&sin, sizeof(struct sockaddr_in));
  if (ret < 0) {
    const int error_number = lastSocketErrorNumber();
    // 非阻塞连接返回“进行中/稍后重试”是正常现象，继续等待可写事件。
    if (error_number != kConnectInProgress && error_number != kWouldBlock) {
      QString reason;
      QString hint;
      describeSocketError(error_number, &reason, &hint);
      reportFailure(reason, hint,
                    QStringLiteral("%1（errno %2）")
                        .arg(errorNumberText(error_number))
                        .arg(error_number));
      return false;
    }
  }

  const int waitResult = waitSocketWritable(sock, kConnectTimeoutMs);
  if (waitResult == 0) {
    reportFailure(
        QStringLiteral("连接超时"),
        QStringLiteral(
            "目标主机在 30 秒内没有响应。请检查网络连通性、防火墙规则，"
            "或确认端口是否开放。"),
        QStringLiteral("连接 %1:%2 超时").arg(host).arg(port));
    return false;
  }
  if (waitResult < 0) {
    const int error_number = lastSocketErrorNumber();
    reportFailure(QStringLiteral("网络连接失败"),
                  QStringLiteral("等待网络连接时发生系统错误，请稍后重试。"),
                  QStringLiteral("%1（errno %2）")
                      .arg(errorNumberText(error_number))
                      .arg(error_number));
    return false;
  }

  int socketError = 0;
#ifdef WIN32
  int length = sizeof(socketError);
  if (getsockopt(sock, SOL_SOCKET, SO_ERROR, (char *)&socketError, &length) !=
      0) {
    socketError = lastSocketErrorNumber();
  }
#else
  socklen_t length = sizeof(socketError);
  if (getsockopt(sock, SOL_SOCKET, SO_ERROR, &socketError, &length) != 0) {
    socketError = lastSocketErrorNumber();
  }
#endif
  if (socketError != 0) {
    QString reason;
    QString hint;
    describeSocketError(socketError, &reason, &hint);
    reportFailure(reason, hint,
                  QStringLiteral("%1（errno %2）")
                      .arg(errorNumberText(socketError))
                      .arg(socketError));
    return false;
  }

  qDebug() << "网络连接成功";
  return true;
}

bool SSHClient::openSession() {
  if (stopRequested_) {
    return false;
  }
  qDebug() << "打开会话";
  session = libssh2_session_init();
  if (!session) {
    reportFailure(QStringLiteral("无法创建 SSH 会话"),
                  QStringLiteral("SSH 组件初始化失败，请重启应用后重试。"));
    return false;
  }
  libssh2_session_set_blocking(session, 0);

  QElapsedTimer timer;
  timer.start();
  int rc = 0;
  while ((rc = libssh2_session_handshake(session, sock)) ==
         LIBSSH2_ERROR_EAGAIN) {
    if (!waitForSession(sock, session, &timer, kHandshakeTimeoutMs)) {
      rc = LIBSSH2_ERROR_TIMEOUT;
      break;
    }
  }
  if (rc != 0) {
    const QString sessionText = sessionErrorText(session, nullptr);
    const bool bannerProblem =
        sessionText.contains(QStringLiteral("banner"), Qt::CaseInsensitive);
    QString reason;
    QString hint;
    if (rc == LIBSSH2_ERROR_TIMEOUT ||
        rc == LIBSSH2_ERROR_SOCKET_TIMEOUT) {
      reason = QStringLiteral("SSH 握手超时");
      hint = QStringLiteral(
          "服务器没有在限定时间内完成 SSH 协议握手，请检查网络状况和服务器负载。");
    } else if (rc == LIBSSH2_ERROR_KEX_FAILURE ||
               rc == LIBSSH2_ERROR_KEY_EXCHANGE_FAILURE ||
               rc == LIBSSH2_ERROR_ALGO_UNSUPPORTED) {
      reason = QStringLiteral("SSH 加密算法不兼容");
      hint = QStringLiteral(
          "客户端与服务器没有共同支持的密钥交换或加密算法，"
          "请升级客户端/服务器，或调整服务器 sshd 的算法配置。");
    } else if (rc == LIBSSH2_ERROR_BANNER_RECV ||
               rc == LIBSSH2_ERROR_BANNER_SEND || bannerProblem ||
               rc == LIBSSH2_ERROR_PROTO) {
      reason = QStringLiteral("目标端口不是 SSH 服务");
      hint = QStringLiteral(
          "服务器返回了无法识别的数据。请确认端口号（默认 22）指向的是 SSH 服务，"
          "而不是 HTTP、VNC 等其他服务。");
    } else if (rc == LIBSSH2_ERROR_SOCKET_DISCONNECT ||
               rc == LIBSSH2_ERROR_SOCKET_RECV) {
      reason = QStringLiteral("服务器中断了连接");
      hint = QStringLiteral(
          "连接在握手阶段被关闭，服务器可能限制了来源 IP 或并发连接数。");
    } else {
      reason = QStringLiteral("SSH 协议握手失败");
      hint = QStringLiteral(
          "请确认目标端口运行的是 SSH 服务，并检查服务器与客户端的加密算法配置。");
    }
    reportFailure(reason, hint, sessionErrorDetail(session, rc));
    return false;
  }

  LIBSSH2_KNOWNHOSTS *nh = libssh2_knownhost_init(session);
  if (!nh) {
    reportFailure(QStringLiteral("无法初始化主机指纹校验"),
                  QStringLiteral("客户端内部错误，请重启应用后重试。"));
    return false;
  }
  libssh2_knownhost_free(nh);
  return true;
}

bool SSHClient::userauth() {
  if (stopRequested_) {
    return false;
  }
  qDebug() << "开始认证";
  const QByteArray user = username.toUtf8();
  const bool passwordAuth = (authType == 1);
  int rc = 0;
  QElapsedTimer timer;
  timer.start();

  if (passwordAuth) {
    const QByteArray pass = password.toUtf8();
    while ((rc = libssh2_userauth_password(session, user.constData(),
                                           pass.constData())) ==
           LIBSSH2_ERROR_EAGAIN) {
      if (!waitForSession(sock, session, &timer, kAuthTimeoutMs)) {
        rc = LIBSSH2_ERROR_TIMEOUT;
        break;
      }
    }
  } else if (authType == 2) {
    const QByteArray publicKey = publicKeyPath.toUtf8();
    const QByteArray privateKey = privateKeyPath.toUtf8();
    const QByteArray passPhraseBytes = passPhrase.toUtf8();
    while ((rc = libssh2_userauth_publickey_fromfile(
                session, user.constData(), publicKey.constData(),
                privateKey.constData(), passPhraseBytes.constData())) ==
           LIBSSH2_ERROR_EAGAIN) {
      if (!waitForSession(sock, session, &timer, kAuthTimeoutMs)) {
        rc = LIBSSH2_ERROR_TIMEOUT;
        break;
      }
    }
  } else {
    reportFailure(QStringLiteral("未知的认证方式"),
                  QStringLiteral("请在连接配置中选择密码认证或公钥认证。"));
    return false;
  }

  if (rc == 0) {
    emit authSuccess();
    qDebug() << "认证成功";
    return true;
  }

  QString reason;
  QString hint;
  if (rc == LIBSSH2_ERROR_TIMEOUT || rc == LIBSSH2_ERROR_SOCKET_TIMEOUT) {
    reason = QStringLiteral("身份认证超时");
    hint = QStringLiteral(
        "服务器没有及时响应认证请求，请检查网络状况后重试。");
  } else if (passwordAuth) {
    switch (rc) {
      case LIBSSH2_ERROR_AUTHENTICATION_FAILED:
        reason = QStringLiteral("用户名或密码错误");
        hint = QStringLiteral(
            "请核对用户名和密码；若服务器只允许公钥登录，"
            "请改用密钥认证。");
        break;
      case LIBSSH2_ERROR_PASSWORD_EXPIRED:
        reason = QStringLiteral("密码已过期");
        hint = QStringLiteral("请先在服务器上更新密码后再连接。");
        break;
      case LIBSSH2_ERROR_METHOD_NOT_SUPPORTED:
      case LIBSSH2_ERROR_METHOD_NONE:
        reason = QStringLiteral("服务器不接受密码认证");
        hint = QStringLiteral(
            "该账号可能只允许公钥登录，请在连接配置中改用密钥认证。");
        break;
      case LIBSSH2_ERROR_SOCKET_DISCONNECT:
        reason = QStringLiteral("服务器中断了连接");
        hint = QStringLiteral(
            "认证过程中连接被关闭，服务器可能限制了登录尝试次数或来源 IP。");
        break;
      default:
        reason = QStringLiteral("身份认证失败");
        hint = QStringLiteral(
            "请检查用户名、密码以及服务器的认证配置。");
        break;
    }
  } else {
    switch (rc) {
      case LIBSSH2_ERROR_AUTHENTICATION_FAILED:
      case LIBSSH2_ERROR_PUBLICKEY_UNVERIFIED:
        reason = QStringLiteral("公钥认证失败");
        hint = QStringLiteral(
            "请确认公钥已添加到服务器 ~/.ssh/authorized_keys，"
            "且使用的私钥与公钥匹配。");
        break;
      case LIBSSH2_ERROR_FILE:
      case LIBSSH2_ERROR_KEYFILE_AUTH_FAILED:
        reason = QStringLiteral("密钥文件无法使用");
        hint = QStringLiteral(
            "请检查公钥/私钥路径、文件权限，以及私钥口令是否正确。");
        break;
      case LIBSSH2_ERROR_PUBLICKEY_PROTOCOL:
        reason = QStringLiteral("密钥格式不受支持");
        hint = QStringLiteral(
            "请使用 OpenSSH 格式的密钥，或先将私钥转换为 PEM 格式。");
        break;
      case LIBSSH2_ERROR_METHOD_NOT_SUPPORTED:
      case LIBSSH2_ERROR_METHOD_NONE:
        reason = QStringLiteral("服务器不接受公钥认证");
        hint = QStringLiteral(
            "请确认服务器 sshd 已启用 PublicKeyAuthentication。");
        break;
      case LIBSSH2_ERROR_SOCKET_DISCONNECT:
        reason = QStringLiteral("服务器中断了连接");
        hint = QStringLiteral(
            "认证过程中连接被关闭，服务器可能限制了登录尝试次数或来源 IP。");
        break;
      default:
        reason = QStringLiteral("公钥认证失败");
        hint = QStringLiteral(
            "请检查密钥配置，并查看服务器 sshd 的认证日志。");
        break;
    }
  }
  reportFailure(reason, hint, sessionErrorDetail(session, rc));
  return false;
}

void SSHClient::setTerminalType(const QString &termType) {
  const QString trimmed = termType.trimmed();
  QMutexLocker locker(&ioMutex_);
  terminalType_ =
      trimmed.isEmpty() ? QStringLiteral("xterm-256color") : trimmed;
}

bool SSHClient::open_channel() {
  if (stopRequested_) {
    return false;
  }
  int rc = 0;
  QElapsedTimer timer;
  timer.start();
  while (true) {
    channel = libssh2_channel_open_session(session);
    if (channel) {
      break;
    }
    const int code = libssh2_session_last_error(session, NULL, NULL, 0);
    if (code != LIBSSH2_ERROR_EAGAIN) {
      rc = code;
      break;
    }
    if (!waitForSession(sock, session, &timer, kChannelTimeoutMs)) {
      rc = LIBSSH2_ERROR_TIMEOUT;
      break;
    }
  }

  if (!channel) {
    reportFailure(
        QStringLiteral("无法打开 SSH 会话通道"),
        QStringLiteral(
            "服务器可能已达到最大会话数，或 sshd 配置限制了新连接。请稍后重试。"),
        sessionErrorDetail(session, rc));
    return false;
  }

  QString terminalType;
  {
    QMutexLocker locker(&ioMutex_);
    terminalType = terminalType_;
  }
  const QByteArray termBytes = terminalType.toUtf8();
  timer.restart();
  while ((rc = libssh2_channel_request_pty(channel, termBytes.constData())) ==
         LIBSSH2_ERROR_EAGAIN) {
    if (!waitForSession(sock, session, &timer, kChannelTimeoutMs)) {
      rc = LIBSSH2_ERROR_TIMEOUT;
      break;
    }
  }
  if (rc != 0) {
    reportFailure(
        QStringLiteral("服务器拒绝分配终端"),
        QStringLiteral(
            "服务器可能禁用了 PTY 分配（sshd 的 PermitTTY），"
            "或终端类型 %1 不受支持。")
            .arg(terminalType),
        sessionErrorDetail(session, rc));
    return false;
  }

  int sizeRows = pty_rows;
  int sizeCols = pty_cols;
  {
    QMutexLocker locker(&ioMutex_);
    if (hasPendingSize_) {
      sizeRows = pendingRows_;
      sizeCols = pendingCols_;
      hasPendingSize_ = false;
    }
  }
  if (sizeRows > 0 && sizeCols > 0) {
    timer.restart();
    while ((rc = libssh2_channel_request_pty_size(channel, sizeCols,
                                                  sizeRows)) ==
           LIBSSH2_ERROR_EAGAIN) {
      if (!waitForSession(sock, session, &timer, kChannelTimeoutMs)) {
        break;
      }
    }
    // A rejected size only affects the initial window size; the shell can
    // still run, so this is not treated as a connection failure.
  }

  timer.restart();
  while ((rc = libssh2_channel_shell(channel)) == LIBSSH2_ERROR_EAGAIN) {
    if (!waitForSession(sock, session, &timer, kChannelTimeoutMs)) {
      rc = LIBSSH2_ERROR_TIMEOUT;
      break;
    }
  }
  if (rc != 0) {
    reportFailure(
        QStringLiteral("无法启动远程 Shell"),
        QStringLiteral(
            "该账号可能没有可用的登录 Shell，或服务器禁止了 shell 请求。"
            "请检查账号的 shell 配置（/etc/passwd）。"),
        sessionErrorDetail(session, rc));
    return false;
  }

  emit openChannelSuccess();
  return true;
}

void SSHClient::setChannelRequestPtySize(int row, int column) {
  if (row <= 0 || column <= 0) {
    return;
  }
  QMutexLocker locker(&ioMutex_);
  pendingRows_ = row;
  pendingCols_ = column;
  hasPendingSize_ = true;
}

void SSHClient::free_channel() {
  if (channel == NULL) {
    return;
  }
  int attempts = 0;
  while (channel != NULL && attempts < 20) {
    const int rc = libssh2_channel_free(channel);
    if (rc != LIBSSH2_ERROR_EAGAIN) {
      channel = NULL;
      break;
    }
    ++attempts;
    if (waitSocketForSession(sock, session, 100) <= 0) {
      channel = NULL;
      break;
    }
  }
  channel = NULL;
}

void SSHClient::close_session() {
  if (session != NULL) {
    libssh2_session_disconnect(session,
                               "Normal Shutdown, Thank you for playing");
    libssh2_session_free(session);
  }
  session = NULL;
}

void SSHClient::close_connect() {
  if (sock >= 0) {
#ifdef WIN32
    closesocket(sock);
#else
    close(sock);
#endif
  }
  sock = -1;
}

void SSHClient::writeBytes(const QByteArray &bytes) {
  if (bytes.isEmpty()) {
    return;
  }
  QMutexLocker locker(&ioMutex_);
  pendingWrite_.append(bytes);
}

void SSHClient::applyPendingIo() {
  if (!channel || stopRequested_) {
    return;
  }

  int rows = 0;
  int cols = 0;
  bool haveSize = false;
  {
    QMutexLocker locker(&ioMutex_);
    if (hasPendingSize_) {
      rows = pendingRows_;
      cols = pendingCols_;
      hasPendingSize_ = false;
      haveSize = true;
    }
  }

  if (haveSize) {
    qDebug() << "pty size ->" << cols << "x" << rows;
    QElapsedTimer sizeTimer;
    sizeTimer.start();
    int rc = 0;
    while ((rc = libssh2_channel_request_pty_size(channel, cols, rows)) ==
           LIBSSH2_ERROR_EAGAIN) {
      if (!waitForSession(sock, session, &sizeTimer, 1000)) {
        break;
      }
    }
  }

  QByteArray data;
  {
    QMutexLocker locker(&ioMutex_);
    data.swap(pendingWrite_);
  }
  int offset = 0;
  while (offset < data.size()) {
    const ssize_t written = libssh2_channel_write_ex(
        channel, 0, data.constData() + offset, size_t(data.size() - offset));
    if (written == LIBSSH2_ERROR_EAGAIN) {
      if (waitSocketForSession(sock, session, 1000) <= 0) {
        break;
      }
      continue;
    }
    if (written < 0) {
      break;
    }
    offset += int(written);
  }
}

void SSHClient::exec(QString shell) { writeBytes(shell.toUtf8()); }

// 获取 UTF-8 字符的字节长度
int utf8_char_length(unsigned char first_byte) {
  if ((first_byte & 0x80) == 0x00)
    return 1; // 0xxxxxxx (ASCII)
  else if ((first_byte & 0xE0) == 0xC0)
    return 2; // 110xxxxx
  else if ((first_byte & 0xF0) == 0xE0)
    return 3; // 1110xxxx (中文常用)
  else if ((first_byte & 0xF8) == 0xF0)
    return 4; // 11110xxx
  return 0;   // 无效格式，按单字节处理
}

void SSHClient::run() {
  qDebug() << "SSHClient ThreadId is" << QThread::currentThreadId();

  if (!ensureLibrary()) {
    cleanupConnection();
    return;
  }

  bool result = connect();
  if (result) {
    result = openSession();
  }
  if (result) {
    result = userauth();
  }
  if (result) {
    result = open_channel();
  }

  if (!result) {
    cleanupConnection();
    return;
  }

  emit connectSuccess();

  LIBSSH2_POLLFD fds[2];
  fds[0].type = LIBSSH2_POLLFD_CHANNEL;
  fds[0].fd.channel = channel;
  fds[0].events = LIBSSH2_POLLFD_POLLIN | LIBSSH2_POLLFD_CHANNEL_CLOSED;
  fds[1].type = LIBSSH2_POLLFD_SOCKET;
  fds[1].fd.socket = sock;
  fds[1].events = LIBSSH2_POLLFD_POLLHUP;
  QByteArray buf(READ_BUF_SIZE, 0);
  char leftover[8] = {0}; // 用于保存不完整的多字节字符
  int leftover_len = 0;
  while (!stopRequested_) {
    applyPendingIo();
    if (stopRequested_) {
      break;
    }
    int act = 0;
    int rc = libssh2_poll(fds, 2, POLL_TIMEOUT);
    if (stopRequested_) {
      break;
    }
    if (rc == 0) {
      continue;
    }
    if (rc < 0) {
      emit disconnected(QStringLiteral("网络连接中断，会话已结束。"));
      break;
    }
    if (libssh2_channel_eof(channel) == 1) {
      emit disconnected(QStringLiteral("远程主机结束了当前 SSH 会话。"));
      break;
    }
    if (fds[0].revents & LIBSSH2_POLLFD_POLLIN) {
      act++;
      ssize_t length = libssh2_channel_read(channel, buf.data() + leftover_len,
                                            READ_BUF_SIZE - leftover_len);
      if (length > 0) {
        // 计算实际数据长度
        int data_len = leftover_len + length;
        emit channelDataBytes(QByteArray(buf.constData(), data_len));
        // 检查是否有不完整的UTF-8多字节字符
        // UTF-8编码规则：
        // 1字节字符: 0xxxxxxx
        // 2字节字符: 110xxxxx 10xxxxxx
        // 3字节字符: 1110xxxx 10xxxxxx 10xxxxxx
        // 4字节字符: 11110xxx 10xxxxxx 10xxxxxx 10xxxxxx
        int valid_len = data_len;
        while (valid_len > 0) {
          // 检查最后一个字符是否完整
          unsigned char c = buf[valid_len - 1];

          // 如果是ASCII字符(0xxxxxxx)或多字节字符的起始字节(11xxxxxx)，则是完整的
          if ((c & 0x80) == 0 || (c & 0xE0) == 0xC0 || (c & 0xF0) == 0xE0 ||
              (c & 0xF8) == 0xF0) {
            int expectedLength = utf8_char_length(c);
            if (expectedLength > 0 &&
                (valid_len - 1 + expectedLength) <= data_len) {
              valid_len = valid_len - 1 + expectedLength;
              break;
            }
          }
          // 否则是多字节字符的后续字节(10xxxxxx)，可能不完整
          valid_len--;
        }

        // 保存不完整的字符到leftover
        if (valid_len < data_len) {
          // 计算不完整字符的长度
          const int partial_len = data_len - valid_len;
          if (partial_len <= int(sizeof(leftover))) {
            // 复制到leftover
            memcpy(leftover, buf.data() + valid_len, partial_len);
            leftover_len = partial_len;
          } else {
            // 不是合法的 UTF-8 分片，交给 libvterm 按原样处理，避免越界。
            valid_len = data_len;
            leftover_len = 0;
          }
        }
        // 如果有完整的字符可以处理
        if (valid_len > 0) {
          QByteArray buffer(buf.data(), valid_len);
          QString data = QString::fromUtf8(buffer);
          emit readChannelData(data);
        }

        if (leftover_len > 0) {
          memcpy(buf.data(), leftover, leftover_len);
        }

        if (valid_len == data_len) {
          leftover_len = 0;
        }

      } else if (length == LIBSSH2_ERROR_EAGAIN) {
        continue;
      } else {
        emit disconnected(QStringLiteral("读取远程数据失败，网络连接可能已中断。"));
        break;
      }
    }
    if (fds[0].revents & LIBSSH2_POLLFD_CHANNEL_CLOSED ||
        fds[1].revents & LIBSSH2_POLLFD_POLLHUP) {
      /* don't leave loop until we have read all data */
      if (!act) {
        emit disconnected(QStringLiteral("远程主机关闭了连接通道。"));
        break;
      }
    }
  }
  cleanupConnection();
}

void SSHClient::cleanupConnection() {
  free_channel();
  close_session();
  close_connect();
}

void SSHClient::stop() {
  stopRequested_ = true;
  if (sock >= 0) {
    // 主动唤醒 select/poll,避免等满超时
#ifdef Q_OS_UNIX
    shutdown(sock, SHUT_RDWR);
#else
    shutdown(sock, SD_BOTH);
#endif
  }
}
