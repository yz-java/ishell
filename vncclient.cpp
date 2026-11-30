#include "vncclient.h"

#include <QDebug>

#include <cstdlib>
#include <cstring>

namespace {

const int kPollTimeoutUsec = 20000;  // 20 ms: input latency vs. idle wake-ups
const int kConnectTimeoutSec = 3;

void *const kClientDataTag = const_cast<void *>(static_cast<const void *>(&kPollTimeoutUsec));

VncClient *clientOf(rfbClient *client) {
  return static_cast<VncClient *>(rfbClientGetClientData(client, kClientDataTag));
}

}  // namespace

VncClient::VncClient(QString hostName, int port, QString password, QObject *parent)
    : QThread(parent),
      hostName_(std::move(hostName)),
      port_(port),
      password_(std::move(password)) {}

VncClient::~VncClient() {
  stop();
  wait(3000);
}

void VncClient::startSession() {
  if (isRunning()) {
    return;
  }
  stopRequested_ = false;
  running_ = true;
  start();
}

void VncClient::stop() {
  stopRequested_ = true;
  running_ = false;
  if (isRunning()) {
    wait(static_cast<unsigned long>(kConnectTimeoutSec * 1000 + 2000));
  }
}

QSize VncClient::framebufferSize() const {
  QMutexLocker locker(&mutex_);
  return framebufferSize_;
}

void VncClient::withFramebuffer(
    const std::function<void(const uint8_t *, int, int)> &fn) {
  QMutexLocker locker(&mutex_);
  if (frame_.isEmpty() || framebufferSize_.isEmpty()) {
    return;
  }
  fn(frame_.constData(), framebufferSize_.width(), framebufferSize_.height());
}

void VncClient::sendPointerEvent(int x, int y, int buttonMask) {
  InputEvent event;
  event.type = InputEvent::Pointer;
  event.x = x;
  event.y = y;
  event.buttons = buttonMask;

  QMutexLocker locker(&mutex_);
  inputQueue_.append(event);
}

void VncClient::sendKeyEvent(quint32 keysym, bool down) {
  InputEvent event;
  event.type = InputEvent::Key;
  event.keysym = keysym;
  event.down = down;

  QMutexLocker locker(&mutex_);
  inputQueue_.append(event);
}

void VncClient::drainInputQueue() {
  QVector<InputEvent> events;
  {
    QMutexLocker locker(&mutex_);
    events.swap(inputQueue_);
  }
  if (!client_) {
    return;
  }
  for (const InputEvent &event : events) {
    if (event.type == InputEvent::Pointer) {
      SendPointerEvent(client_, event.x, event.y, event.buttons);
    } else {
      SendKeyEvent(client_, event.keysym, event.down ? TRUE : FALSE);
    }
  }
}

void VncClient::configure(rfbClient *client) {
  // Ask for a format we can hand to OpenGL directly: 32 bpp, 24 bit colour,
  // bytes in R,G,B,0 order (redShift 0 on little endian).
  client->format.bitsPerPixel = 32;
  client->format.depth = 24;
  client->format.bigEndian = FALSE;
  client->format.trueColour = TRUE;
  client->format.redShift = 0;
  client->format.redMax = 255;
  client->format.greenShift = 8;
  client->format.greenMax = 255;
  client->format.blueShift = 16;
  client->format.blueMax = 255;

  client->appData.compressLevel = 6;
  client->appData.qualityLevel = 8;
  client->appData.enableJPEG = TRUE;
  client->appData.useRemoteCursor = FALSE;
  client->appData.viewOnly = FALSE;
}

