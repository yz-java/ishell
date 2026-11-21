#include "mainwindow.h"

#include <QAction>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QGridLayout>
#include <QHostInfo>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QSignalBlocker>
#include <QSplitter>
#include <QThread>
#include <QToolButton>
#include <QVBoxLayout>

#include <thread>

#include "connectmanagerui.h"
#include "db/dbutil.h"
#include "localconsole.h"
#include "nativeconsole.h"
#include "sftpdialog.h"
#include "terminal/terminalsettingsdialog.h"
#include "ui_mainwindow.h"
#include "vncviewerwidget.h"
extern "C" {
#ifdef XFREE_RDP
//#include "xfreerdp/xfreerdp.h"
#include "xfree-rdp/xfreerdp.h"
#endif
}

MainWindow *mainwindow = NULL;

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent), ui(new Ui::MainWindow) {
  ui->setupUi(this);
  setWindowTitle("ishell");
  setWindowIcon(QIcon(":/logo.png"));
  qDebug() << "main ThreadId is" << QThread::currentThreadId();

  setMinimumSize(800, 600);
  //  setMaximumSize(1280, 720);
  //  setMinimumSize(1920, 1080);

  QDir dir;
  dir.mkdir(Common::workspacePath);

  DBUtil::GetInstance()->init();

  QTimer::singleShot(100, this, [=]() { initUI(); });
}

