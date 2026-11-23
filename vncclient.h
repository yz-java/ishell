#ifndef VNCCLIENT_H
#define VNCCLIENT_H

#include <atomic>
#include <functional>

#include <QMutex>
#include <QRect>
#include <QSize>
#include <QString>
#include <QThread>
#include <QVector>

#include <rfb/rfbclient.h>

// RFB (VNC) client.
//
// The RFB protocol loop runs in this QThread; every byte sent to the server is
// queued by the GUI thread and written from the RFB loop, so libvncclient is
// only ever touched from one thread.  Received updates are copied region by
// region into an internal frame buffer which the viewer reads under
// withFramebuffer().
class VncClient : public QThread {
  Q_OBJECT

 public:
  explicit VncClient(QString hostName, int port, QString password,
                     QObject *parent = nullptr);
  ~VncClient() override;

  void startSession();
  // Asks the RFB loop to exit and waits for it (safe to call more than once).
  void stop();

  // Thread-safe input (queued and sent by the RFB thread).
  void sendPointerEvent(int x, int y, int buttonMask);
  void sendKeyEvent(quint32 keysym, bool down);

  QSize framebufferSize() const;
  // Runs |fn| with the latest complete frame while holding the frame lock.
  void withFramebuffer(const std::function<void(const uint8_t *, int, int)> &fn);

 signals:
  void connected();
  void connectionFailed(const QString &message);
  // Emitted from the RFB thread when an established session ends on its own
  // (server closed the connection or the network failed).  Intentional stop()
  // calls do not emit it.
  void disconnected();
  void screenSizeChanged(int width, int height);
  void frameRegionUpdated(const QRect &region);
  void clipboardTextReceived(const QString &text);

 private:
  struct InputEvent {
    enum Type { Pointer, Key };
    Type type = Pointer;
    int x = 0;
    int y = 0;
    int buttons = 0;
    quint32 keysym = 0;
    bool down = false;
  };

  void run() override;
  void drainInputQueue();
  void teardown();
  static void configure(rfbClient *client);

  QString hostName_;
  int port_ = 5900;
  QString password_;

  mutable QMutex mutex_;
  QVector<InputEvent> inputQueue_;
  QVector<uint8_t> frame_;
  QSize framebufferSize_;

  std::atomic<bool> running_{false};
  std::atomic<bool> stopRequested_{false};
  rfbClient *client_ = nullptr;
};

#endif  // VNCCLIENT_H
