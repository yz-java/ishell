#ifndef SFTPDIALOG_H
#define SFTPDIALOG_H

#include <QHash>
#include <QSet>
#include <QString>
#include <QWidget>

#include "connectinfo.h"
#include "fileinfo.h"

class QHBoxLayout;
class QTreeWidget;
class QTreeWidgetItem;
class ConnectionStatusOverlay;
class FolderItemWidget;
class SFTPClient;

class SftpDialog : public QWidget {
  Q_OBJECT

 public:
  explicit SftpDialog(QWidget *parent, const ConnectInfo &connectInfo);
  ~SftpDialog() override;

 signals:
  // 用户从连接状态卡片选择关闭标签页。
  void closeRequested();

 protected:
  void resizeEvent(QResizeEvent *event) override;

 private:
  void initUi();
  void sftpConnect();
  QString connectionLabel() const;
  void resetTree();

  void addDirectoryItems(const QString &dirPath,
                         const QList<FileInfo_S> &entries);
  void clearChildren(QTreeWidgetItem *item);
  void removeFromIndex(QTreeWidgetItem *item);

  // 把左侧目录树展开并选中到 dirPath；祖先目录尚未加载时按需异步加载。
  void syncTreeToPath(const QString &dirPath);
  void continueTreeSync();
  void requestTreeChildren(const QString &dirPath);

  ConnectInfo connectInfo;
  QHBoxLayout *hBoxLayout = nullptr;
  QTreeWidget *treeView = nullptr;
  QTreeWidgetItem *rootItem = nullptr;
  FolderItemWidget *folderItemWidget = nullptr;
  SFTPClient *sftpClient = nullptr;
  ConnectionStatusOverlay *statusOverlay_ = nullptr;

  QString currentPath = QStringLiteral("/");
  QHash<QString, QTreeWidgetItem *> dirItems;

  // 目录树同步状态：treeSyncPath 是还等待展开的目标；loadedTreeDirs 记录
  // 子项已经进树的目录（空目录也算已加载）；treeLoadingDirs 记录在途请求。
  QString treeSyncPath;
  QSet<QString> loadedTreeDirs;
  QSet<QString> treeLoadingDirs;
};

#endif  // SFTPDIALOG_H