void VncClient::run() {
  client_ = rfbGetClient(8, 3, 4);  // 8 bits/sample, 3 samples, 4 bytes/pixel
  if (!client_) {
    emit connectionFailed(tr("无法创建 VNC 客户端"));
    running_ = false;
    return;
  }

  configure(client_);

  client_->MallocFrameBuffer = [](rfbClient *client) -> rfbBool {
    VncClient *self = clientOf(client);
    if (!self) {
      return FALSE;
    }
    const size_t bytes = size_t(client->width) * size_t(client->height) * 4;
    uint8_t *buffer = static_cast<uint8_t *>(std::malloc(bytes));
    if (!buffer) {
      return FALSE;
    }
    std::memset(buffer, 0, bytes);
    {
      QMutexLocker locker(&self->mutex_);
      client->frameBuffer = buffer;
      self->framebufferSize_ = QSize(client->width, client->height);
      self->frame_.fill(0, int(bytes));
    }
    emit self->screenSizeChanged(client->width, client->height);
    return TRUE;
  };

  client_->GotFrameBufferUpdate = [](rfbClient *client, int x, int y, int w,
                                     int h) {
    VncClient *self = clientOf(client);
    if (!self || !client->frameBuffer || w <= 0 || h <= 0) {
      return;
    }
    const int width = client->width;
    const int height = client->height;
    QRect dirtyRegion;
    {
      QMutexLocker locker(&self->mutex_);
      const size_t expected = size_t(width) * size_t(height) * 4;
      if (self->frame_.size() != expected) {
        self->frame_.fill(0, int(expected));
        self->framebufferSize_ = QSize(width, height);
      }
      // Clamp the dirty rectangle to the framebuffer before copying.
      const int left = qBound(0, x, width);
      const int top = qBound(0, y, height);
      const int right = qBound(left, x + w, width);
      const int bottom = qBound(top, y + h, height);
      if (right <= left || bottom <= top) {
        return;
      }
      const size_t rowBytes = size_t(right - left) * 4;
      for (int row = top; row < bottom; ++row) {
        const size_t offset = size_t(row) * size_t(width) * 4 + size_t(left) * 4;
        std::memcpy(self->frame_.data() + offset, client->frameBuffer + offset,
                    rowBytes);
      }
      dirtyRegion = QRect(left, top, right - left, bottom - top);
    }
    if (!dirtyRegion.isEmpty()) {
      emit self->frameRegionUpdated(dirtyRegion);
    }
  };

  client_->GotXCutText = [](rfbClient *client, const char *text, int length) {
    VncClient *self = clientOf(client);
    if (!self || !text || length <= 0) {
      return;
    }
    emit self->clipboardTextReceived(QString::fromLatin1(text, length));
  };

  client_->GetPassword = [](rfbClient *client) -> char * {
    VncClient *self = clientOf(client);
    if (!self) {
      return nullptr;
    }
    const QByteArray password = self->password_.toLocal8Bit();
    return ::strdup(password.constData());
  };

  client_->HandleKeyboardLedState = [](rfbClient *, int, int) {};

  rfbClientSetClientData(client_, kClientDataTag, this);

  client_->serverHost = ::strdup(hostName_.toLocal8Bit().constData());
  client_->serverPort = port_;
  client_->connectTimeout = kConnectTimeoutSec;

  if (!rfbInitClient(client_, nullptr, nullptr)) {
    // rfbInitClient() cleans the client up itself on failure.
    client_ = nullptr;
    running_ = false;
    {
      QMutexLocker locker(&mutex_);
      frame_.clear();
      framebufferSize_ = QSize();
    }
    emit connectionFailed(tr("VNC 连接失败：%1:%2").arg(hostName_).arg(port_));
    return;
  }

  emit connected();

  // Only a loop that ends while the session is still wanted counts as a lost
  // connection; stop() sets stopRequested_ before running_ drops.
  bool connectionLost = false;
  while (running_) {
    drainInputQueue();

    const int ready = WaitForMessage(client_, kPollTimeoutUsec);
    if (ready < 0) {
      connectionLost = true;
      break;
    }
    if (ready > 0 && !HandleRFBServerMessage(client_)) {
      connectionLost = true;
      break;
    }
  }

  teardown();

  if (connectionLost && !stopRequested_) {
    emit disconnected();
  }
}

void VncClient::teardown() {
  uint8_t *framebuffer = nullptr;
  if (client_) {
    framebuffer = client_->frameBuffer;
    rfbClientCleanup(client_);
    client_ = nullptr;
  }
  // rfbClientCleanup() does not own the frame buffer.
  std::free(framebuffer);

  QMutexLocker locker(&mutex_);
  frame_.clear();
  framebufferSize_ = QSize();
  inputQueue_.clear();
  running_ = false;
}
