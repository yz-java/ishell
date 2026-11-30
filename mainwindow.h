#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QHash>
#include <QIcon>
#include <QMainWindow>
#include <QString>

#include "common.h"
#include "connectinfo.h"

class ConnectManagerUI;
class QAction;
class QCloseEvent;
class QSplitter;
class QToolButton;
#ifdef WIN32
#pragma execution_character_set("utf-8")
#endif

QT_BEGIN_NAMESPACE
namespace Ui {
class MainWindow;
}
QT_END_NAMESPACE

class MainWindow : public QMainWindow {
  Q_OBJECT

 public:
  MainWindow(QWidget *parent = nullptr);
  ~MainWindow();

 protected:
  //组合按键处理
  void keyPressEvent(QKeyEvent *e);
  void closeEvent(QCloseEvent *event) override;

 private slots:
  void openSSHConnect(ConnectInfo connectInfo);

  void openSerialConnect(ConnectInfo connectInfo);

  void openVNCConnect(ConnectInfo connectInfo);

  void openRDPConnect(ConnectInfo connectInfo);

  void openSFTPConnect(ConnectInfo connectInfo);

  void openAssetManager();

 private:
  struct DetachedSessionInfo {
    QString title;
    QIcon icon;
    QString tooltip;
    int index = 0;
    QWidget *window = nullptr;
  };

  Ui::MainWindow *ui;
  ConnectManagerUI *assetSidebar_ = nullptr;
  QSplitter *mainSplitter_ = nullptr;
  QAction *sidebarAction_ = nullptr;
  QToolButton *sidebarToggleButton_ = nullptr;
  int sidebarWidth_ = 280;
  void initUI();
  void openLocalTerminal();
  void closeSessionTab(int index);
  void setSidebarVisible(bool visible);
  void detachSessionPage(QWidget *page, bool fullScreen);
  void redockSessionPage(QWidget *page);
  void toggleSessionFullScreen(QWidget *page);
  void closeDetachedSessionPages();
  void focusSessionPage(QWidget *page);
  void setSessionDetached(QWidget *page, bool detached);
  void setSessionFullScreen(QWidget *page, bool fullScreen);
  QHash<QWidget *, DetachedSessionInfo> detachedSessionPages_;
};
#endif  // MAINWINDOW_H
