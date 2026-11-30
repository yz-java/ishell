#include "vncviewerwidget.h"

#include <QByteArray>
#include <QClipboard>
#include <QDebug>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QWheelEvent>

#include <rfb/keysym.h>

#include <cmath>
#include <cstring>

#include "vncclient.h"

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

}  // namespace

#ifndef GL_UNPACK_ROW_LENGTH
#define GL_UNPACK_ROW_LENGTH 0x0CF5
#endif

VncViewerWidget::VncViewerWidget(QWidget *parent, ConnectInfo info)
    : QOpenGLWidget(parent), info_(std::move(info)) {
  setMouseTracking(true);
  setFocusPolicy(Qt::StrongFocus);
}

void VncViewerWidget::restart() {
  // Invalidate queued signals from the previous client before tearing it down.
  ++sessionGeneration_;
  stop();

  remoteSize_ = QSize();
  pendingRegions_.clear();
  textureWidth_ = 0;
  textureHeight_ = 0;
  buttonMask_ = 0;
  modifiers_ = Qt::NoModifier;

  const quint64 generation = sessionGeneration_;
  client_ =
      new VncClient(info_.hostName, info_.vncPort, info_.vncPassword, this);
  connect(client_, &VncClient::connected, this, [this, generation]() {
    if (generation == sessionGeneration_) {
      emit connected();
    }
  });
  connect(client_, &VncClient::connectionFailed, this,
          [this, generation](const QString &message) {
            if (generation == sessionGeneration_) {
              emit connectionFailed(message);
            }
          });
  connect(client_, &VncClient::disconnected, this, [this, generation]() {
    if (generation == sessionGeneration_) {
      emit disconnected();
    }
  });
  connect(client_, &VncClient::screenSizeChanged, this,
          [this, generation](int width, int height) {
            if (generation == sessionGeneration_) {
              onScreenSizeChanged(width, height);
            }
          });
  connect(client_, &VncClient::frameRegionUpdated, this,
          [this, generation](const QRect &region) {
            if (generation == sessionGeneration_) {
              onFrameRegion(region);
            }
          });
  connect(client_, &VncClient::clipboardTextReceived, this,
          [](const QString &text) { QGuiApplication::clipboard()->setText(text); });
  client_->startSession();
  update();
}

void VncViewerWidget::stop() {
  releaseModifiers();
  if (client_) {
    client_->stop();
    delete client_;
    client_ = nullptr;
  }
  pendingRegions_.clear();
  textureWidth_ = 0;
  textureHeight_ = 0;
  remoteSize_ = QSize();
}

void VncViewerWidget::sendCtrlAltDel() {
  if (!client_) {
    return;
  }
  const quint32 keys[] = {XK_Control_L, XK_Alt_L, XK_Delete};
  for (quint32 key : keys) {
    client_->sendKeyEvent(key, true);
  }
  for (int i = 2; i >= 0; --i) {
    client_->sendKeyEvent(keys[i], false);
  }
}

VncViewerWidget::~VncViewerWidget() {
  stop();
  cleanupGL();
}

