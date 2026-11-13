#include "sftpdialog.h"

#ifdef WIN32
#pragma execution_character_set("utf-8")
#endif

#include <QHBoxLayout>
#include <QMessageBox>
#include <QTreeWidget>
#include <QTreeWidgetItem>

#include "components/alertwindow.h"
#include "components/folderitemwidget.h"
#include "sftpclient.h"

SftpDialog::SftpDialog(QWidget *parent, const ConnectInfo &info)
    : QWidget(parent), connectInfo(info) {
  setAttribute(Qt::WA_DeleteOnClose);
  initUi();
  sftpConnect();
}

SftpDialog::~SftpDialog() {
  if (sftpClient) {
    sftpClient->stop();
    delete sftpClient;
    sftpClient = nullptr;
  }
}

void SftpDialog::initUi() {
  hBoxLayout = new QHBoxLayout(this);

  treeView = new QTreeWidget(this);
  treeView->setColumnCount(1);
  treeView->setHeaderLabels(QStringList() << tr("目录"));
  treeView->setItemsExpandable(true);
  treeView->setColumnWidth(0, 220);

  QFont font;
  font.setPointSize(12);
  treeView->setFont(font);

  rootItem = new QTreeWidgetItem(treeView);
  rootItem->setText(0, QStringLiteral("/"));
  rootItem->setIcon(0, QIcon(QStringLiteral(":/icons/folder.png")));
  rootItem->setExpanded(true);

  FileInfo_S rootInfo;
  rootInfo.fileName = QStringLiteral("/");
  rootInfo.filePath = QStringLiteral("/");
  rootInfo.fileType = RemoteFileDirectory;
  rootItem->setData(0, Qt::UserRole + 1, QVariant::fromValue(rootInfo));
  dirItems.insert(QStringLiteral("/"), rootItem);

  connect(treeView, &QTreeWidget::itemClicked, this,
          [this](QTreeWidgetItem *item, int) {
            if (!item || !folderItemWidget) {
              return;
            }
            const FileInfo_S info =
                item->data(0, Qt::UserRole + 1).value<FileInfo_S>();
            if (info.fileType == RemoteFileDirectory ||
                (info.fileType == RemoteFileSymlink &&
                 info.targetFileType == RemoteFileDirectory)) {
              currentPath = info.filePath;
              folderItemWidget->navigateTo(info.filePath);
            }
          });

  hBoxLayout->addWidget(treeView);
  hBoxLayout->setStretch(0, 1);
  setLayout(hBoxLayout);
}

void SftpDialog::sftpConnect() {
  const QString previousDir =
      folderItemWidget ? folderItemWidget->currentDir() : currentPath;

  // 先销毁旧界面，避免其继续接收旧客户端排队中的信号。
  if (folderItemWidget) {
    hBoxLayout->removeWidget(folderItemWidget);
    delete folderItemWidget;
    folderItemWidget = nullptr;
  }
  if (sftpClient) {
    sftpClient->stop();
    delete sftpClient;
    sftpClient = nullptr;
  }

  resetTree();
  currentPath = previousDir;

  sftpClient = new SFTPClient(connectInfo);
  folderItemWidget = new FolderItemWidget(this, sftpClient);
  hBoxLayout->addWidget(folderItemWidget);
  hBoxLayout->setStretch(1, 4);

  connect(sftpClient, &SFTPClient::disconnected, this, [this]() {
    AlertWindow *alertWindow = new AlertWindow(this, true);
    alertWindow->setTitleText(tr("错误提示"));
    alertWindow->setContentText(tr("当前连接已断开\n是否重新连接"));
    alertWindow->setConfirmButtonText(tr("重连"));
    alertWindow->setCancelButtonText(tr("关闭"));
    connect(alertWindow, &AlertWindow::confirmEvent, this,
            [this]() { sftpConnect(); });
    alertWindow->show();
  });

  connect(sftpClient, &SFTPClient::initSftpSessionSuccess, this, [this]() {
    if (folderItemWidget) {
      folderItemWidget->navigateTo(currentPath);
    }
  });

  connect(sftpClient, &SFTPClient::errorMsg, this,
          [this](const QString &message) {
            AlertWindow *alertWindow = new AlertWindow(this, true);
            alertWindow->setTitleText(tr("错误提示"));
            alertWindow->setContentText(message);
            alertWindow->confirmButtonHide();
            alertWindow->setCancelButtonText(tr("关闭"));
            alertWindow->show();
          });

  connect(sftpClient, &SFTPClient::successMsg, this,
          [this](const QString &message) {
            QMessageBox::information(this, tr("提示"), message);
          });

  connect(sftpClient, &SFTPClient::directoryLoaded, this,
          &SftpDialog::addDirectoryItems);

  sftpClient->start();
}

void SftpDialog::resetTree() {
  clearChildren(rootItem);
  dirItems.clear();
  dirItems.insert(QStringLiteral("/"), rootItem);
  rootItem->setExpanded(true);
}

void SftpDialog::addDirectoryItems(const QString &dirPath,
                                   const QList<FileInfo_S> &entries) {
  QTreeWidgetItem *parentItem =
      dirItems.value(normalizeRemotePath(dirPath), nullptr);
  if (!parentItem) {
    return;
  }

  clearChildren(parentItem);
  for (const FileInfo_S &info : entries) {
    QTreeWidgetItem *item = FolderItemWidget::createFileItem(parentItem, info);
    if (!item) {
      continue;
    }
    if (info.fileType == RemoteFileDirectory ||
        (info.fileType == RemoteFileSymlink &&
         info.targetFileType == RemoteFileDirectory)) {
      dirItems.insert(info.filePath, item);
    }
  }

  if (parentItem == rootItem) {
    parentItem->setExpanded(true);
  }
}

void SftpDialog::clearChildren(QTreeWidgetItem *item) {
  while (item->childCount() > 0) {
    QTreeWidgetItem *child = item->takeChild(0);
    removeFromIndex(child);
    delete child;
  }
}

void SftpDialog::removeFromIndex(QTreeWidgetItem *item) {
  const FileInfo_S info =
      item->data(0, Qt::UserRole + 1).value<FileInfo_S>();
  if (!info.filePath.isEmpty()) {
    dirItems.remove(info.filePath);
  }
  for (int i = 0; i < item->childCount(); ++i) {
    removeFromIndex(item->child(i));
  }
}
