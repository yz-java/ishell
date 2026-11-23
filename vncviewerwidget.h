#ifndef VNCVIEWERWIDGET_H
#define VNCVIEWERWIDGET_H

#include <QOpenGLBuffer>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLWidget>
#include <QRect>
#include <QSize>
#include <QString>
#include <QVector>

#include <memory>

#include "connectinfo.h"

class VncClient;

// GPU-accelerated RFB viewer: the remote frame lives in a single texture that
// is only patched with the regions the server actually changed.
class VncViewerWidget : public QOpenGLWidget, protected QOpenGLFunctions {
  Q_OBJECT

 public:
  explicit VncViewerWidget(QWidget *parent, ConnectInfo info);
  ~VncViewerWidget() override;

  // Tear down any current session and open a fresh RFB connection.
  void restart();
  void stop();
  // Send Control, Alt and Delete key down/up in sequence to the RFB server.
  void sendCtrlAltDel();

 signals:
  void connected();
  void connectionFailed(const QString &message);
  void disconnected();

 protected:
  void initializeGL() override;
  void paintGL() override;
  void mouseMoveEvent(QMouseEvent *event) override;
  void mousePressEvent(QMouseEvent *event) override;
  void mouseReleaseEvent(QMouseEvent *event) override;
  void wheelEvent(QWheelEvent *event) override;
  void keyPressEvent(QKeyEvent *event) override;
  void keyReleaseEvent(QKeyEvent *event) override;
  void focusOutEvent(QFocusEvent *event) override;
  // Tab/Shift+Tab belong to the remote desktop, not Qt's focus chain.
  bool focusNextPrevChild(bool next) override;
  bool eventFilter(QObject *watched, QEvent *event) override;

 private slots:
  void onScreenSizeChanged(int width, int height);
  void onFrameRegion(const QRect &region);

 private:
  QRect remoteRect() const;
  QPoint mapToRemote(const QPoint &pos) const;
  void cleanupGL();
  void ensureTexture();
  void uploadPendingRegions();
  void updateModifiers(Qt::KeyboardModifiers modifiers);
  void releaseModifiers();
  static bool isModifierKey(int key);
  static quint32 keysymForEvent(QKeyEvent *event);

  ConnectInfo info_;
  VncClient *client_ = nullptr;

  std::unique_ptr<QOpenGLShaderProgram> program_;
  std::unique_ptr<QOpenGLBuffer> vertexBuffer_;
  GLuint texture_ = 0;
  int textureWidth_ = 0;
  int textureHeight_ = 0;

  QSize remoteSize_;
  QVector<QRect> pendingRegions_;
  Qt::KeyboardModifiers modifiers_ = Qt::NoModifier;
  int buttonMask_ = 0;
  // Bumped for every connection attempt so queued signals from a replaced
  // VncClient cannot leak into the new session's state.
  quint64 sessionGeneration_ = 0;
};

#endif  // VNCVIEWERWIDGET_H
