#ifndef RDPCLIENT_H
#define RDPCLIENT_H

#include <QByteArray>
#include <QMutex>
#include <QRect>
#include <QSize>
#include <QString>
#include <QThread>
#include <QVector>

#include <atomic>
#include <functional>

// FreeRDP client running in a QThread.
//
// The whole FreeRDP session (connect, event loop, frame callbacks and input)
// stays on the worker thread.  The GUI only reads a mutex-protected buffer and
// queues mouse/keyboard events, which keeps libfreerdp single-threaded.
class RdpClient : public QThread {
  Q_OBJECT

 public:
  RdpClient(QString hostName, int port, QString userName, QString password,
            int desktopWidth, int desktopHeight, QObject *parent = nullptr);
  ~RdpClient() override;

  void startSession();
  // Aborts the connect (if in progress), disconnects and waits for the thread.
  void stopSession();

  QSize framebufferSize() const;
  // Raw BGRX/RGBX 32bpp pixels; the stride is in bytes.
  void withFramebuffer(
      const std::function<void(const uchar *data, int stride, int width,
                               int height)> &fn) const;

  // Thread-safe input queue. button: 1=left, 2=right, 3=middle.
  void mouseMove(int x, int y);
  void mouseButton(int x, int y, int button, bool down);
  void wheel(int x, int y, int delta);
  void keyEvent(quint32 scancode, bool down);
  void sendCtrlAltDel();

  // FreeRDP frame callbacks run on the worker thread; do not call them from
  // the GUI thread.
  void handleFrame(const uchar *data, int stride, int width, int height,
                   const QRect &region);
  void handleDesktopResize(const QSize &size);

 signals:
  void connected();
  void connectionFailed(const QString &reason, const QString &hint,
                        const QString &detail);
  void disconnected(const QString &reason);
  void frameUpdated(const QRect &region);
  void desktopResized(const QSize &size);

 protected:
  void run() override;

 private:
  struct InputEvent {
    enum Type { MouseMove, MouseButton, Wheel, Key, CtrlAltDel };
    Type type = MouseMove;
    int x = 0;
    int y = 0;
    int button = 0;
    bool down = false;
    int delta = 0;
    quint32 scancode = 0;
  };

  void enqueue(const InputEvent &event);
  void drainInputQueue();
  QString friendlyError(unsigned int code) const;
  QString lastErrorDetail(unsigned int code) const;

  QString hostName_;
  int port_ = 3389;
  QString userName_;
  QString password_;
  int desktopWidth_ = 1280;
  int desktopHeight_ = 800;

  mutable QMutex frameMutex_;
  QByteArray frame_;
  QSize frameSize_;
  int frameStride_ = 0;

  QMutex inputMutex_;
  QVector<InputEvent> inputQueue_;

  // Context lifetime is guarded so stopSession() never aborts a freed context.
  QMutex contextMutex_;
  void *context_ = nullptr;

  std::atomic<bool> running_{false};
  std::atomic<bool> connected_{false};
};

#endif  // RDPCLIENT_H
