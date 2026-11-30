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

  // 右键资产/分组行时，在鼠标旁弹出一个与悬停提示同款（白底、细边框、
  // 圆角）的快捷操作浮层，取代旧右键菜单和侧边栏操作栏。
  void showQuickActions(QTreeWidgetItem* item, const QPoint& globalPos);
  void hideQuickActions();
  // 浮层显示期间临时挂在 qApp 上：点击浮层外任意位置或按 Esc 关闭。
  bool eventFilter(QObject* watched, QEvent* event) override;

  void openItemConnection(QTreeWidgetItem* item);
  void openItemSsh(QTreeWidgetItem* item);
  void openItemVnc(QTreeWidgetItem* item);
  void openItemRdp(QTreeWidgetItem* item);
  void openItemFileManager(QTreeWidgetItem* item);
  void editItem(QTreeWidgetItem* item);
  void deleteItem(QTreeWidgetItem* item);
  void copyItem(QTreeWidgetItem* item);

  //  Ui::ConnectManagerUI* ui;
  Mode mode_ = Mode::Full;
  QLineEdit* searchEdit_ = nullptr;
  // 右键快捷操作浮层（延迟创建），完整窗口和侧边栏共用。
  QWidget* quickActions_ = nullptr;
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
  void showContextActions(const QPoint& p);

 signals:
  void openSSHConnect(ConnectInfo connectInfo);

  void openSerialConnect(ConnectInfo connectInfo);

  void openVNCConnect(ConnectInfo connectInfo);

  void openRDPConnect(ConnectInfo connectInfo);

  void openSFTPConnect(ConnectInfo connectInfo);
};

#endif  // CONNECTMANAGERUI_H