void MainWindow::initUI() {
  ui->tabWidget->setTabPosition(QTabWidget::North);
  ui->tabWidget->setFocusPolicy(Qt::NoFocus);
  ui->tabWidget->setUsesScrollButtons(true);
  ui->tabWidget->setTabsClosable(true);
  ui->tabWidget->setIconSize(QSize(18, 18));
  if (ui->centralwidget && ui->centralwidget->layout()) {
    ui->centralwidget->layout()->setContentsMargins(0, 0, 0, 0);
    ui->centralwidget->layout()->setSpacing(0);
  }
  mainwindow = this;

  QSettings settings;
  sidebarWidth_ =
      qBound(220, settings.value(QStringLiteral("ui/assetSidebarWidth"), 280)
                       .toInt(),
             420);
  const bool sidebarVisible =
      settings.value(QStringLiteral("ui/assetSidebarVisible"), true).toBool();

  QGridLayout *centralLayout =
      qobject_cast<QGridLayout *>(ui->centralwidget->layout());
  if (centralLayout) {
    centralLayout->removeWidget(ui->tabWidget);

    mainSplitter_ = new QSplitter(Qt::Horizontal, ui->centralwidget);
    mainSplitter_->setObjectName(QStringLiteral("mainSplitter"));
    mainSplitter_->setChildrenCollapsible(false);
    mainSplitter_->setHandleWidth(1);

    assetSidebar_ = new ConnectManagerUI(
        mainSplitter_, ConnectManagerUI::Mode::Sidebar);
    assetSidebar_->setMinimumWidth(210);
    assetSidebar_->setMaximumWidth(420);
    mainSplitter_->addWidget(assetSidebar_);
    mainSplitter_->addWidget(ui->tabWidget);
    mainSplitter_->setStretchFactor(0, 0);
    mainSplitter_->setStretchFactor(1, 1);
    centralLayout->addWidget(mainSplitter_, 0, 0);

    connect(assetSidebar_, &ConnectManagerUI::openSSHConnect, this,
            &MainWindow::openSSHConnect);
    connect(assetSidebar_, &ConnectManagerUI::openVNCConnect, this,
            &MainWindow::openVNCConnect);
    connect(assetSidebar_, &ConnectManagerUI::openRDPConnect, this,
            &MainWindow::openRDPConnect);
    connect(assetSidebar_, &ConnectManagerUI::openSFTPConnect, this,
            &MainWindow::openSFTPConnect);

    connect(assetSidebar_, &ConnectManagerUI::hideSidebarRequested, this,
            [this]() { setSidebarVisible(false); });

    connect(mainSplitter_, &QSplitter::splitterMoved, this, [this](int, int) {
      if (assetSidebar_ && assetSidebar_->isVisible()) {
        sidebarWidth_ = assetSidebar_->width();
      }
    });

    mainSplitter_->setSizes(QList<int>()
                            << sidebarWidth_
                            << qMax(1, width() - sidebarWidth_));

    QMenu *viewMenu = ui->menubar->addMenu(tr("视图(&V)"));
    sidebarAction_ = viewMenu->addAction(tr("资产侧边栏"));
    sidebarAction_->setCheckable(true);
    sidebarAction_->setChecked(sidebarVisible);
    sidebarAction_->setIcon(QIcon(QStringLiteral(":/icons/sidebar_hide.png")));
    sidebarAction_->setShortcut(
        QKeySequence(QStringLiteral("Ctrl+Shift+B")));
    connect(sidebarAction_, &QAction::toggled, this,
            [this](bool checked) { setSidebarVisible(checked); });

    // 页签栏右上角常驻开关：侧边栏隐藏后不用再进菜单。
    sidebarToggleButton_ = new QToolButton(ui->tabWidget);
    sidebarToggleButton_->setObjectName(QStringLiteral("sidebarToggleButton"));
    sidebarToggleButton_->setAutoRaise(true);
    sidebarToggleButton_->setIconSize(QSize(18, 18));
    sidebarToggleButton_->setFixedSize(28, 28);
    sidebarToggleButton_->setCursor(Qt::PointingHandCursor);
    ui->tabWidget->setCornerWidget(sidebarToggleButton_, Qt::TopRightCorner);
    connect(sidebarToggleButton_, &QToolButton::clicked, this, [this]() {
      setSidebarVisible(!(assetSidebar_ && assetSidebar_->isVisible()));
    });

    setSidebarVisible(sidebarVisible);
  }

  connect(this, &MainWindow::alertErrorMessageBox, this,
          [=](QString msg) { QMessageBox::warning(this, "错误提示", msg); });

  QMenu *settingsMenu = ui->menubar->addMenu(tr("设置(&S)"));
  QAction *assetManagerAction = settingsMenu->addAction(tr("资产管理..."));
  assetManagerAction->setIcon(QIcon(QStringLiteral(":/icons/manager.png")));
  connect(assetManagerAction, &QAction::triggered, this,
          &MainWindow::openAssetManager);
  settingsMenu->addSeparator();
  QAction *newTerminalAction = settingsMenu->addAction(tr("新建本地终端"));
  newTerminalAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+T")));
  newTerminalAction->setIcon(QIcon(QStringLiteral(":/icons/console.png")));
  connect(newTerminalAction, &QAction::triggered, this,
          &MainWindow::openLocalTerminal);
  QAction *terminalFontAction = settingsMenu->addAction(tr("终端设置"));
  terminalFontAction->setIcon(QIcon(QStringLiteral(":/icons/settings.png")));
  connect(terminalFontAction, &QAction::triggered, this, [this]() {
    TerminalSettingsDialog dialog(this);
    dialog.exec();
  });

  // 默认页：根据操作系统打开本机默认命令行。
  openLocalTerminal();
}

void MainWindow::openAssetManager() {
  QDialog dialog(this);
  dialog.setWindowTitle(tr("资产管理"));
  dialog.setWindowIcon(QIcon(":/icons/manager.png"));
  dialog.resize(980, 660);
  dialog.setMinimumSize(780, 520);

  QVBoxLayout *layout = new QVBoxLayout(&dialog);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  ConnectManagerUI *manager = new ConnectManagerUI(&dialog);
  layout->addWidget(manager);

  connect(manager, &ConnectManagerUI::openSSHConnect, &dialog,
          [this, &dialog](ConnectInfo info) {
            dialog.accept();
            openSSHConnect(info);
          });
  connect(manager, &ConnectManagerUI::openVNCConnect, &dialog,
          [this, &dialog](ConnectInfo info) {
            dialog.accept();
            openVNCConnect(info);
          });
  connect(manager, &ConnectManagerUI::openRDPConnect, &dialog,
          [this, &dialog](ConnectInfo info) {
            dialog.accept();
            openRDPConnect(info);
          });
  connect(manager, &ConnectManagerUI::openSFTPConnect, &dialog,
          [this, &dialog](ConnectInfo info) {
            dialog.accept();
            openSFTPConnect(info);
          });

  dialog.exec();
  if (assetSidebar_) {
    assetSidebar_->refreshAssets();
  }
}

