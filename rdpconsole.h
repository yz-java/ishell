#ifndef RDPCONSOLE_H
#define RDPCONSOLE_H

#include <QWidget>

#include "connectinfo.h"

class QAction;
class QComboBox;
class QLabel;
class QResizeEvent;
class ConnectionStatusOverlay;
class RdpViewerWidget;

// RDP session content hosted by a main-window tab.  The toolbar exposes the
// per-session operations (reconnect, Ctrl+Alt+Del and desktop size), while the
// connection state card covers the viewer area.
class RdpConsole : public QWidget {
  Q_OBJECT

 public:
  explicit RdpConsole(const ConnectInfo &info, QWidget *parent = nullptr);
  ~RdpConsole() override;

  void focusViewer();
  void setDetached(bool detached);
  void setFullScreen(bool fullScreen);

 signals:
  void closeRequested();
  void detachRequested();
  void redockRequested();
  void fullScreenToggleRequested();

 protected:
  void resizeEvent(QResizeEvent *event) override;
  void showEvent(QShowEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;

 private:
  void buildUi();
  void startSession();
  void setStatus(const QString &text, const QString &color);
  void updateActions();
  QString connectionLabel() const;

  ConnectInfo info_;
  RdpViewerWidget *viewer_ = nullptr;
  ConnectionStatusOverlay *overlay_ = nullptr;
  QLabel *hostLabel_ = nullptr;
  QLabel *statusLabel_ = nullptr;
  QComboBox *resolutionCombo_ = nullptr;
  QAction *reconnectAction_ = nullptr;
  QAction *detachAction_ = nullptr;
  QAction *fullScreenAction_ = nullptr;
  QAction *ctrlAltDelAction_ = nullptr;
  bool detached_ = false;
  bool fullScreen_ = false;
};

#endif  // RDPCONSOLE_H
