#ifndef RDPVIEWERWIDGET_H
#define RDPVIEWERWIDGET_H

#include <QOpenGLBuffer>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLWidget>
#include <QRect>
#include <QSet>
#include <QSize>
#include <QVector>

#include <memory>

#include "connectinfo.h"

class RdpClient;

// GPU-accelerated RDP canvas: FreeRDP's GDI frame buffer is uploaded into a
// single OpenGL texture, only for the regions the server marked dirty.
class RdpViewerWidget : public QOpenGLWidget, protected QOpenGLFunctions {
  Q_OBJECT

 public:
  explicit RdpViewerWidget(QWidget *parent, ConnectInfo info);
  ~RdpViewerWidget() override;

  void restart(const QSize &desktopSize);
  void stop();
  void sendCtrlAltDel();
  void focusViewer() { setFocus(Qt::OtherFocusReason); }

 signals:
  void connected();
  void connectionFailed(const QString &reason, const QString &hint,
                        const QString &detail);
  void disconnected(const QString &reason);
  void desktopResized(const QSize &size);

 protected:
  void initializeGL() override;
  void paintGL() override;
  void mouseMoveEvent(QMouseEvent *event) override;
  void mousePressEvent(QMouseEvent *event) override;
  void mouseDoubleClickEvent(QMouseEvent *event) override;
  void mouseReleaseEvent(QMouseEvent *event) override;
  void wheelEvent(QWheelEvent *event) override;
  void keyPressEvent(QKeyEvent *event) override;
  void keyReleaseEvent(QKeyEvent *event) override;
  void focusOutEvent(QFocusEvent *event) override;
  // Tab / Shift+Tab belong to the remote desktop, not to Qt's focus chain.
  bool focusNextPrevChild(bool next) override;

 private:
  void cleanupGL();
  void ensureTexture();
  void uploadPendingRegions();
  void onFrameRegion(const QRect &region);
  void onDesktopResize(const QSize &size);
  QSize remoteSize() const { return remoteSize_; }
  QRect remoteRect() const;
  QPoint mapToRemote(const QPoint &pos) const;
  void releasePressedKeys();

  ConnectInfo info_;
  RdpClient *client_ = nullptr;

  std::unique_ptr<QOpenGLShaderProgram> program_;
  std::unique_ptr<QOpenGLBuffer> vertexBuffer_;
  GLuint texture_ = 0;
  int textureWidth_ = 0;
  int textureHeight_ = 0;

  QSize remoteSize_;
  QVector<QRect> pendingRegions_;
  QSet<quint32> pressedKeys_;
};

#endif  // RDPVIEWERWIDGET_H
