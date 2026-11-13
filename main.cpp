#include <QApplication>

#include "mainwindow.h"

int main(int argc, char *argv[]) {
  //  qputenv("QT_IM_MODULE", QByteArray("qtvirtualkeyboard"));
  QApplication a(argc, argv);
  // 统一 QSettings 的存储位置（终端设置、文件管理传输方式等）。
  QCoreApplication::setOrganizationName(QStringLiteral("ishell"));
  QCoreApplication::setApplicationName(QStringLiteral("ishell"));
  setbuf(stdout, NULL);
  MainWindow w;
  w.show();
  return a.exec();
}
