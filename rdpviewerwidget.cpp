#include "rdpviewerwidget.h"

#include <QByteArray>
#include <QDebug>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QWheelEvent>

#include <freerdp/scancode.h>
#include <winpr/input.h>

#include <cmath>
#include <cstring>
#include <utility>

#include "rdpclient.h"

namespace {

// Interleaved (x, y, u, v) for a triangle strip covering the whole viewport.
const GLfloat kQuad[] = {
    -1.0f, 1.0f,  0.0f, 0.0f,  // top-left
    -1.0f, -1.0f, 0.0f, 1.0f,  // bottom-left
    1.0f,  1.0f,  1.0f, 0.0f,  // top-right
    1.0f,  -1.0f, 1.0f, 1.0f,  // bottom-right
};

GLuint attributePosition(QOpenGLShaderProgram &program) {
  return GLuint(program.attributeLocation("position"));
}

quint32 fallbackScancode(int key) {
  if (key >= Qt::Key_A && key <= Qt::Key_Z) {
    static const quint32 letters[] = {
        RDP_SCANCODE_KEY_A, RDP_SCANCODE_KEY_B, RDP_SCANCODE_KEY_C,
        RDP_SCANCODE_KEY_D, RDP_SCANCODE_KEY_E, RDP_SCANCODE_KEY_F,
        RDP_SCANCODE_KEY_G, RDP_SCANCODE_KEY_H, RDP_SCANCODE_KEY_I,
        RDP_SCANCODE_KEY_J, RDP_SCANCODE_KEY_K, RDP_SCANCODE_KEY_L,
        RDP_SCANCODE_KEY_M, RDP_SCANCODE_KEY_N, RDP_SCANCODE_KEY_O,
        RDP_SCANCODE_KEY_P, RDP_SCANCODE_KEY_Q, RDP_SCANCODE_KEY_R,
        RDP_SCANCODE_KEY_S, RDP_SCANCODE_KEY_T, RDP_SCANCODE_KEY_U,
        RDP_SCANCODE_KEY_V, RDP_SCANCODE_KEY_W, RDP_SCANCODE_KEY_X,
        RDP_SCANCODE_KEY_Y, RDP_SCANCODE_KEY_Z};
    return letters[key - Qt::Key_A];
  }
  if (key >= Qt::Key_0 && key <= Qt::Key_9) {
    static const quint32 digits[] = {
        RDP_SCANCODE_KEY_0, RDP_SCANCODE_KEY_1, RDP_SCANCODE_KEY_2,
        RDP_SCANCODE_KEY_3, RDP_SCANCODE_KEY_4, RDP_SCANCODE_KEY_5,
        RDP_SCANCODE_KEY_6, RDP_SCANCODE_KEY_7, RDP_SCANCODE_KEY_8,
        RDP_SCANCODE_KEY_9};
    return digits[key - Qt::Key_0];
  }
  if (key >= Qt::Key_F1 && key <= Qt::Key_F12) {
    static const quint32 functions[] = {
        RDP_SCANCODE_F1,  RDP_SCANCODE_F2,  RDP_SCANCODE_F3,
        RDP_SCANCODE_F4,  RDP_SCANCODE_F5,  RDP_SCANCODE_F6,
        RDP_SCANCODE_F7,  RDP_SCANCODE_F8,  RDP_SCANCODE_F9,
        RDP_SCANCODE_F10, RDP_SCANCODE_F11, RDP_SCANCODE_F12};
    return functions[key - Qt::Key_F1];
  }
  switch (key) {
    case Qt::Key_Escape:
      return RDP_SCANCODE_ESCAPE;
    case Qt::Key_Backspace:
      return RDP_SCANCODE_BACKSPACE;
    case Qt::Key_Tab:
      return RDP_SCANCODE_TAB;
    case Qt::Key_Return:
    case Qt::Key_Enter:
      return RDP_SCANCODE_RETURN;
    case Qt::Key_Space:
      return RDP_SCANCODE_SPACE;
    case Qt::Key_Minus:
      return RDP_SCANCODE_OEM_MINUS;
    case Qt::Key_Equal:
      return RDP_SCANCODE_OEM_PLUS;
    case Qt::Key_BracketLeft:
      return RDP_SCANCODE_OEM_4;
    case Qt::Key_BracketRight:
      return RDP_SCANCODE_OEM_6;
    case Qt::Key_Backslash:
      return RDP_SCANCODE_OEM_5;
    case Qt::Key_Semicolon:
      return RDP_SCANCODE_OEM_1;
    case Qt::Key_Apostrophe:
      return RDP_SCANCODE_OEM_7;
    case Qt::Key_Comma:
      return RDP_SCANCODE_OEM_COMMA;
    case Qt::Key_Period:
      return RDP_SCANCODE_OEM_PERIOD;
    case Qt::Key_Slash:
      return RDP_SCANCODE_OEM_2;
    case Qt::Key_QuoteLeft:
      return RDP_SCANCODE_OEM_3;
    case Qt::Key_Shift:
      return RDP_SCANCODE_LSHIFT;
    case Qt::Key_Control:
      return RDP_SCANCODE_LCONTROL;
    case Qt::Key_Alt:
      return RDP_SCANCODE_LMENU;
    case Qt::Key_Meta:
      return RDP_SCANCODE_LWIN;
    case Qt::Key_CapsLock:
      return RDP_SCANCODE_CAPSLOCK;
    case Qt::Key_NumLock:
      return RDP_SCANCODE_NUMLOCK;
    case Qt::Key_ScrollLock:
      return RDP_SCANCODE_SCROLLLOCK;
    case Qt::Key_Print:
      return RDP_SCANCODE_PRINTSCREEN;
    case Qt::Key_Pause:
      return RDP_SCANCODE_PAUSE;
    case Qt::Key_Insert:
      return RDP_SCANCODE_INSERT;
    case Qt::Key_Delete:
      return RDP_SCANCODE_DELETE;
    case Qt::Key_Home:
      return RDP_SCANCODE_HOME;
    case Qt::Key_End:
      return RDP_SCANCODE_END;
    case Qt::Key_PageUp:
      return RDP_SCANCODE_PRIOR;
    case Qt::Key_PageDown:
      return RDP_SCANCODE_NEXT;
    case Qt::Key_Left:
      return RDP_SCANCODE_LEFT;
    case Qt::Key_Right:
      return RDP_SCANCODE_RIGHT;
    case Qt::Key_Up:
      return RDP_SCANCODE_UP;
    case Qt::Key_Down:
      return RDP_SCANCODE_DOWN;
    case Qt::Key_Menu:
      return RDP_SCANCODE_APPS;
    default:
      return 0;
  }
}

quint32 scancodeForEvent(QKeyEvent *event) {
  // X11 native scan code is the evdev keycode + 8.  winpr maps that to the
  // virtual key and then to the RDP set-1 scancode, including the E0 flag.
  const quint32 native = static_cast<quint32>(event->nativeScanCode());
  if (native > 8) {
    const DWORD vk = GetVirtualKeyCodeFromKeycode(
        native - 8, WINPR_KEYCODE_TYPE_EVDEV);
    if (vk != 0) {
      const DWORD scancode = GetVirtualScanCodeFromVirtualKeyCode(
          vk, WINPR_KBD_TYPE_IBM_ENHANCED);
      if (scancode != 0) {
        return static_cast<quint32>(scancode);
      }
    }
  }
  return fallbackScancode(event->key());
}

int rdpButtonFor(Qt::MouseButton button) {
  switch (button) {
    case Qt::LeftButton:
      return 1;
    case Qt::RightButton:
      return 2;
    case Qt::MiddleButton:
      return 3;
    default:
      return 0;
  }
}

}  // namespace