void MainWindow::setSidebarVisible(bool visible) {
  if (!assetSidebar_ || !mainSplitter_) {
    return;
  }
  if (visible) {
    assetSidebar_->show();
    mainSplitter_->setSizes(QList<int>()
                            << sidebarWidth_
                            << qMax(1, mainSplitter_->width() - sidebarWidth_));
  } else {
    // 初始隐藏时窗口还没完成布局，不要把默认宽度覆盖掉。
    const int currentWidth = assetSidebar_->width();
    if (assetSidebar_->isVisible() && currentWidth >= 100) {
      sidebarWidth_ = currentWidth;
    }
    assetSidebar_->hide();
  }
  if (sidebarAction_ && sidebarAction_->isChecked() != visible) {
    QSignalBlocker blocker(sidebarAction_);
    sidebarAction_->setChecked(visible);
  }

  const QIcon toggleIcon(
      visible ? QStringLiteral(":/icons/sidebar_hide.png")
              : QStringLiteral(":/icons/sidebar_show.png"));
  const QString toggleTip =
      visible ? tr("隐藏资产侧边栏 (Ctrl+Shift+B)")
              : tr("显示资产侧边栏 (Ctrl+Shift+B)");
  if (sidebarToggleButton_) {
    sidebarToggleButton_->setIcon(toggleIcon);
    sidebarToggleButton_->setToolTip(toggleTip);
  }
  if (sidebarAction_) {
    sidebarAction_->setIcon(toggleIcon);
  }

  QSettings().setValue(QStringLiteral("ui/assetSidebarVisible"), visible);
}

void MainWindow::openLocalTerminal() {
  LocalConsole *console = new LocalConsole(this);
  const int index = ui->tabWidget->addTab(
      console, QIcon(":/icons/console.png"), tr("本地终端"));
  ui->tabWidget->setTabToolTip(index, console->shellPath());
  ui->tabWidget->setCurrentIndex(index);
}

void MainWindow::resizeEvent(QResizeEvent *event) {
  QMainWindow::resizeEvent(event);
}

void MainWindow::keyPressEvent(QKeyEvent *e) {}

MainWindow::~MainWindow() {
  if (assetSidebar_) {
    QSettings().setValue(QStringLiteral("ui/assetSidebarWidth"),
                         sidebarWidth_);
  }
  delete ui;
}

void MainWindow::on_tabWidget_currentChanged(int index) {
  qDebug() << index;
  currentIndex = index;
}

void MainWindow::on_tabWidget_tabCloseRequested(int index) {
  qDebug() << "close ==> " << index;
  if (index < 0 || index >= ui->tabWidget->count()) {
    return;
  }

  QWidget *page = ui->tabWidget->widget(index);
  const QString type = page->property("type").toString();
  if (type == "vnc") {
    page->close();
  } else if (type == "ssh") {
    static_cast<NativeConsole *>(page)->close();
  } else if (type == "sftp") {
    static_cast<SftpDialog *>(page)->close();
  } else if (type == "local") {
    page->close();
  }

  ui->tabWidget->removeTab(index);

  // 所有页签都关掉后回到默认页，而不是留下一个空窗口。
  if (ui->tabWidget->count() == 0) {
    openLocalTerminal();
  }
}

