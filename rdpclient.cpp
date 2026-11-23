#include "rdpclient.h"

#include <cstring>

extern "C" {
#include <freerdp/client.h>
#include <freerdp/error.h>
#include <freerdp/freerdp.h>
#include <freerdp/gdi/gdi.h>
#include <freerdp/input.h>
#include <freerdp/scancode.h>
#include <freerdp/settings.h>
#include <freerdp/update.h>
#include <winpr/input.h>
#include <winpr/synch.h>
}

namespace {

// FreeRDP requires the custom context to start with rdpClientContext.
struct RdpClientContext {
  rdpClientContext common;
  RdpClient *client = nullptr;
};

// freerdp_client_context_new() has no user-data parameter, but ClientNew runs
// on the RdpClient thread, so a thread-local pointer is enough.
thread_local RdpClient *t_currentClient = nullptr;

RdpClient *clientOf(rdpContext *context) {
  if (!context) {
    return nullptr;
  }
  return reinterpret_cast<RdpClientContext *>(context)->client;
}

BOOL rdpBeginPaint(rdpContext *context) {
  if (!context || !context->gdi || !context->gdi->primary ||
      !context->gdi->primary->hdc || !context->gdi->primary->hdc->hwnd ||
      !context->gdi->primary->hdc->hwnd->invalid) {
    return TRUE;
  }
  context->gdi->primary->hdc->hwnd->invalid->null = TRUE;
  return TRUE;
}

BOOL rdpEndPaint(rdpContext *context) {
  rdpGdi *gdi = context ? context->gdi : nullptr;
  if (!gdi || !gdi->primary || !gdi->primary_buffer) {
    return TRUE;
  }
  HGDI_DC hdc = gdi->primary->hdc;
  if (!hdc || !hdc->hwnd || !hdc->hwnd->invalid ||
      hdc->hwnd->invalid->null) {
    return TRUE;
  }
  const GDI_RGN *invalid = hdc->hwnd->invalid;
  RdpClient *client = clientOf(context);
  if (client) {
    client->handleFrame(gdi->primary_buffer, static_cast<int>(gdi->stride),
                        gdi->width, gdi->height,
                        QRect(invalid->x, invalid->y, invalid->w, invalid->h));
  }
  return TRUE;
}

BOOL rdpDesktopResize(rdpContext *context) {
  if (!context || !context->gdi || !context->settings) {
    return FALSE;
  }
  const UINT32 width = freerdp_settings_get_uint32(context->settings,
                                                   FreeRDP_DesktopWidth);
  const UINT32 height = freerdp_settings_get_uint32(context->settings,
                                                    FreeRDP_DesktopHeight);
  if (width == 0 || height == 0) {
    return TRUE;
  }
  if (!gdi_resize(context->gdi, width, height)) {
    return FALSE;
  }
  if (RdpClient *client = clientOf(context)) {
    client->handleDesktopResize(QSize(static_cast<int>(width),
                                      static_cast<int>(height)));
  }
  return TRUE;
}

BOOL rdpPlaySound(rdpContext *, const PLAY_SOUND_UPDATE *) { return TRUE; }

BOOL rdpSetKeyboardIndicators(rdpContext *, UINT16) { return TRUE; }

BOOL rdpSetKeyboardImeStatus(rdpContext *, UINT16, UINT32, UINT32) {
  return TRUE;
}

BOOL rdpPreConnect(freerdp *instance) {
  if (!instance || !instance->context || !instance->context->settings) {
    return FALSE;
  }
  rdpSettings *settings = instance->context->settings;
  freerdp_settings_set_bool(settings, FreeRDP_CertificateCallbackPreferPEM,
                            TRUE);
  freerdp_settings_set_uint32(settings, FreeRDP_OsMajorType,
                              OSMAJORTYPE_UNIX);
  freerdp_settings_set_uint32(settings, FreeRDP_OsMinorType,
                              OSMINORTYPE_NATIVE_XSERVER);
  return TRUE;
}

BOOL rdpPostConnect(freerdp *instance) {
  if (!instance) {
    return FALSE;
  }
  // The OpenGL viewer uploads pixels as GL_RGBA, so ask FreeRDP for the
  // byte-ordered R,G,B,X format.
  if (!gdi_init(instance, PIXEL_FORMAT_RGBX32)) {
    return FALSE;
  }
  rdpContext *context = instance->context;
  if (!context || !context->update || !context->settings) {
    return FALSE;
  }

  // The Qt viewer does its own painting; let the library hand us plain bitmap
  // updates instead of trying to decode GFX/H.264 into an internal surface.
  freerdp_settings_set_bool(context->settings, FreeRDP_DeactivateClientDecoding,
                            TRUE);

  context->update->BeginPaint = rdpBeginPaint;
  context->update->EndPaint = rdpEndPaint;
  context->update->DesktopResize = rdpDesktopResize;
  context->update->PlaySound = rdpPlaySound;
  context->update->SetKeyboardIndicators = rdpSetKeyboardIndicators;
  context->update->SetKeyboardImeStatus = rdpSetKeyboardImeStatus;
  return TRUE;
}

void rdpPostDisconnect(freerdp *instance) {
  if (instance && instance->context && instance->context->gdi) {
    gdi_free(instance);
  }
}

BOOL rdpAuthenticate(freerdp *instance, char **username, char **password,
                     char **domain, rdp_auth_reason) {
  if (!instance) {
    return FALSE;
  }
  // 凭据已经在 settings 中设置；这里只补齐空字段，避免 FreeRDP 回退到
  // stdin 交互提示（GUI 进程没有可用的终端输入）。
  auto ensure = [](char *&value) {
    if (!value) {
      value = strdup("");
    }
  };
  ensure(*username);
  ensure(*password);
  ensure(*domain);
  return TRUE;
}

DWORD rdpVerifyCertificate(freerdp *, const char *, UINT16, const char *,
                           const char *, const char *, const char *, DWORD) {
  // 远程桌面普遍使用自签名证书；GUI 没有 stdin 交互，直接接受。
  return 1;
}

DWORD rdpVerifyChangedCertificate(freerdp *, const char *, UINT16, const char *,
                                  const char *, const char *, const char *,
                                  const char *, const char *, const char *,
                                  DWORD) {
  return 1;
}

BOOL rdpClientNew(freerdp *instance, rdpContext *context) {
  if (!instance || !context) {
    return FALSE;
  }
  reinterpret_cast<RdpClientContext *>(context)->client = t_currentClient;
  instance->PreConnect = rdpPreConnect;
  instance->PostConnect = rdpPostConnect;
  instance->PostDisconnect = rdpPostDisconnect;
  instance->AuthenticateEx = rdpAuthenticate;
  instance->VerifyCertificateEx = rdpVerifyCertificate;
  instance->VerifyChangedCertificateEx = rdpVerifyChangedCertificate;
  return TRUE;
}

void rdpClientFree(freerdp *, rdpContext *) {}

int rdpClientStart(rdpContext *) { return 0; }

int rdpClientStop(rdpContext *) { return 0; }

}  // namespace

