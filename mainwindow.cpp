#include "mainwindow.h"

#include <QAction>
#include <QCloseEvent>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHostInfo>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QProcess>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QSignalBlocker>
#include <QSplitter>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <thread>

#include "aboutdialog.h"
#include "connectmanagerui.h"
#include "db/dbutil.h"
#include "localconsole.h"
#include "nativeconsole.h"
#include "serialconsole.h"
#include "sftpdialog.h"
#include "terminal/terminalsettingsdialog.h"
#include "ui_mainwindow.h"
#include "vncconsole.h"
#include "vncviewerwidget.h"
#include "components/messagedialog.h"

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
  // setGeometry 会同时设置位置和大小，窗口框架由窗口管理器贴合可用区域。
  if (QScreen *screen = QGuiApplication::primaryScreen()) {
    setGeometry(screen->availableGeometry());
  }

  QDir().mkpath(Common::workspacePath);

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
  sidebarWidth_ = qBound(
      220, settings.value(QStringLiteral("ui/assetSidebarWidth"), 280).toInt(),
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

    assetSidebar_ =
        new ConnectManagerUI(mainSplitter_, ConnectManagerUI::Mode::Sidebar);
    assetSidebar_->setMinimumWidth(210);
    assetSidebar_->setMaximumWidth(420);
    mainSplitter_->addWidget(assetSidebar_);
    mainSplitter_->addWidget(ui->tabWidget);
    mainSplitter_->setStretchFactor(0, 0);
    mainSplitter_->setStretchFactor(1, 1);
    centralLayout->addWidget(mainSplitter_, 0, 0);

    connect(assetSidebar_, &ConnectManagerUI::openSSHConnect, this,
            &MainWindow::openSSHConnect);
    connect(assetSidebar_, &ConnectManagerUI::openSerialConnect, this,
            &MainWindow::openSerialConnect);
    connect(assetSidebar_, &ConnectManagerUI::openVNCConnect, this,
            &MainWindow::openVNCConnect);
    connect(assetSidebar_, &ConnectManagerUI::openRDPConnect, this,
            &MainWindow::openRDPConnect);
    connect(assetSidebar_, &ConnectManagerUI::openSFTPConnect, this,
            &MainWindow::openSFTPConnect);

    connect(mainSplitter_, &QSplitter::splitterMoved, this, [this](int, int) {
      if (assetSidebar_ && assetSidebar_->isVisible()) {
        sidebarWidth_ = assetSidebar_->width();
      }
    });

    mainSplitter_->setSizes(QList<int>() << sidebarWidth_
                                         << qMax(1, width() - sidebarWidth_));

    QMenu *viewMenu = ui->menubar->addMenu(tr("视图(&V)"));
    sidebarAction_ = viewMenu->addAction(tr("资产侧边栏"));
    sidebarAction_->setCheckable(true);
    sidebarAction_->setChecked(sidebarVisible);
    sidebarAction_->setIcon(QIcon(QStringLiteral(":/icons/sidebar_hide.png")));
    sidebarAction_->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+B")));
    connect(sidebarAction_, &QAction::toggled, this,
            [this](bool checked) { setSidebarVisible(checked); });

    // 页签栏左上角常驻开关：侧边栏隐藏后不用再进菜单。
    // QTabWidget 的 corner widget 内容区比整条 tabBar 略偏下；水平方向
    // 由定宽容器留边，垂直方向在 QSS 里对图标做 6px 的视觉校正。
    QWidget *toggleHost = new QWidget(ui->tabWidget);
    toggleHost->setObjectName(QStringLiteral("sidebarToggleHost"));
    toggleHost->setFixedWidth(40);

    QVBoxLayout *toggleLayout = new QVBoxLayout(toggleHost);
    toggleLayout->setContentsMargins(3, 0, 3, 0);
    toggleLayout->setSpacing(0);

    sidebarToggleButton_ = new QToolButton(toggleHost);
    sidebarToggleButton_->setObjectName(QStringLiteral("sidebarToggleButton"));
    sidebarToggleButton_->setAutoRaise(true);
    sidebarToggleButton_->setIconSize(QSize(24, 24));
    sidebarToggleButton_->setFixedSize(34, 34);
    sidebarToggleButton_->setCursor(Qt::PointingHandCursor);

    toggleLayout->addWidget(sidebarToggleButton_, 0, Qt::AlignHCenter);

    ui->tabWidget->setCornerWidget(toggleHost, Qt::TopLeftCorner);
    connect(sidebarToggleButton_, &QToolButton::clicked, this, [this]() {
      setSidebarVisible(!(assetSidebar_ && assetSidebar_->isVisible()));
    });

    setSidebarVisible(sidebarVisible);
    // initUI 在窗口显示后才会执行，但 splitter 仍要等布局激活才有最终宽度。
    // Qt 5.15 下如果只按创建时的宽度调用 setSizes，侧边栏会被压成一条；
    // 这里在事件循环空闲时再应用一次，确保各 Qt 5 版本表现一致。
    QTimer::singleShot(0, this, [this]() {
      if (assetSidebar_) {
        setSidebarVisible(assetSidebar_->isVisible());
      }
    });
  }

  connect(this, &MainWindow::alertErrorMessageBox, this,
          [=](QString msg) { MessageDialog::warning(this, "错误提示", msg); });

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

  QMenu *helpMenu = ui->menubar->addMenu(tr("帮助(&H)"));
  QAction *aboutAction = helpMenu->addAction(tr("关于 ishell(&A)"));
  aboutAction->setIcon(QIcon(QStringLiteral(":/logo.png")));
  connect(aboutAction, &QAction::triggered, this,
          [this]() { showAboutDialog(this); });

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
  connect(manager, &ConnectManagerUI::openSerialConnect, &dialog,
          [this, &dialog](ConnectInfo info) {
            dialog.accept();
            openSerialConnect(info);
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

  const QIcon toggleIcon(visible ? QStringLiteral(":/icons/sidebar_hide.png")
                                 : QStringLiteral(":/icons/sidebar_show.png"));
  const QString toggleTip = visible ? tr("隐藏资产侧边栏 (Ctrl+Shift+B)")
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
  const int index = ui->tabWidget->addTab(console, QIcon(":/icons/console.png"),
                                          tr("本地终端"));
  ui->tabWidget->setTabToolTip(index, console->shellPath());
  ui->tabWidget->setCurrentIndex(index);
}

void MainWindow::detachVncPage(VncConsole *page, bool fullScreen) {
  if (!page || detachedVncPages_.contains(page)) {
    return;
  }
  const int index = ui->tabWidget->indexOf(page);
  if (index < 0) {
    return;
  }

  DetachedVncInfo info;
  info.title = ui->tabWidget->tabText(index);
  info.icon = ui->tabWidget->tabIcon(index);
  info.tooltip = ui->tabWidget->tabToolTip(index);
  info.index = index;
  const QSize pageSize = page->size();

  ui->tabWidget->removeTab(index);
  if (ui->tabWidget->count() == 0) {
    openLocalTerminal();
  }

  // Only the host is ever a native top-level window. The session page
  // remains a layout-managed child in both modes.
  QWidget *window = new QWidget(nullptr, Qt::Window);
  window->setAttribute(Qt::WA_DeleteOnClose);
  window->setWindowTitle(info.title);
  window->setWindowIcon(info.icon);
  window->resize(pageSize.expandedTo(QSize(900, 640)));
  auto *layout = new QVBoxLayout(window);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(page);
  info.window = window;
  detachedVncPages_.insert(page, info);
  connect(window, &QObject::destroyed, this,
          [this, page]() { detachedVncPages_.remove(page); });

  page->setDetached(true);
  window->installEventFilter(page);
  page->show();
  if (fullScreen) {
    window->showFullScreen();
  } else {
    window->show();
  }
}

void MainWindow::redockVncPage(VncConsole *page) {
  const auto it = detachedVncPages_.find(page);
  if (it == detachedVncPages_.end()) {
    return;
  }
  const DetachedVncInfo info = it.value();
  detachedVncPages_.erase(it);

  QWidget *window = info.window;
  window->removeEventFilter(page);
  // The empty host may be deleted after the current toolbar click. It must
  // not remove a newer registration if the same session is detached again.
  disconnect(window, nullptr, this, nullptr);
  window->hide();
  window->layout()->removeWidget(page);
  page->setDetached(false);
  page->setFullScreen(false);

  const int index =
      ui->tabWidget->insertTab(info.index, page, info.icon, info.title);
  ui->tabWidget->setTabToolTip(index, info.tooltip);
  ui->tabWidget->setCurrentIndex(index);
  window->deleteLater();
  raise();
  activateWindow();
  page->viewer()->setFocus();
}

void MainWindow::toggleVncFullScreen(VncConsole *page) {
  if (!page) {
    return;
  }
  const auto it = detachedVncPages_.constFind(page);
  if (it == detachedVncPages_.constEnd()) {
    detachVncPage(page, true);
    return;
  }
  QWidget *window = it.value().window;
  if (window->isFullScreen()) {
    window->showNormal();
  } else {
    window->showFullScreen();
  }
  page->viewer()->setFocus();
}

void MainWindow::closeDetachedVncPages() {
  const auto pages = detachedVncPages_.values();
  detachedVncPages_.clear();
  for (const DetachedVncInfo &info : pages) {
    delete info.window;
  }
}

void MainWindow::closeEvent(QCloseEvent *event) {
  closeDetachedVncPages();
  QMainWindow::closeEvent(event);
}

void MainWindow::resizeEvent(QResizeEvent *event) {
  QMainWindow::resizeEvent(event);
}

void MainWindow::keyPressEvent(QKeyEvent *e) {}

MainWindow::~MainWindow() {
  closeDetachedVncPages();
  if (assetSidebar_) {
    QSettings().setValue(QStringLiteral("ui/assetSidebarWidth"), sidebarWidth_);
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
  } else if (type == "serial") {
    page->close();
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

void MainWindow::openSerialConnect(ConnectInfo connectInfo) {
  if (connectInfo.serialPortName.trimmed().isEmpty()) {
    MessageDialog::warning(this, "错误", "该连接未配置串口设备");
    return;
  }

  const QString title = connectInfo.name.trimmed().isEmpty()
                            ? connectInfo.serialPortName
                            : connectInfo.name;
  const int count = ui->tabWidget->count();
  SerialConsole *console = new SerialConsole(this, connectInfo);
  connect(console, &SerialConsole::closeRequested, this, [this, console]() {
    const int index = ui->tabWidget->indexOf(console);
    if (index >= 0) {
      on_tabWidget_tabCloseRequested(index);
    }
  });
  ui->tabWidget->insertTab(count, console, QIcon(":/icons/console.png"),
                           title + "-串口");
  ui->tabWidget->setTabToolTip(
      count, QStringLiteral("%1 · %2")
                 .arg(connectInfo.serialPortName)
                 .arg(connectInfo.serialBaudRate));
  ui->tabWidget->setCurrentIndex(count);
  console->setProperty("type", "serial");
}

static void vncErrorCallback(char *msg) {
  mainwindow->alertErrorMessageBox(QString::fromUtf8(msg));
}

void MainWindow::openVNCConnect(ConnectInfo connectInfo) {
  if (connectInfo.hostName.isEmpty() || connectInfo.vncPassword.isEmpty() ||
      connectInfo.vncPort == 0) {
    MessageDialog::warning(this, "错误", "VNC认证配置错误");
    return;
  }

  int count = ui->tabWidget->count();
  VncConsole *page = new VncConsole(connectInfo, ui->tabWidget);
  connect(page, &VncConsole::detachRequested, this,
          [this, page]() { detachVncPage(page, false); });
  connect(page, &VncConsole::redockRequested, this,
          [this, page]() { redockVncPage(page); });
  connect(page, &VncConsole::fullScreenToggleRequested, this,
          [this, page]() { toggleVncFullScreen(page); });

  ui->tabWidget->insertTab(count, page, QIcon(":/icons/desktop.png"),
                           connectInfo.name + "-vnc");
  ui->tabWidget->setTabToolTip(count, connectInfo.hostName);
  ui->tabWidget->setCurrentIndex(count);
  page->viewer()->setFocus(Qt::OtherFocusReason);
}

void MainWindow::openRDPConnect(ConnectInfo connectInfo) {
  if (connectInfo.hostName.isEmpty() || connectInfo.rdpUserName.isEmpty() ||
      connectInfo.rdpPassword.isEmpty() || connectInfo.rdpPort == 0) {
    MessageDialog::warning(this, "错误", "RDP认证配置错误");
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
  connect(sftpDialog, &SftpDialog::closeRequested, this, [this, sftpDialog]() {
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
