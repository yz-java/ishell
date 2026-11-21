#ifndef SSHFILEPANEL_H
#define SSHFILEPANEL_H

#include <QString>
#include <QWidget>

#include "connectinfo.h"

class ConnectionStatusOverlay;
class FolderItemWidget;
class QGridLayout;
class SFTPClient;

// SSH 会话页内的文件管理侧栏。
//
// 复用 FolderItemWidget + SFTPClient：与终端使用同一份 ConnectInfo，但走
// 独立 SFTP 连接，避免把 libssh2 会话从终端线程里拆出来。连接中/失败/断开
// 时在面板内显示状态卡片，可重试或收起面板。
class SshFilePanel : public QWidget {
  Q_OBJECT

 public:
  explicit SshFilePanel(const ConnectInfo &info, QWidget *parent = nullptr);
  ~SshFilePanel() override;

  // 面板被“收起文件管理”关闭后再次显示时，自动重新建立 SFTP 连接。
  void ensureConnected();

 signals:
  void closeRequested();

 private:
  void createClient();
  void stopClient();
  void restart();
  QString connectionLabel() const;

  ConnectInfo info_;
  QGridLayout *grid_ = nullptr;
  SFTPClient *client_ = nullptr;
  FolderItemWidget *folder_ = nullptr;
  ConnectionStatusOverlay *overlay_ = nullptr;
  QString currentPath_ = QStringLiteral("/");
};

#endif  // SSHFILEPANEL_H