RdpClient::RdpClient(QString hostName, int port, QString userName,
                     QString password, int desktopWidth, int desktopHeight,
                     QObject *parent)
    : QThread(parent),
      hostName_(std::move(hostName)),
      port_(port),
      userName_(std::move(userName)),
      password_(std::move(password)),
      desktopWidth_(desktopWidth),
      desktopHeight_(desktopHeight) {}

RdpClient::~RdpClient() { stopSession(); }

void RdpClient::startSession() {
  if (isRunning()) {
    return;
  }
  running_ = true;
  connected_ = false;
  start();
}

void RdpClient::stopSession() {
  running_ = false;
  {
    QMutexLocker locker(&contextMutex_);
    if (context_) {
      freerdp_abort_connect_context(static_cast<rdpContext *>(context_));
    }
  }
  wait();
}

QSize RdpClient::framebufferSize() const {
  QMutexLocker locker(&frameMutex_);
  return frameSize_;
}

void RdpClient::withFramebuffer(
    const std::function<void(const uchar *, int, int, int)> &fn) const {
  QMutexLocker locker(&frameMutex_);
  if (frame_.isEmpty() || frameSize_.isEmpty() || frameStride_ <= 0) {
    return;
  }
  fn(reinterpret_cast<const uchar *>(frame_.constData()), frameStride_,
     frameSize_.width(), frameSize_.height());
}

