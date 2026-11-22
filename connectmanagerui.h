#ifndef CONNECTMANAGERUI_H
#define CONNECTMANAGERUI_H

#include <QDialog>
#include <QTreeView>
#include <QTreeWidgetItem>

class QLineEdit;
class QToolButton;
class QVBoxLayout;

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

  // 选中资产/分组后，用树上方可见的操作栏直接执行常用操作，
  // 不再强制先右键。常用操作用按钮，其余收进“更多”菜单。
  void setupActionBar(QVBoxLayout* layout);
  void updateActionBar();
  QTreeWidgetItem* currentTreeItem() const;

  void openItemConnection(QTreeWidgetItem* item);
  void openItemSsh(QTreeWidgetItem* item);
  void openItemVnc(QTreeWidgetItem* item);
  void openItemRdp(QTreeWidgetItem* item);
  void openItemFileManager(QTreeWidgetItem* item);
  void editItem(QTreeWidgetItem* item);
  void deleteItem(QTreeWidgetItem* item);
  void copyItem(QTreeWidgetItem* item);
  // 右键菜单和操作栏“更多”共用的菜单入口。
  void showItemMenu(QTreeWidgetItem* item, const QPoint& globalPos);

  //  Ui::ConnectManagerUI* ui;
  Mode mode_ = Mode::Full;
  QLineEdit* searchEdit_ = nullptr;
  QToolButton* sshAction_ = nullptr;
  QToolButton* vncAction_ = nullptr;
  QToolButton* rdpAction_ = nullptr;
  QToolButton* fileAction_ = nullptr;
  QToolButton* editAction_ = nullptr;
  QToolButton* deleteAction_ = nullptr;
  QToolButton* copyAction_ = nullptr;
  QToolButton* moreAction_ = nullptr;
  QTreeWidgetItem* rootItem = nullptr;
  QTreeWidget* treeView = nullptr;
  BackupAndRecoveryDialog* backupAndRecoveryDialog;

  QList<ConnectInfo> connectInfos;

  ConnectInfo copyInfo;

  void updateConnectName(QTreeWidgetItem* item, int id, QString name);

  void refreshList(QTreeWidgetItem* item);

  // 在分组行右侧挂一个“新增连接”按钮（仅侧边栏模式）。
  void addGroupAction(QTreeWidgetItem* groupItem);
  // 打开新增连接对话框，保存成功后把连接挂到该分组下。
  void addConnectionToGroup(QTreeWidgetItem* groupItem);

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