#ifndef GL_UNPACK_ROW_LENGTH
#define GL_UNPACK_ROW_LENGTH 0x0CF5
#endif

RdpViewerWidget::RdpViewerWidget(QWidget *parent, ConnectInfo info)
    : QOpenGLWidget(parent), info_(std::move(info)) {
  setMouseTracking(true);
  setFocusPolicy(Qt::StrongFocus);
  setMinimumSize(320, 240);
}

RdpViewerWidget::~RdpViewerWidget() {
  stop();
  cleanupGL();
}

void RdpViewerWidget::restart(const QSize &desktopSize) {
  stop();

  remoteSize_ = QSize();
  pendingRegions_.clear();
  textureWidth_ = 0;
  textureHeight_ = 0;

  client_ = new RdpClient(info_.hostName, info_.rdpPort, info_.rdpUserName,
                          info_.rdpPassword, desktopSize.width(),
                          desktopSize.height(), this);
  connect(client_, &RdpClient::connected, this, &RdpViewerWidget::connected);
  connect(client_, &RdpClient::connectionFailed, this,
          &RdpViewerWidget::connectionFailed);
  connect(client_, &RdpClient::disconnected, this,
          &RdpViewerWidget::disconnected);
  connect(client_, &RdpClient::desktopResized, this,
          &RdpViewerWidget::onDesktopResize);
  connect(client_, &RdpClient::frameUpdated, this,
          &RdpViewerWidget::onFrameRegion);
  client_->startSession();
  update();
}