void RdpClient::mouseMove(int x, int y) {
  InputEvent event;
  event.type = InputEvent::MouseMove;
  event.x = x;
  event.y = y;
  enqueue(event);
}

void RdpClient::mouseButton(int x, int y, int button, bool down) {
  InputEvent event;
  event.type = InputEvent::MouseButton;
  event.x = x;
  event.y = y;
  event.button = button;
  event.down = down;
  enqueue(event);
}

void RdpClient::wheel(int x, int y, int delta) {
  InputEvent event;
  event.type = InputEvent::Wheel;
  event.x = x;
  event.y = y;
  event.delta = delta;
  enqueue(event);
}

void RdpClient::keyEvent(quint32 scancode, bool down) {
  InputEvent event;
  event.type = InputEvent::Key;
  event.scancode = scancode;
  event.down = down;
  enqueue(event);
}

void RdpClient::sendCtrlAltDel() {
  InputEvent event;
  event.type = InputEvent::CtrlAltDel;
  enqueue(event);
}

void RdpClient::enqueue(const InputEvent &event) {
  QMutexLocker locker(&inputMutex_);
  inputQueue_.append(event);
}

void RdpClient::run() {
  t_currentClient = this;

  RDP_CLIENT_ENTRY_POINTS entryPoints;
  std::memset(&entryPoints, 0, sizeof(entryPoints));
  entryPoints.Size = sizeof(RDP_CLIENT_ENTRY_POINTS);
  entryPoints.Version = RDP_CLIENT_INTERFACE_VERSION;
  entryPoints.ContextSize = sizeof(RdpClientContext);
  entryPoints.ClientNew = rdpClientNew;
  entryPoints.ClientFree = rdpClientFree;
  entryPoints.ClientStart = rdpClientStart;
  entryPoints.ClientStop = rdpClientStop;

  rdpContext *context = freerdp_client_context_new(&entryPoints);
  if (!context) {
    t_currentClient = nullptr;
    running_ = false;
    emit connectionFailed(
        tr("无法创建 RDP 客户端"),
        tr("请确认 FreeRDP 运行库与程序版本匹配。"),
        QStringLiteral("freerdp_client_context_new() returned null"));
    return;
  }

  {
    QMutexLocker locker(&contextMutex_);
    context_ = context;
  }

  bool settingsOk = true;
  rdpSettings *settings = context->settings;
  const QByteArray host = hostName_.toUtf8();
  const QByteArray user = userName_.toUtf8();
  const QByteArray password = password_.toUtf8();
  settingsOk &=
      freerdp_settings_set_string(settings, FreeRDP_ServerHostname,
                                  host.constData());
  settingsOk &= freerdp_settings_set_uint32(
      settings, FreeRDP_ServerPort, static_cast<UINT32>(port_));
  settingsOk &= freerdp_settings_set_string(settings, FreeRDP_Username,
                                            user.constData());
  settingsOk &= freerdp_settings_set_string(settings, FreeRDP_Password,
                                            password.constData());
  settingsOk &= freerdp_settings_set_uint32(
      settings, FreeRDP_DesktopWidth, static_cast<UINT32>(desktopWidth_));
  settingsOk &= freerdp_settings_set_uint32(
      settings, FreeRDP_DesktopHeight, static_cast<UINT32>(desktopHeight_));
  settingsOk &= freerdp_settings_set_uint32(settings, FreeRDP_ColorDepth, 32);
  settingsOk &= freerdp_settings_set_bool(settings, FreeRDP_IgnoreCertificate,
                                          TRUE);
  settingsOk &= freerdp_settings_set_bool(settings, FreeRDP_NetworkAutoDetect,
                                          TRUE);
  settingsOk &= freerdp_settings_set_bool(
      settings, FreeRDP_SupportGraphicsPipeline, FALSE);
  settingsOk &= freerdp_settings_set_bool(settings, FreeRDP_RedirectClipboard,
                                          FALSE);
  settingsOk &= freerdp_settings_set_bool(settings, FreeRDP_AudioPlayback,
                                          FALSE);
  settingsOk &= freerdp_settings_set_bool(settings, FreeRDP_AudioCapture, FALSE);

  if (!settingsOk) {
    emit connectionFailed(
        tr("RDP 参数设置失败"),
        tr("请检查远端地址、端口和桌面尺寸是否有效。"),
        QStringLiteral("freerdp_settings_set_* failed"));
  } else if (freerdp_client_start(context) != 0) {
    emit connectionFailed(
        tr("RDP 客户端初始化失败"),
        tr("请确认 FreeRDP 的通道插件已正确安装。"),
        QStringLiteral("freerdp_client_start() failed"));
  } else {
    freerdp *instance = freerdp_client_get_instance(context);
    if (!instance) {
      emit connectionFailed(
          tr("RDP 客户端初始化失败"), tr("未能创建 FreeRDP 实例。"),
          QStringLiteral("freerdp_client_get_instance() returned null"));
    } else if (!freerdp_connect(instance)) {
      if (running_) {
        const UINT32 code = freerdp_get_last_error(context);
        emit connectionFailed(
            friendlyError(code),
            tr("请确认远程桌面已开启、主机和端口可达，并检查用户名与密码。"),
            lastErrorDetail(code));
      }
      freerdp_disconnect(instance);
    } else {
      connected_ = true;
      emit connected();

      while (running_ && !freerdp_shall_disconnect_context(context)) {
        drainInputQueue();

        HANDLE handles[MAXIMUM_WAIT_OBJECTS] = {nullptr};
        const DWORD count = freerdp_get_event_handles(
            context, handles, MAXIMUM_WAIT_OBJECTS);
        if (count == 0) {
          break;
        }
        const DWORD status =
            WaitForMultipleObjects(count, handles, FALSE, 100);
        if (status == WAIT_FAILED) {
          break;
        }
        if (!freerdp_check_event_handles(context)) {
          break;
        }
      }

      connected_ = false;
      drainInputQueue();

      const UINT32 code = freerdp_get_last_error(context);
      const bool wasRunning = running_.load();
      freerdp_disconnect(instance);

      {
        QMutexLocker locker(&contextMutex_);
        context_ = nullptr;
      }
      freerdp_client_stop(context);
      freerdp_client_context_free(context);
      t_currentClient = nullptr;
      running_ = false;

      if (wasRunning) {
        emit disconnected(friendlyError(code));
      }
      return;
    }
  }

  // Failure path: make sure the context is torn down consistently.
  {
    QMutexLocker locker(&contextMutex_);
    context_ = nullptr;
  }
  freerdp_client_stop(context);
  freerdp_client_context_free(context);
  t_currentClient = nullptr;
  running_ = false;
  connected_ = false;
}

