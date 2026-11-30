#include "sshfilepanel.h"

#include <QGridLayout>
#include <QPointer>

#include "components/connectionstatusoverlay.h"
#include "components/folderitemwidget.h"
#include "sftpclient.h"
#include "components/messagedialog.h"

SshFilePanel::SshFilePanel(const ConnectInfo &info, QWidget *parent)
    : QWidget(parent), info_(info) {
  setObjectName(QStringLiteral("sshFilePanel"));
  setMinimumWidth(400);

  grid_ = new QGridLayout(this);
  grid_->setContentsMargins(0, 0, 0, 0);
  grid_->setSpacing(0);

  overlay_ = new ConnectionStatusOverlay(this);
  overlay_->setCloseButtonText(tr("收起文件管理"));
  grid_->addWidget(overlay_, 0, 0);

  connect(overlay_, &ConnectionStatusOverlay::retryRequested, this,
          [this]() { restart(); });
  connect(overlay_, &ConnectionStatusOverlay::closeRequested, this, [this]() {
    stopClient();
    emit closeRequested();
  });

  createClient();
}

SshFilePanel::~SshFilePanel() { stopClient(); }

void SshFilePanel::ensureConnected() {
  if (!client_ || !client_->isRunning()) {
    stopClient();
    createClient();
  }
}

QString SshFilePanel::connectionLabel() const {
  const QString host = info_.hostName.trimmed();
  if (info_.username.trimmed().isEmpty()) {
    return QStringLiteral("%1:%2").arg(host).arg(info_.port);
  }
  return QStringLiteral("%1@%2:%3")
      .arg(info_.username.trimmed())
      .arg(host)
      .arg(info_.port);
}

void SshFilePanel::createClient() {
  client_ = new SFTPClient(info_);
  folder_ = new FolderItemWidget(this, client_);
  grid_->addWidget(folder_, 0, 0);

  QPointer<SFTPClient> guard(client_);
  connect(client_, &SFTPClient::connectionFailed, this,
          [this, guard](const QString &reason, const QString &hint,
                        const QString &detail) {
            if (!guard || client_ != guard.data()) {
              return;
            }
            overlay_->showFailure(connectionLabel(), reason, hint, detail);
          });
  connect(client_, &SFTPClient::initSftpSessionSuccess, this, [this, guard]() {
    if (!guard || client_ != guard.data()) {
      return;
    }
    overlay_->hideOverlay();
    if (folder_) {
      folder_->navigateTo(currentPath_);
      folder_->setFocus();
    }
  });
  connect(client_, &SFTPClient::disconnected, this, [this, guard]() {
    if (!guard || client_ != guard.data()) {
      return;
    }
    overlay_->showDisconnected(
        connectionLabel(),
        QStringLiteral("网络连接已中断，SFTP 会话已结束。"));
  });
  connect(client_, &SFTPClient::errorMsg, this,
          [this, guard](const QString &message) {
            if (!guard || client_ != guard.data()) {
              return;
            }
            MessageDialog::warning(this, tr("文件管理"), message);
          });
  connect(client_, &SFTPClient::successMsg, this,
          [this, guard](const QString &message) {
            if (!guard || client_ != guard.data()) {
              return;
            }
            MessageDialog::success(this, tr("文件管理"), message);
          });

  overlay_->raise();
  overlay_->showConnecting(connectionLabel(),
                           tr("正在建立 SSH 文件管理会话，请稍候…"));
  client_->start();
}

void SshFilePanel::stopClient() {
  if (folder_) {
    grid_->removeWidget(folder_);
    delete folder_;
    folder_ = nullptr;
  }
  if (client_) {
    client_->stop();
    delete client_;
    client_ = nullptr;
  }
}

void SshFilePanel::restart() {
  if (folder_) {
    const QString path = folder_->currentDir();
    if (!path.isEmpty()) {
      currentPath_ = path;
    }
  }
  stopClient();
  createClient();
}