void RdpViewerWidget::stop() {
  releasePressedKeys();
  if (client_) {
    client_->stopSession();
    delete client_;
    client_ = nullptr;
  }
  pendingRegions_.clear();
  textureWidth_ = 0;
  textureHeight_ = 0;
  remoteSize_ = QSize();
}

void RdpViewerWidget::sendCtrlAltDel() {
  if (client_) {
    client_->sendCtrlAltDel();
  }
}

void RdpViewerWidget::cleanupGL() {
  auto *gl = context();
  if (!gl) {
    return;
  }
  // The base widget also destroys its context, after our members are gone.
  disconnect(gl, &QOpenGLContext::aboutToBeDestroyed, this,
             &RdpViewerWidget::cleanupGL);
  makeCurrent();
  if (texture_ && QOpenGLContext::currentContext() == gl) {
    glDeleteTextures(1, &texture_);
  }
  program_.reset();
  vertexBuffer_.reset();
  texture_ = 0;
  textureWidth_ = 0;
  textureHeight_ = 0;
  pendingRegions_.clear();
  if (QOpenGLContext::currentContext() == gl) {
    doneCurrent();
  }
}

void RdpViewerWidget::initializeGL() {
  initializeOpenGLFunctions();
  // A new context (for example after moving the session to a new window) has
  // no texture yet; force a full upload on the next paint.
  texture_ = 0;
  textureWidth_ = 0;
  textureHeight_ = 0;
  pendingRegions_.clear();
  connect(context(), &QOpenGLContext::aboutToBeDestroyed, this,
          &RdpViewerWidget::cleanupGL);

  program_.reset(new QOpenGLShaderProgram);
  if (!program_->addShaderFromSourceFile(QOpenGLShader::Vertex,
                                         ":/vshader.glsl")) {
    qWarning() << "RDP vertex shader:" << program_->log();
  }
  if (!program_->addShaderFromSourceFile(QOpenGLShader::Fragment,
                                         ":/fshader.glsl")) {
    qWarning() << "RDP fragment shader:" << program_->log();
  }
  if (!program_->link()) {
    qWarning() << "RDP shader link:" << program_->log();
  }

  vertexBuffer_.reset(new QOpenGLBuffer(QOpenGLBuffer::VertexBuffer));
  vertexBuffer_->create();
  vertexBuffer_->bind();
  vertexBuffer_->allocate(kQuad, sizeof(kQuad));
  vertexBuffer_->release();

  glGenTextures(1, &texture_);
  glBindTexture(GL_TEXTURE_2D, texture_);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glBindTexture(GL_TEXTURE_2D, 0);
}

void RdpViewerWidget::ensureTexture() {
  const QSize size = client_ ? client_->framebufferSize() : QSize();
  if (size.isEmpty()) {
    return;
  }
  if (size.width() == textureWidth_ && size.height() == textureHeight_) {
    return;
  }

  textureWidth_ = size.width();
  textureHeight_ = size.height();
  remoteSize_ = size;

  glBindTexture(GL_TEXTURE_2D, texture_);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  // FreeRDP is configured for R,G,B,X bytes, matching GL_RGBA uploads.  The
  // fragment shader forces alpha to 1.
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, textureWidth_, textureHeight_, 0,
               GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

  pendingRegions_.clear();
  pendingRegions_.append(QRect(0, 0, textureWidth_, textureHeight_));
}

