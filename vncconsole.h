#ifndef VNCCONSOLE_H
#define VNCCONSOLE_H

#include <QWidget>

#include "connectinfo.h"

class QAction;
class QEvent;
class QLabel;
class QResizeEvent;
class ConnectionStatusOverlay;
class VncViewerWidget;

// VNC session content hosted by a tab or a separate window. It always remains
// a child widget and retains the same VNC connection when moved.  The toolbar
// exposes reconnect, Ctrl+Alt+Del, detach and full screen; connection state is
// shown on a card covering the viewer.
class VncConsole : public QWidget {
  Q_OBJECT

 public:
  explicit VncConsole(const ConnectInfo &info, QWidget *parent = nullptr);
  ~VncConsole() override;

  VncViewerWidget *viewer() const { return viewer_; }

  void setDetached(bool detached);
  void setFullScreen(bool fullScreen);

 signals:
  void closeRequested();
  void detachRequested();
  void redockRequested();
  void fullScreenToggleRequested();

 protected:
  bool eventFilter(QObject *watched, QEvent *event) override;
  void showEvent(QShowEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;

 private:
  void buildUi();
  void startSession();
  void setStatus(const QString &text, const QString &color);
  void updateActions();
  QString connectionLabel() const;
  void positionOverlay();

  ConnectInfo info_;
  VncViewerWidget *viewer_ = nullptr;
  ConnectionStatusOverlay *overlay_ = nullptr;
  QLabel *statusLabel_ = nullptr;
  QAction *reconnectAction_ = nullptr;
  QAction *detachAction_ = nullptr;
  QAction *fullScreenAction_ = nullptr;
  QAction *ctrlAltDelAction_ = nullptr;
  bool detached_ = false;
  bool fullScreen_ = false;
};

#endif  // VNCCONSOLE_H