void RdpClient::drainInputQueue() {
  QVector<InputEvent> events;
  {
    QMutexLocker locker(&inputMutex_);
    if (inputQueue_.isEmpty()) {
      return;
    }
    events.swap(inputQueue_);
  }

  rdpContext *context = nullptr;
  {
    QMutexLocker locker(&contextMutex_);
    context = static_cast<rdpContext *>(context_);
  }
  if (!context || !context->input || !connected_) {
    return;
  }
  rdpInput *input = context->input;

  for (const InputEvent &event : events) {
    switch (event.type) {
      case InputEvent::MouseMove:
        freerdp_input_send_mouse_event(
            input, PTR_FLAGS_MOVE, static_cast<UINT16>(event.x),
            static_cast<UINT16>(event.y));
        break;
      case InputEvent::MouseButton: {
        UINT16 button = 0;
        if (event.button == 1) {
          button = PTR_FLAGS_BUTTON1;
        } else if (event.button == 2) {
          button = PTR_FLAGS_BUTTON2;
        } else if (event.button == 3) {
          button = PTR_FLAGS_BUTTON3;
        } else {
          break;
        }
        // RDP distinguishes press/release with PTR_FLAGS_DOWN; the position is
        // carried by every mouse event.  This mirrors the Windows client.
        const UINT16 flags =
            event.down ? (PTR_FLAGS_DOWN | button) : button;
        freerdp_input_send_mouse_event(input, flags,
                                      static_cast<UINT16>(event.x),
                                      static_cast<UINT16>(event.y));
        break;
      }
      case InputEvent::Wheel: {
        UINT16 flags = PTR_FLAGS_WHEEL;
        int delta = event.delta;
        if (delta < 0) {
          flags |= PTR_FLAGS_WHEEL_NEGATIVE;
          delta = 0x100 + delta;
        }
        flags |= static_cast<UINT16>(delta & 0xFF);
        freerdp_input_send_mouse_event(input, flags,
                                      static_cast<UINT16>(event.x),
                                      static_cast<UINT16>(event.y));
        break;
      }
      case InputEvent::Key:
        freerdp_input_send_keyboard_event_ex(
            input, event.down ? TRUE : FALSE, FALSE, event.scancode);
        break;
      case InputEvent::CtrlAltDel: {
        const UINT32 keys[] = {RDP_SCANCODE_LCONTROL, RDP_SCANCODE_LMENU,
                               RDP_SCANCODE_DELETE};
        for (UINT32 key : keys) {
          freerdp_input_send_keyboard_event_ex(input, TRUE, FALSE, key);
        }
        for (int i = 2; i >= 0; --i) {
          freerdp_input_send_keyboard_event_ex(input, FALSE, FALSE, keys[i]);
        }
        break;
      }
    }
  }
}