void MainWindow::openSSHConnect(ConnectInfo connectInfo) {
  int count = ui->tabWidget->count();
  NativeConsole *console = new NativeConsole(this, &connectInfo);
  // The status card offers a "关闭标签页" action; route it through the same
  // path as the tab close button so the session is torn down exactly once.
  connect(console, &NativeConsole::closeRequested, this, [this, console]() {
    const int index = ui->tabWidget->indexOf(console);
    if (index >= 0) {
      on_tabWidget_tabCloseRequested(index);
    }
  });
  ui->tabWidget->insertTab(count, console, QIcon(":/icons/console.png"),
                           connectInfo.name + "-ssh");

  ui->tabWidget->setTabToolTip(count, connectInfo.hostName);
  ui->tabWidget->setCurrentIndex(count);
  ui->tabWidget->widget(count)->setProperty("type", "ssh");
}

static void vncErrorCallback(char *msg) {
  mainwindow->alertErrorMessageBox(QString::fromUtf8(msg));
}

void MainWindow::openVNCConnect(ConnectInfo connectInfo) {
  if (connectInfo.hostName.isEmpty() || connectInfo.vncPassword.isEmpty() ||
      connectInfo.vncPort == 0) {
    QMessageBox::warning(this, "错误", "VNC认证配置错误");
    return;
  }
  int count = ui->tabWidget->count();
  QWidget *w = new QWidget(ui->tabWidget);
  w->setStyleSheet("background-color: rgb(51, 51, 51);");
  QHBoxLayout *centralLayout = new QHBoxLayout(w);
  centralLayout->setContentsMargins(0, 0, 0, 0);
  centralLayout->setSpacing(0);
  VncViewerWidget *viewerWidget = new VncViewerWidget(w, connectInfo);
  viewerWidget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  centralLayout->addWidget(viewerWidget);
  w->setLayout(centralLayout);
  w->installEventFilter(viewerWidget);
  ui->tabWidget->insertTab(count, w, QIcon(":/icons/desktop.png"),
                           connectInfo.name + "-vnc");
  viewerWidget->setFocus();
  ui->tabWidget->setTabToolTip(count, connectInfo.hostName);
  ui->tabWidget->setCurrentIndex(count);
  ui->tabWidget->widget(count)->setProperty("type", "vnc");
}

void MainWindow::openRDPConnect(ConnectInfo connectInfo) {
  if (connectInfo.hostName.isEmpty() || connectInfo.rdpUserName.isEmpty() ||
      connectInfo.rdpPassword.isEmpty() || connectInfo.rdpPort == 0) {
    QMessageBox::warning(this, "错误", "RDP认证配置错误");
    return;
  }
  std::thread t([=]() {
    QHostInfo info = QHostInfo::fromName(connectInfo.hostName);
    QString hostName = info.addresses().first().toString();
    std::string host_name = hostName.toStdString();
    char *host = (char *)host_name.data();
    std::string userName = connectInfo.rdpUserName.toStdString();
    char *un = (char *)userName.data();
    std::string password = connectInfo.rdpPassword.toStdString();
    char *pwd = (char *)password.data();
    int port = connectInfo.rdpPort;
#ifdef XFREE_RDP
    openRDPViewer(host, un, pwd, port, vncErrorCallback);
#endif
  });
  t.detach();
}

void MainWindow::openSFTPConnect(ConnectInfo connectInfo) {
  SftpDialog *sftpDialog = new SftpDialog(this, connectInfo);
  connect(sftpDialog, &SftpDialog::closeRequested, this,
          [this, sftpDialog]() {
            const int index = ui->tabWidget->indexOf(sftpDialog);
            if (index >= 0) {
              on_tabWidget_tabCloseRequested(index);
            }
          });
  sftpDialog->setProperty("type", "sftp");
  //  sftpDialog->show();
  int count = ui->tabWidget->count();
  ui->tabWidget->insertTab(count, sftpDialog, QIcon(":/icons/folder.png"),
                           connectInfo.name + "-文件管理");
  ui->tabWidget->setTabToolTip(count, connectInfo.name + "-文件管理");
  ui->tabWidget->setCurrentIndex(count);
}