void RdpViewerWidget::uploadPendingRegions() {
  if (!client_ || pendingRegions_.isEmpty() || textureWidth_ == 0) {
    return;
  }
  const QVector<QRect> regions = pendingRegions_;
  pendingRegions_.clear();

  QOpenGLContext *glContext = context();
  const bool hasRowLength =
      glContext && (!glContext->isOpenGLES() ||
                    glContext->format().majorVersion() >= 3);

  glBindTexture(GL_TEXTURE_2D, texture_);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);

  client_->withFramebuffer(
      [&](const uchar *data, int stride, int width, int height) {
        if (!data || width != textureWidth_ || height != textureHeight_ ||
            stride < width * 4) {
          return;
        }
        if (hasRowLength) {
          glPixelStorei(GL_UNPACK_ROW_LENGTH, stride / 4);
        }
        for (const QRect &region : regions) {
          const QRect rect = region.intersected(QRect(0, 0, width, height));
          if (rect.isEmpty()) {
            continue;
          }
          const uchar *source =
              data + static_cast<qint64>(rect.y()) * stride +
              static_cast<qint64>(rect.x()) * 4;
          if (hasRowLength) {
            glTexSubImage2D(GL_TEXTURE_2D, 0, rect.x(), rect.y(),
                            rect.width(), rect.height(), GL_RGBA,
                            GL_UNSIGNED_BYTE, source);
          } else {
            // GLES2 has no GL_UNPACK_ROW_LENGTH: repack the region first.
            QByteArray scratch;
            scratch.resize(rect.width() * rect.height() * 4);
            const int rowBytes = rect.width() * 4;
            for (int row = 0; row < rect.height(); ++row) {
              std::memcpy(scratch.data() + row * rowBytes,
                          source + static_cast<qint64>(row) * stride, rowBytes);
            }
            glTexSubImage2D(GL_TEXTURE_2D, 0, rect.x(), rect.y(),
                            rect.width(), rect.height(), GL_RGBA,
                            GL_UNSIGNED_BYTE, scratch.constData());
          }
        }
        if (hasRowLength) {
          glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        }
      });
}

QRect RdpViewerWidget::remoteRect() const {
  if (remoteSize_.isEmpty() || size().isEmpty()) {
    return QRect();
  }
  const qreal scale = qMin(qreal(width()) / remoteSize_.width(),
                           qreal(height()) / remoteSize_.height());
  const int scaledWidth = qRound(remoteSize_.width() * scale);
  const int scaledHeight = qRound(remoteSize_.height() * scale);
  return QRect((width() - scaledWidth) / 2, (height() - scaledHeight) / 2,
               scaledWidth, scaledHeight);
}

QPoint RdpViewerWidget::mapToRemote(const QPoint &pos) const {
  const QRect target = remoteRect();
  const QSize remote = remoteSize();
  if (target.isEmpty() || remote.isEmpty()) {
    return QPoint();
  }
  const qreal scaleX = qreal(remote.width()) / qMax(1, target.width());
  const qreal scaleY = qreal(remote.height()) / qMax(1, target.height());
  const int x = int((pos.x() - target.x()) * scaleX);
  const int y = int((pos.y() - target.y()) * scaleY);
  return QPoint(qBound(0, x, remote.width() - 1),
                qBound(0, y, remote.height() - 1));
}

void RdpViewerWidget::paintGL() {
  glClearColor(0.06f, 0.09f, 0.16f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);

  if (!client_ || !program_) {
    return;
  }
  ensureTexture();
  if (textureWidth_ == 0) {
    return;
  }
  uploadPendingRegions();

  const QRect target = remoteRect();
  if (target.isEmpty()) {
    return;
  }

  // glViewport() works in device pixels with a bottom-left origin.
  const qreal dpr = devicePixelRatioF();
  const int viewportX = qRound(target.x() * dpr);
  const int viewportY = qRound((height() - target.y() - target.height()) * dpr);
  const int viewportW = qRound(target.width() * dpr);
  const int viewportH = qRound(target.height() * dpr);
  glViewport(viewportX, viewportY, viewportW, viewportH);

  program_->bind();
  vertexBuffer_->bind();

  const GLuint position = attributePosition(*program_);
  const GLuint texCoord =
      GLuint(program_->attributeLocation("textureIndex"));
  program_->enableAttributeArray(int(position));
  program_->setAttributeBuffer(int(position), GL_FLOAT, 0, 2,
                               4 * sizeof(GLfloat));
  program_->enableAttributeArray(int(texCoord));
  program_->setAttributeBuffer(int(texCoord), GL_FLOAT, 2 * sizeof(GLfloat), 2,
                               4 * sizeof(GLfloat));

  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, texture_);
  program_->setUniformValue("inputTexture", 0);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

  program_->disableAttributeArray(int(position));
  program_->disableAttributeArray(int(texCoord));
  vertexBuffer_->release();
  program_->release();
}

