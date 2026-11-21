#include "sftpdialog.h"

#ifdef WIN32
#pragma execution_character_set("utf-8")
#endif

#include <QHBoxLayout>
#include <QMessageBox>
#include <QPointer>
#include <QResizeEvent>
#include <QTreeWidget>
#include <QTreeWidgetItem>

#include "components/alertwindow.h"
#include "components/connectionstatusoverlay.h"
#include "components/folderitemwidget.h"
#include "sftpclient.h"

SftpDialog::SftpDialog(QWidget *parent, const ConnectInfo &info)
    : QWidget(parent), connectInfo(info) {
  setAttribute(Qt::WA_DeleteOnClose);
  initUi();

  statusOverlay_ = new ConnectionStatusOverlay(this);
  statusOverlay_->setGeometry(rect());
  statusOverlay_->raise();
  connect(statusOverlay_, &ConnectionStatusOverlay::retryRequested, this,
          [this]() { sftpConnect(); });
  connect(statusOverlay_, &ConnectionStatusOverlay::closeRequested, this,
          [this]() { emit closeRequested(); });

  sftpConnect();
}

SftpDialog::~SftpDialog() {
  if (sftpClient) {
    sftpClient->stop();
    delete sftpClient;
    sftpClient = nullptr;
  }
}

void SftpDialog::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  if (statusOverlay_) {
    statusOverlay_->setGeometry(rect());
  }
}

QString SftpDialog::connectionLabel() const {
  const QString host = connectInfo.hostName.trimmed();
  if (connectInfo.username.trimmed().isEmpty()) {
    return QStringLiteral("%1:%2").arg(host).arg(connectInfo.port);
  }
  return QStringLiteral("%1@%2:%3")
      .arg(connectInfo.username.trimmed())
      .arg(host)
      .arg(connectInfo.port);
}

void SftpDialog::initUi() {
  hBoxLayout = new QHBoxLayout(this);

  treeView = new QTreeWidget(this);
  treeView->setColumnCount(1);
  treeView->setHeaderLabels(QStringList() << tr("目录"));
  treeView->setItemsExpandable(true);
  treeView->setColumnWidth(0, 220);
  treeView->setIconSize(QSize(18, 18));

  QFont font;
  font.setPointSize(10);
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
  statusOverlay_->raise();
  statusOverlay_->showConnecting(connectionLabel());

  SFTPClient *client = sftpClient;
  QPointer<SFTPClient> clientGuard(client);

  connect(client, &SFTPClient::disconnected, this,
          [this, clientGuard]() {
            if (!clientGuard || sftpClient != clientGuard.data()) {
              return;
            }
            statusOverlay_->showDisconnected(
                connectionLabel(),
                QStringLiteral("网络连接已中断，SFTP 会话已结束。"));
          },
          Qt::QueuedConnection);

  connect(client, &SFTPClient::initSftpSessionSuccess, this,
          [this, clientGuard]() {
            if (!clientGuard || sftpClient != clientGuard.data()) {
              return;
            }
            statusOverlay_->hideOverlay();
            if (folderItemWidget) {
              folderItemWidget->navigateTo(currentPath);
            }
          },
          Qt::QueuedConnection);

  connect(client, &SFTPClient::connectionFailed, this,
          [this, clientGuard](const QString &reason, const QString &hint,
                              const QString &detail) {
            if (!clientGuard || sftpClient != clientGuard.data()) {
              return;
            }
            statusOverlay_->showFailure(connectionLabel(), reason, hint, detail);
          },
          Qt::QueuedConnection);

  // 已连接后的目录/文件操作错误仍用具体的提示框，不占用连接状态卡片。
  connect(client, &SFTPClient::errorMsg, this,
          [this, clientGuard](const QString &message) {
            if (!clientGuard || sftpClient != clientGuard.data()) {
              return;
            }
            AlertWindow *alertWindow = new AlertWindow(this, true);
            alertWindow->setTitleText(tr("错误提示"));
            alertWindow->setContentText(message);
            alertWindow->confirmButtonHide();
            alertWindow->setCancelButtonText(tr("关闭"));
            alertWindow->show();
          },
          Qt::QueuedConnection);

  connect(client, &SFTPClient::successMsg, this,
          [this, clientGuard](const QString &message) {
            if (!clientGuard || sftpClient != clientGuard.data()) {
              return;
            }
            QMessageBox::information(this, tr("提示"), message);
          },
          Qt::QueuedConnection);

  connect(client, &SFTPClient::directoryLoaded, this,
          [this, clientGuard](const QString &dirPath,
                              const QList<FileInfo_S> &entries) {
            if (!clientGuard || sftpClient != clientGuard.data()) {
              return;
            }
            addDirectoryItems(dirPath, entries);
          },
          Qt::QueuedConnection);

  client->start();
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