void RdpClient::handleFrame(const uchar *data, int stride, int width,
                            int height, const QRect &region) {
  if (!data || stride <= 0 || width <= 0 || height <= 0) {
    return;
  }
  const QRect bounded =
      region.intersected(QRect(0, 0, width, height));
  if (bounded.isEmpty()) {
    return;
  }

  {
    QMutexLocker locker(&frameMutex_);
    if (frameSize_ != QSize(width, height) || frameStride_ != stride ||
        frame_.size() != stride * height) {
      frameSize_ = QSize(width, height);
      frameStride_ = stride;
      frame_.resize(stride * height);
      frame_.fill(0);
    }
    const int bytes = bounded.width() * 4;
    uchar *dst = reinterpret_cast<uchar *>(frame_.data());
    for (int y = bounded.top(); y <= bounded.bottom(); ++y) {
      const uchar *src = data + static_cast<qint64>(y) * stride +
                         static_cast<qint64>(bounded.left()) * 4;
      std::memcpy(dst + static_cast<qint64>(y) * stride + bounded.left() * 4,
                  src, bytes);
    }
  }
  emit frameUpdated(bounded);
}

void RdpClient::handleDesktopResize(const QSize &size) {
  if (!size.isValid() || size.isEmpty()) {
    return;
  }
  {
    QMutexLocker locker(&frameMutex_);
    frameSize_ = size;
    frameStride_ = size.width() * 4;
    frame_.resize(frameStride_ * size.height());
    frame_.fill(0);
  }
  emit desktopResized(size);
}

