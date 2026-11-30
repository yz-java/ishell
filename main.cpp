#ifdef _WIN32
// winsock2.h 必须先于 windows.h 引入，否则会拉到旧版 winsock.h 造成冲突。
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#endif

#include <QApplication>

#include "apptheme.h"
#include "appversion.h"
#include "mainwindow.h"
#include "components/messagedialog.h"

int main(int argc, char *argv[]) {
  // 高 DPI 缩放必须在 QApplication 构造之前设置，构造之后再设不生效。
  // 缺了这两项时 Qt 只把进程标记为 DPI 感知（窗口 DPI 比如 168），却不按
  // 缩放比例放大字体和控件，于是 175% 缩放的屏幕上整个界面会异常小。
  QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
  QCoreApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);

  //  qputenv("QT_IM_MODULE", QByteArray("qtvirtualkeyboard"));
  QApplication a(argc, argv);
  // 主题要在最早的错误提示之前应用，启动失败时弹窗也能使用统一风格。
  applyAppTheme(a);

#ifdef _WIN32
  // SSH/SFTP 走的是裸 socket()，不经过 Qt 的 socket 封装，因此进程必须自己
  // 初始化 Winsock。缺少这一步时 socket() 会返回 INVALID_SOCKET，错误码为
  // 10093 (WSANOTINITIALISED)，表现为“Winsock 错误 10093”。
  WSADATA wsaData;
  const int wsaResult = WSAStartup(MAKEWORD(2, 2), &wsaData);
  if (wsaResult != 0) {
    MessageDialog::critical(
        nullptr, QStringLiteral("ishell 启动失败"),
        QStringLiteral("无法初始化网络子系统（Winsock 错误 %1），"
                       "SSH/SFTP 连接将不可用。")
            .arg(wsaResult));
    return 1;
  }
#endif

  // 统一 QSettings 的存储位置（终端设置、文件管理传输方式等）。
  QCoreApplication::setOrganizationName(QStringLiteral("ishell"));
  QCoreApplication::setApplicationName(QStringLiteral("ishell"));
  QCoreApplication::setApplicationVersion(QStringLiteral(ISHELL_VERSION));
  setbuf(stdout, NULL);
  // Keep the main window on the heap: Qt keeps native window/backing-store
  // bookkeeping for top-level widgets, and a stack-allocated QMainWindow can
  // trip the stack protector during teardown after tabs/dialogs were opened.
  MainWindow *w = new MainWindow;
  w->show();
  const int exitCode = a.exec();
  delete w;

#ifdef _WIN32
  WSACleanup();
#endif

  return exitCode;
}
