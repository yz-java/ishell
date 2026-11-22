#ifndef CONNECTMANAGERUI_H
#define CONNECTMANAGERUI_H

#include <QDialog>
#include <QTreeView>
#include <QTreeWidgetItem>

class QLineEdit;

#include "backupandrecoverydialog.h"
#include "common.h"
#include "components/confirmdialog.h"
#include "connectinfo.h"

#ifdef WIN32
#pragma execution_character_set("utf-8")
#endif

namespace Ui {
class ConnectManagerUI;
}

class ConnectManagerUI : public QWidget {
  Q_OBJECT

 public:
  enum class Mode { Full, Sidebar };

  explicit ConnectManagerUI(QWidget* parent = nullptr,
                            Mode mode = Mode::Full);
  ~ConnectManagerUI();
  void createNewGroup();
  void createNewServer();
  // 重新从数据库加载资产树（例如完整资产管理弹窗关闭后同步侧边栏）。
  void refreshAssets();

 private:
  void applyFilter(const QString &text);
  bool filterItem(QTreeWidgetItem* item, const QString &needle);

  //  Ui::ConnectManagerUI* ui;
  Mode mode_ = Mode::Full;
  QLineEdit* searchEdit_ = nullptr;
  QTreeWidgetItem* rootItem;
  QTreeWidget* treeView;
  BackupAndRecoveryDialog* backupAndRecoveryDialog;

  QList<ConnectInfo> connectInfos;

  ConnectInfo copyInfo;

  void updateConnectName(QTreeWidgetItem* item, int id, QString name);

  void refreshList(QTreeWidgetItem* item);

  void addChileItem(QTreeWidgetItem* item, ConnectInfo info);

  void upadateChileItem(QTreeWidgetItem* item, ConnectInfo info);

  ConnectInfo getConnectInfo(QTreeWidgetItem* item);

  void refreshTreeWidget();

 private slots:
  void popMenu(const QPoint& p);

 signals:
  void openSSHConnect(ConnectInfo connectInfo);

  void openSerialConnect(ConnectInfo connectInfo);

  void openVNCConnect(ConnectInfo connectInfo);

  void openRDPConnect(ConnectInfo connectInfo);

  void openSFTPConnect(ConnectInfo connectInfo);
};

#endif  // CONNECTMANAGERUI_H