void VncViewerWidget::cleanupGL() {
  auto *gl = context();
  if (!gl) {
    return;
  }
  // The base widget also destroys its context, after our members are gone.
  disconnect(gl, &QOpenGLContext::aboutToBeDestroyed, this,
             &VncViewerWidget::cleanupGL);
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

void VncViewerWidget::initializeGL() {
  initializeOpenGLFunctions();
  connect(context(), &QOpenGLContext::aboutToBeDestroyed, this,
          &VncViewerWidget::cleanupGL);

  program_.reset(new QOpenGLShaderProgram);
  if (!program_->addShaderFromSourceFile(QOpenGLShader::Vertex,
                                         ":/vshader.glsl")) {
    qWarning() << "VNC vertex shader:" << program_->log();
  }
  if (!program_->addShaderFromSourceFile(QOpenGLShader::Fragment,
                                         ":/fshader.glsl")) {
    qWarning() << "VNC fragment shader:" << program_->log();
  }
  if (!program_->link()) {
    qWarning() << "VNC shader link:" << program_->log();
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

void VncViewerWidget::ensureTexture() {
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
  // Pixels arrive as 32bpp R,G,B,0 which matches GL_RGBA byte order.
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, textureWidth_, textureHeight_, 0,
               GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

  pendingRegions_.clear();
  pendingRegions_.append(QRect(0, 0, textureWidth_, textureHeight_));
}

void VncViewerWidget::uploadPendingRegions() {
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

  client_->withFramebuffer([&](const uint8_t *data, int width, int height) {
    if (!data || width != textureWidth_ || height != textureHeight_) {
      return;
    }
    if (hasRowLength) {
      glPixelStorei(GL_UNPACK_ROW_LENGTH, width);
    }
    for (const QRect &region : regions) {
      const QRect rect = region.intersected(QRect(0, 0, width, height));
      if (rect.isEmpty()) {
        continue;
      }
      const uint8_t *source =
          data + size_t(rect.y()) * size_t(width) * 4 + size_t(rect.x()) * 4;
      if (hasRowLength) {
        glTexSubImage2D(GL_TEXTURE_2D, 0, rect.x(), rect.y(), rect.width(),
                        rect.height(), GL_RGBA, GL_UNSIGNED_BYTE, source);
      } else {
        // GLES2 has no GL_UNPACK_ROW_LENGTH: repack the region first.
        QByteArray scratch;
        scratch.resize(rect.width() * rect.height() * 4);
        const size_t rowBytes = size_t(rect.width()) * 4;
        for (int row = 0; row < rect.height(); ++row) {
          std::memcpy(scratch.data() + size_t(row) * rowBytes,
                      source + size_t(row) * size_t(width) * 4, rowBytes);
        }
        glTexSubImage2D(GL_TEXTURE_2D, 0, rect.x(), rect.y(), rect.width(),
                        rect.height(), GL_RGBA, GL_UNSIGNED_BYTE,
                        scratch.constData());
      }
    }
    if (hasRowLength) {
      glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    }
  });
}

QRect VncViewerWidget::remoteRect() const {
  if (remoteSize_.isEmpty()) {
    return rect();
  }
  const qreal scale = qMin(qreal(width()) / remoteSize_.width(),
                           qreal(height()) / remoteSize_.height());
  const int scaledWidth = qRound(remoteSize_.width() * scale);
  const int scaledHeight = qRound(remoteSize_.height() * scale);
  return QRect((width() - scaledWidth) / 2, (height() - scaledHeight) / 2,
               scaledWidth, scaledHeight);
}

void VncViewerWidget::paintGL() {
  glClearColor(0.12f, 0.13f, 0.14f, 1.0f);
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

void VncViewerWidget::onScreenSizeChanged(int width, int height) {
  remoteSize_ = QSize(width, height);
  textureWidth_ = 0;  // force the texture to be recreated on the next paint
  textureHeight_ = 0;
  update();
}

void VncViewerWidget::onFrameRegion(const QRect &region) {
  if (region.isEmpty()) {
    return;
  }
  // Merge with the previous region when they overlap, to keep the number of
  // glTexSubImage2D() calls low for chatty servers.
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

QPoint VncViewerWidget::mapToRemote(const QPoint &pos) const {
  const QRect target = remoteRect();
  if (target.isEmpty() || remoteSize_.isEmpty()) {
    return QPoint(0, 0);
  }
  const qreal scaleX = qreal(remoteSize_.width()) / qMax(1, target.width());
  const qreal scaleY = qreal(remoteSize_.height()) / qMax(1, target.height());
  const int x = int((pos.x() - target.x()) * scaleX);
  const int y = int((pos.y() - target.y()) * scaleY);
  return QPoint(qBound(0, x, remoteSize_.width() - 1),
                qBound(0, y, remoteSize_.height() - 1));
}

void VncViewerWidget::mouseMoveEvent(QMouseEvent *event) {
  if (!client_) {
    return;
  }
  const QPoint pos = mapToRemote(event->pos());
  client_->sendPointerEvent(pos.x(), pos.y(), buttonMask_);
  event->accept();
}

void VncViewerWidget::mousePressEvent(QMouseEvent *event) {
  setFocus(Qt::MouseFocusReason);
  switch (event->button()) {
    case Qt::LeftButton:
      buttonMask_ |= 0x01;
      break;
    case Qt::MiddleButton:
      buttonMask_ |= 0x02;
      break;
    case Qt::RightButton:
      buttonMask_ |= 0x04;
      break;
    default:
      break;
  }
  if (client_) {
    const QPoint pos = mapToRemote(event->pos());
    client_->sendPointerEvent(pos.x(), pos.y(), buttonMask_);
  }
  event->accept();
}

void VncViewerWidget::mouseReleaseEvent(QMouseEvent *event) {
  switch (event->button()) {
    case Qt::LeftButton:
      buttonMask_ &= ~0x01;
      break;
    case Qt::MiddleButton:
      buttonMask_ &= ~0x02;
      break;
    case Qt::RightButton:
      buttonMask_ &= ~0x04;
      break;
    default:
      break;
  }
  if (client_) {
    const QPoint pos = mapToRemote(event->pos());
    client_->sendPointerEvent(pos.x(), pos.y(), buttonMask_);
  }
  event->accept();
}

void VncViewerWidget::wheelEvent(QWheelEvent *event) {
  if (!client_) {
    return;
  }
  int steps = event->angleDelta().y() / 120;
  if (steps == 0 && !event->pixelDelta().isNull()) {
    steps = event->pixelDelta().y() > 0 ? 1 : -1;
  }
  if (steps == 0) {
    return;
  }

  const QPoint pos = mapToRemote(event->pos());
  const int wheelMask = steps > 0 ? rfbWheelUpMask : rfbWheelDownMask;
  for (int i = 0; i < qAbs(steps); ++i) {
    client_->sendPointerEvent(pos.x(), pos.y(), buttonMask_ | wheelMask);
    client_->sendPointerEvent(pos.x(), pos.y(), buttonMask_);
  }
  event->accept();
}

bool VncViewerWidget::isModifierKey(int key) {
  switch (key) {
    case Qt::Key_Shift:
    case Qt::Key_Control:
    case Qt::Key_Alt:
    case Qt::Key_Meta:
    case Qt::Key_AltGr:
      return true;
    default:
      return false;
  }
}

quint32 VncViewerWidget::keysymForEvent(QKeyEvent *event) {
  switch (event->key()) {
    case Qt::Key_Backspace:
      return XK_BackSpace;
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
      return XK_Tab;
    case Qt::Key_Return:
    case Qt::Key_Enter:
      return XK_Return;
    case Qt::Key_Escape:
      return XK_Escape;
    case Qt::Key_Delete:
      return XK_Delete;
    case Qt::Key_Insert:
      return XK_Insert;
    case Qt::Key_Home:
      return XK_Home;
    case Qt::Key_End:
      return XK_End;
    case Qt::Key_PageUp:
      return XK_Prior;
    case Qt::Key_PageDown:
      return XK_Next;
    case Qt::Key_Left:
      return XK_Left;
    case Qt::Key_Right:
      return XK_Right;
    case Qt::Key_Up:
      return XK_Up;
    case Qt::Key_Down:
      return XK_Down;
    case Qt::Key_CapsLock:
      return XK_Caps_Lock;
    case Qt::Key_Shift:
      return XK_Shift_L;
    case Qt::Key_Control:
      return XK_Control_L;
    case Qt::Key_Alt:
      return XK_Alt_L;
    case Qt::Key_Meta:
      return XK_Super_L;
    default:
      break;
  }

  if (event->key() >= Qt::Key_F1 && event->key() <= Qt::Key_F12) {
    return quint32(XK_F1 + (event->key() - Qt::Key_F1));
  }

  const QString text = event->text();
  if (!text.isEmpty()) {
    const uint code = text.at(0).unicode();
    if (code >= 0x20 && code <= 0x7e) {
      return code;  // Latin-1 keysyms match the code point
    }
    if (code >= 0xa0) {
      return 0x01000000u + code;  // Unicode keysym
    }
    // Ctrl+letter arrives as a control character; fall back to the letter.
    if (code < 0x20 && event->key() >= Qt::Key_A && event->key() <= Qt::Key_Z) {
      return quint32('a' + (event->key() - Qt::Key_A));
    }
  }
  return 0;
}

void VncViewerWidget::updateModifiers(Qt::KeyboardModifiers modifiers) {
  if (!client_ || modifiers == modifiers_) {
    return;
  }
  struct ModifierKeysym {
    Qt::KeyboardModifier modifier;
    quint32 keysym;
  };
  static const ModifierKeysym kModifiers[] = {
      {Qt::ShiftModifier, XK_Shift_L},
      {Qt::ControlModifier, XK_Control_L},
      {Qt::AltModifier, XK_Alt_L},
      {Qt::MetaModifier, XK_Super_L},
  };
  for (const ModifierKeysym &entry : kModifiers) {
    const bool wasDown = modifiers_.testFlag(entry.modifier);
    const bool isDown = modifiers.testFlag(entry.modifier);
    if (wasDown != isDown) {
      client_->sendKeyEvent(entry.keysym, isDown);
    }
  }
  modifiers_ = modifiers;
}

void VncViewerWidget::releaseModifiers() {
  if (!client_) {
    modifiers_ = Qt::NoModifier;
    return;
  }
  if (modifiers_.testFlag(Qt::ShiftModifier)) {
    client_->sendKeyEvent(XK_Shift_L, false);
  }
  if (modifiers_.testFlag(Qt::ControlModifier)) {
    client_->sendKeyEvent(XK_Control_L, false);
  }
  if (modifiers_.testFlag(Qt::AltModifier)) {
    client_->sendKeyEvent(XK_Alt_L, false);
  }
  if (modifiers_.testFlag(Qt::MetaModifier)) {
    client_->sendKeyEvent(XK_Super_L, false);
  }
  modifiers_ = Qt::NoModifier;

  if (buttonMask_ != 0) {
    buttonMask_ = 0;
    client_->sendPointerEvent(0, 0, 0);
  }
}

void VncViewerWidget::keyPressEvent(QKeyEvent *event) {
  if (event->isAutoRepeat()) {  // the server repeats keys by itself
    event->accept();
    return;
  }
  if (isModifierKey(event->key())) {
    updateModifiers(event->modifiers());
    event->accept();
    return;
  }
  updateModifiers(event->modifiers());
  const quint32 keysym = keysymForEvent(event);
  if (client_ && keysym != 0) {
    client_->sendKeyEvent(keysym, true);
  }
  event->accept();
}

void VncViewerWidget::keyReleaseEvent(QKeyEvent *event) {
  if (event->isAutoRepeat()) {
    event->accept();
    return;
  }
  if (!isModifierKey(event->key())) {
    const quint32 keysym = keysymForEvent(event);
    if (client_ && keysym != 0) {
      client_->sendKeyEvent(keysym, false);
    }
  }
  updateModifiers(event->modifiers());
  event->accept();
}

void VncViewerWidget::focusOutEvent(QFocusEvent *event) {
  releaseModifiers();
  QOpenGLWidget::focusOutEvent(event);
}

bool VncViewerWidget::focusNextPrevChild(bool next) {
  Q_UNUSED(next);
  return false;
}

bool VncViewerWidget::eventFilter(QObject *watched, QEvent *event) {
  if (event->type() == QEvent::Close && client_) {
    client_->stop();
  }
  return QOpenGLWidget::eventFilter(watched, event);
}