void RdpViewerWidget::onFrameRegion(const QRect &region) {
  if (region.isEmpty()) {
    return;
  }
  const QSize size = client_ ? client_->framebufferSize() : QSize();
  if (size.isValid() && !size.isEmpty() && size != remoteSize_) {
    remoteSize_ = size;
    textureWidth_ = 0;
    textureHeight_ = 0;
    pendingRegions_.clear();
    emit desktopResized(size);
  }
  for (QRect &pending : pendingRegions_) {
    if (pending.intersects(region)) {
      pending = pending.united(region);
      update();
      return;
    }
  }
  pendingRegions_.append(region);
  update();
}

void RdpViewerWidget::onDesktopResize(const QSize &size) {
  if (!size.isValid() || size.isEmpty()) {
    return;
  }
  remoteSize_ = size;
  textureWidth_ = 0;
  textureHeight_ = 0;
  pendingRegions_.clear();
  update();
  emit desktopResized(size);
}

void RdpViewerWidget::mouseMoveEvent(QMouseEvent *event) {
  if (!client_ || !remoteRect().contains(event->pos())) {
    return;
  }
  const QPoint remote = mapToRemote(event->pos());
  client_->mouseMove(remote.x(), remote.y());
  event->accept();
}

void RdpViewerWidget::mousePressEvent(QMouseEvent *event) {
  setFocus(Qt::MouseFocusReason);
  if (!client_ || !remoteRect().contains(event->pos())) {
    return;
  }
  const int button = rdpButtonFor(event->button());
  if (button == 0) {
    return;
  }
  const QPoint remote = mapToRemote(event->pos());
  client_->mouseMove(remote.x(), remote.y());
  client_->mouseButton(remote.x(), remote.y(), button, true);
  event->accept();
}

void RdpViewerWidget::mouseDoubleClickEvent(QMouseEvent *event) {
  // Qt reports the second click of a double click as MouseButtonDblClick;
  // forward it through the normal press path so RDP sees the second down event.
  mousePressEvent(event);
}

void RdpViewerWidget::mouseReleaseEvent(QMouseEvent *event) {
  if (!client_) {
    return;
  }
  const int button = rdpButtonFor(event->button());
  if (button == 0) {
    return;
  }
  const QPoint remote = mapToRemote(event->pos());
  client_->mouseButton(remote.x(), remote.y(), button, false);
  event->accept();
}

void RdpViewerWidget::wheelEvent(QWheelEvent *event) {
  if (!client_ || !remoteRect().contains(event->pos())) {
    return;
  }
  const int delta = event->angleDelta().y();
  if (delta == 0) {
    return;
  }
  const QPoint remote = mapToRemote(event->pos());
  client_->wheel(remote.x(), remote.y(), delta);
  event->accept();
}

void RdpViewerWidget::keyPressEvent(QKeyEvent *event) {
  if (event->isAutoRepeat()) {
    event->accept();
    return;
  }
  if (!client_) {
    QOpenGLWidget::keyPressEvent(event);
    return;
  }
  const quint32 scancode = scancodeForEvent(event);
  if (scancode == 0) {
    QOpenGLWidget::keyPressEvent(event);
    return;
  }
  pressedKeys_.insert(scancode);
  client_->keyEvent(scancode, true);
  event->accept();
}

void RdpViewerWidget::keyReleaseEvent(QKeyEvent *event) {
  if (event->isAutoRepeat()) {
    event->accept();
    return;
  }
  if (!client_) {
    QOpenGLWidget::keyReleaseEvent(event);
    return;
  }
  const quint32 scancode = scancodeForEvent(event);
  if (scancode == 0) {
    QOpenGLWidget::keyReleaseEvent(event);
    return;
  }
  pressedKeys_.remove(scancode);
  client_->keyEvent(scancode, false);
  event->accept();
}

void RdpViewerWidget::focusOutEvent(QFocusEvent *event) {
  releasePressedKeys();
  QOpenGLWidget::focusOutEvent(event);
}

bool RdpViewerWidget::focusNextPrevChild(bool) {
  // Keep Tab / Shift+Tab inside the remote session.
  return false;
}

void RdpViewerWidget::releasePressedKeys() {
  if (client_) {
    for (quint32 scancode : pressedKeys_) {
      client_->keyEvent(scancode, false);
    }
  }
  pressedKeys_.clear();
}
