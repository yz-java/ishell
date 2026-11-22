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
class VncConsole;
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
  void resizeEvent(QResizeEvent *);
  //组合按键处理
  void keyPressEvent(QKeyEvent *e);
  void closeEvent(QCloseEvent *event) override;

 signals:
  void alertErrorMessageBox(QString msg);

 private slots:
  void on_tabWidget_currentChanged(int index);

  void on_tabWidget_tabCloseRequested(int index);

  void openSSHConnect(ConnectInfo connectInfo);

  void openSerialConnect(ConnectInfo connectInfo);

  void openVNCConnect(ConnectInfo connectInfo);

  void openRDPConnect(ConnectInfo connectInfo);

  void openSFTPConnect(ConnectInfo connectInfo);

  void openAssetManager();

 private:
  struct DetachedVncInfo {
    QString title;
    QIcon icon;
    QString tooltip;
    int index = 0;
    QWidget *window = nullptr;
  };

  Ui::MainWindow *ui;
  int currentIndex;
  ConnectManagerUI *assetSidebar_ = nullptr;
  QSplitter *mainSplitter_ = nullptr;
  QAction *sidebarAction_ = nullptr;
  QToolButton *sidebarToggleButton_ = nullptr;
  int sidebarWidth_ = 280;
  void initUI();
  void openLocalTerminal();
  void setSidebarVisible(bool visible);
  void detachVncPage(VncConsole *page, bool fullScreen);
  void redockVncPage(VncConsole *page);
  void toggleVncFullScreen(VncConsole *page);
  void closeDetachedVncPages();
  QHash<VncConsole *, DetachedVncInfo> detachedVncPages_;
};
#endif  // MAINWINDOW_H

extern MainWindow *mainwindow;
