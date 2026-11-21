#include <QApplication>

#include "apptheme.h"
#include "mainwindow.h"

int main(int argc, char *argv[]) {
  //  qputenv("QT_IM_MODULE", QByteArray("qtvirtualkeyboard"));
  QApplication a(argc, argv);
  applyAppTheme(a);
  // 统一 QSettings 的存储位置（终端设置、文件管理传输方式等）。
  QCoreApplication::setOrganizationName(QStringLiteral("ishell"));
  QCoreApplication::setApplicationName(QStringLiteral("ishell"));
  setbuf(stdout, NULL);
  // Keep the main window on the heap: Qt keeps native window/backing-store
  // bookkeeping for top-level widgets, and a stack-allocated QMainWindow can
  // trip the stack protector during teardown after tabs/dialogs were opened.
  MainWindow *w = new MainWindow;
  w->show();
  const int exitCode = a.exec();
  delete w;
  return exitCode;
}
