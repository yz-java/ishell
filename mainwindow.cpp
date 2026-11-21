#include "mainwindow.h"

#include <QAction>
#include <QDir>
#include <QFile>
#include <QHostInfo>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QProcess>
#include <QPushButton>
#include <QScreen>
#include <QThread>

#include <thread>

#include "db/dbutil.h"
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
  connectManagerUI = new ConnectManagerUI(this);

  ui->tabWidget->setTabPosition(QTabWidget::North);
  ui->tabWidget->setFocusPolicy(Qt::NoFocus);
  ui->tabWidget->insertTab(0, connectManagerUI, QIcon(":/icons/manager.png"),
                           "资产管理");
  ui->tabWidget->setTabToolTip(0, "资产管理");

  ui->tabWidget->setUsesScrollButtons(true);
  //  ui->tabWidget->insertTab(1, new welcomewidget(this),
  //                           QIcon(":/icons/welcome.png"), "欢迎页");
  //  ui->tabWidget->setTabToolTip(1, "欢迎页");
  ui->tabWidget->setTabsClosable(true);
  ui->tabWidget->setCurrentIndex(0);
  mainwindow = this;
  connect(connectManagerUI, SIGNAL(openSSHConnect(ConnectInfo)), this,
          SLOT(openSSHConnect(ConnectInfo)));
  connect(connectManagerUI, SIGNAL(openVNCConnect(ConnectInfo)), this,
          SLOT(openVNCConnect(ConnectInfo)));
  connect(connectManagerUI, SIGNAL(openRDPConnect(ConnectInfo)), this,
          SLOT(openRDPConnect(ConnectInfo)));
  connect(connectManagerUI, SIGNAL(openSFTPConnect(ConnectInfo)), this,
          SLOT(openSFTPConnect(ConnectInfo)));
  connect(this, &MainWindow::alertErrorMessageBox, this,
          [=](QString msg) { QMessageBox::warning(this, "错误提示", msg); });

  QMenu *settingsMenu = ui->menubar->addMenu(tr("设置(&S)"));
  QAction *terminalFontAction = settingsMenu->addAction(tr("终端"));
  connect(terminalFontAction, &QAction::triggered, this, [this]() {
    TerminalSettingsDialog dialog(this);
    dialog.exec();
  });
}

void MainWindow::resizeEvent(QResizeEvent *) {
  this->ui->tabWidget->resize(this->size());
}

void MainWindow::keyPressEvent(QKeyEvent *e) {}

MainWindow::~MainWindow() { delete ui; }

void MainWindow::on_tabWidget_currentChanged(int index) {
  qDebug() << index;
  currentIndex = index;
}

void MainWindow::on_tabWidget_tabCloseRequested(int index) {
  qDebug() << "close ==> " << index;
  if (index == 0) {
    return;
  }
  QString type = ui->tabWidget->widget(index)->property("type").toString();
  if (type == "vnc") {
    QWidget *w = ui->tabWidget->widget(index);
    w->close();
  }
  if (type == "ssh") {
    NativeConsole *console = (NativeConsole *)ui->tabWidget->widget(index);
    console->close();
  }

  if (type == "sftp") {
    SftpDialog *dialog = (SftpDialog *)ui->tabWidget->widget(index);
    dialog->close();
  }

  ui->tabWidget->removeTab(index);
}

void MainWindow::openSSHConnect(ConnectInfo connectInfo) {
  int count = ui->tabWidget->count();
  NativeConsole *console = new NativeConsole(this, &connectInfo);
  // The status card offers a "关闭标签页" action; route it through the same
  // path as the tab close button so the session is torn down exactly once.
  connect(console, &NativeConsole::closeRequested, this, [this, console]() {
    const int index = ui->tabWidget->indexOf(console);
    if (index > 0) {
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
            if (index > 0) {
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