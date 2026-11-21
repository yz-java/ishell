#ifndef VNCCONSOLE_H
#define VNCCONSOLE_H

#include <QWidget>

#include "connectinfo.h"

class QAction;
class QEvent;
class VncViewerWidget;

// VNC session content hosted by a tab or a separate window. It always remains
// a child widget and retains the same VNC connection when moved.
class VncConsole : public QWidget {
  Q_OBJECT

 public:
  explicit VncConsole(const ConnectInfo &info, QWidget *parent = nullptr);
  ~VncConsole() override;

  VncViewerWidget *viewer() const { return viewer_; }

  void setDetached(bool detached);
  void setFullScreen(bool fullScreen);

 signals:
  void detachRequested();
  void redockRequested();
  void fullScreenToggleRequested();

 protected:
  bool eventFilter(QObject *watched, QEvent *event) override;
  void showEvent(QShowEvent *event) override;

 private:
  void updateActions();

  ConnectInfo info_;
  VncViewerWidget *viewer_ = nullptr;
  QAction *detachAction_ = nullptr;
  QAction *fullScreenAction_ = nullptr;
  bool detached_ = false;
  bool fullScreen_ = false;
};

#endif  // VNCCONSOLE_H
