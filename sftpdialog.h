#ifndef SFTPDIALOG_H
#define SFTPDIALOG_H

#include <QHash>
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

  ConnectInfo connectInfo;
  QHBoxLayout *hBoxLayout = nullptr;
  QTreeWidget *treeView = nullptr;
  QTreeWidgetItem *rootItem = nullptr;
  FolderItemWidget *folderItemWidget = nullptr;
  SFTPClient *sftpClient = nullptr;
  ConnectionStatusOverlay *statusOverlay_ = nullptr;

  QString currentPath = QStringLiteral("/");
  QHash<QString, QTreeWidgetItem *> dirItems;
};

#endif  // SFTPDIALOG_H