QString RdpClient::friendlyError(unsigned int code) const {
  switch (code) {
    case FREERDP_ERROR_DNS_ERROR:
    case FREERDP_ERROR_DNS_NAME_NOT_FOUND:
      return tr("无法解析远程桌面主机名");
    case FREERDP_ERROR_CONNECT_FAILED:
      return tr("无法连接到远程桌面，请检查主机地址和端口");
    case FREERDP_ERROR_PRE_CONNECT_FAILED:
    case FREERDP_ERROR_POST_CONNECT_FAILED:
      return tr("RDP 连接初始化失败");
    case FREERDP_ERROR_TLS_CONNECT_FAILED:
      return tr("RDP TLS 握手失败");
    case FREERDP_ERROR_SECURITY_NEGO_CONNECT_FAILED:
      return tr("RDP 安全协商失败");
    case FREERDP_ERROR_CONNECT_TRANSPORT_FAILED:
      return tr("RDP 传输层连接失败");
    case FREERDP_ERROR_AUTHENTICATION_FAILED:
    case FREERDP_ERROR_CONNECT_LOGON_FAILURE:
    case FREERDP_ERROR_CONNECT_WRONG_PASSWORD:
      return tr("身份验证失败，请检查用户名和密码");
    case FREERDP_ERROR_CONNECT_PASSWORD_EXPIRED:
    case FREERDP_ERROR_CONNECT_PASSWORD_CERTAINLY_EXPIRED:
    case FREERDP_ERROR_CONNECT_PASSWORD_MUST_CHANGE:
      return tr("远端账户密码已过期，需要先修改密码");
    case FREERDP_ERROR_CONNECT_ACCOUNT_DISABLED:
      return tr("远端账户已被禁用");
    case FREERDP_ERROR_CONNECT_ACCOUNT_LOCKED_OUT:
      return tr("远端账户已被锁定");
    case FREERDP_ERROR_CONNECT_ACCOUNT_EXPIRED:
      return tr("远端账户已过期");
    case FREERDP_ERROR_CONNECT_ACCOUNT_RESTRICTION:
      return tr("远端账户存在登录限制");
    case FREERDP_ERROR_CONNECT_NO_OR_MISSING_CREDENTIALS:
      return tr("未提供 RDP 登录凭据");
    case FREERDP_ERROR_CONNECT_CANCELLED:
      return tr("RDP 连接已取消");
    case FREERDP_ERROR_DISCONNECTED_BY_OTHER_CONNECTION:
      return tr("远端已断开此会话（可能在其他位置登录）");
    case FREERDP_ERROR_RPC_INITIATED_LOGOFF:
    case FREERDP_ERROR_LOGOFF_BY_USER:
      return tr("远端用户已注销");
    case FREERDP_ERROR_IDLE_TIMEOUT:
      return tr("会话因空闲超时已断开");
    case FREERDP_ERROR_LOGON_TIMEOUT:
      return tr("登录超时");
    case FREERDP_ERROR_SERVER_DENIED_CONNECTION:
      return tr("远端服务器拒绝了连接");
    default:
      break;
  }

  const char *text = freerdp_get_last_error_string(code);
  if (text && *text) {
    return QString::fromUtf8(text);
  }
  return tr("远程桌面会话已结束");
}

QString RdpClient::lastErrorDetail(unsigned int code) const {
  if (code == 0) {
    return QString();
  }
  QString detail = QStringLiteral("code=0x%1")
                       .arg(code, 8, 16, QLatin1Char('0'));
  const char *name = freerdp_get_last_error_name(code);
  if (name && *name) {
    detail += QStringLiteral("\nname=%1").arg(QString::fromUtf8(name));
  }
  const char *category = freerdp_get_last_error_category(code);
  if (category && *category) {
    detail +=
        QStringLiteral("\ncategory=%1").arg(QString::fromUtf8(category));
  }
  const char *text = freerdp_get_last_error_string(code);
  if (text && *text) {
    detail += QStringLiteral("\nmessage=%1").arg(QString::fromUtf8(text));
  }
  return detail;
}
