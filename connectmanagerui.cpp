#include "connectmanagerui.h"

#include <QAbstractItemView>
#include <QAction>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMovie>
#include <QToolButton>
#include <QVBoxLayout>

#include "connecteditui.h"
#include "db/connectdao.h"
#include "sftpdialog.h"
#include "ui_connectmanagerui.h"
#include "components/messagedialog.h"

namespace {

// 侧边栏分组行的操作列；完整资产管理窗口不显示该列。
const int kGroupActionColumn = 9;

bool confirmDelete(QWidget *parent, const QString &title,
                   const QString &text) {
  return MessageDialog::confirm(parent, title, text, QStringLiteral("删除"),
                                QStringLiteral("取消"), true);
}

QToolButton *createSidebarButton(const QString &iconPath,
                                 const QString &tooltip, QWidget *parent) {
  QToolButton *button = new QToolButton(parent);
  button->setObjectName(QStringLiteral("sidebarIconButton"));
  button->setIcon(QIcon(iconPath));
  button->setIconSize(QSize(18, 18));
  button->setToolTip(tooltip);
  button->setAutoRaise(true);
  button->setCursor(Qt::PointingHandCursor);
  button->setFixedSize(28, 28);
  return button;
}

QString assetToolTip(const ConnectInfo &info) {
  QString tip = info.name;
  if (!info.username.isEmpty()) {
    tip += QStringLiteral("\n%1@%2").arg(info.username, info.hostName);
  } else if (!info.hostName.isEmpty()) {
    tip += QStringLiteral("\n") + info.hostName;
  }
  if (info.port > 0 && !info.hostName.isEmpty()) {
    tip += QStringLiteral(":%1").arg(info.port);
  }
  if (!info.serialPortName.isEmpty()) {
    tip += QStringLiteral("\n串口：%1（%2）")
               .arg(info.serialPortName)
               .arg(info.serialBaudRate);
  }
  return tip;
}

// 只配置了串口的资产用终端图标，避免在树里看起来像一台 SSH 服务器。
QIcon assetIcon(const ConnectInfo &info) {
  if (info.hostName.trimmed().isEmpty() &&
      !info.serialPortName.trimmed().isEmpty()) {
    return QIcon(QStringLiteral(":/icons/console.png"));
  }
  return QIcon(QStringLiteral(":/icons/server.png"));
}

// 分组行右侧的小按钮：比标题栏按钮更紧凑，避免把组名挤窄。
QToolButton *createRowActionButton(const QString &iconPath,
                                   const QString &tooltip, QWidget *parent) {
  QToolButton *button = new QToolButton(parent);
  button->setObjectName(QStringLiteral("assetRowAction"));
  button->setIcon(QIcon(iconPath));
  button->setIconSize(QSize(16, 16));
  button->setToolTip(tooltip);
  button->setAccessibleName(tooltip);
  button->setAutoRaise(true);
  button->setCursor(Qt::PointingHandCursor);
  button->setFixedSize(24, 24);
  return button;
}

QToolButton *createQuickAction(const QString &text, const QString &iconPath,
                               QWidget *parent) {
  QToolButton *button = new QToolButton(parent);
  button->setObjectName(QStringLiteral("quickAction"));
  button->setText(text);
  button->setIcon(QIcon(iconPath));
  button->setIconSize(QSize(30, 30));
  button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
  button->setCursor(Qt::PointingHandCursor);
  button->setFixedSize(118, 82);
  return button;
}

}  // namespace

ConnectManagerUI::ConnectManagerUI(QWidget *parent, Mode mode)
    : QWidget(parent), mode_(mode)
//    ui(new Ui::ConnectManagerUI)
{
  //    ui->setupUi(this);

  //    setWindowTitle("连接管理器");
  //    setWindowFlags(windowFlags()&~Qt::WindowContextHelpButtonHint);
  //    setFixedSize(600, 300);

  backupAndRecoveryDialog = new BackupAndRecoveryDialog(this);
  connect(backupAndRecoveryDialog, &QDialog::finished, this,
          [this](int) { refreshTreeWidget(); });
  const bool sidebarMode = (mode_ == Mode::Sidebar);

  QVBoxLayout *rootlayout = new QVBoxLayout(this);
  if (sidebarMode) {
    setObjectName(QStringLiteral("assetSidebar"));
    rootlayout->setContentsMargins(12, 10, 12, 12);
    rootlayout->setSpacing(8);

    QHBoxLayout *headerLayout = new QHBoxLayout;
    headerLayout->setContentsMargins(0, 0, 0, 0);
    headerLayout->setSpacing(2);

    QLabel *titleLabel = new QLabel(tr("资产"), this);
    titleLabel->setObjectName(QStringLiteral("sidebarTitle"));
    headerLayout->addWidget(titleLabel);
    headerLayout->addStretch(1);

    QToolButton *newGroupButton = createSidebarButton(
        QStringLiteral(":/icons/folder.png"), tr("新建组"), this);
    connect(newGroupButton, &QToolButton::clicked, this,
            [this]() { createNewGroup(); });
    QToolButton *backupButton = createSidebarButton(
        QStringLiteral(":/icons/backup_recovery.png"), tr("备份/恢复"), this);
    connect(backupButton, &QToolButton::clicked, this,
            [this]() { backupAndRecoveryDialog->show(); });
    QToolButton *refreshButton = createSidebarButton(
        QStringLiteral(":/icons/refresh.png"), tr("刷新"), this);
    connect(refreshButton, &QToolButton::clicked, this,
            [this]() { refreshTreeWidget(); });
    headerLayout->addWidget(newGroupButton);
    headerLayout->addWidget(backupButton);
    headerLayout->addWidget(refreshButton);
    rootlayout->addLayout(headerLayout);

    searchEdit_ = new QLineEdit(this);
    searchEdit_->setObjectName(QStringLiteral("assetSearch"));
    searchEdit_->setPlaceholderText(tr("搜索名称、用户、主机或串口..."));
    searchEdit_->setClearButtonEnabled(true);
    rootlayout->addWidget(searchEdit_);
    connect(searchEdit_, &QLineEdit::textChanged, this,
            [this](const QString &text) { applyFilter(text); });
  } else {
    rootlayout->setContentsMargins(18, 16, 18, 16);
    rootlayout->setSpacing(12);

    QLabel *titleLabel = new QLabel(tr("资产管理"), this);
    titleLabel->setObjectName(QStringLiteral("pageTitle"));
    QLabel *subtitleLabel =
        new QLabel(tr("双击打开连接，右键管理连接、分组与文件管理"), this);
    subtitleLabel->setObjectName(QStringLiteral("pageSubtitle"));
    rootlayout->addWidget(titleLabel);
    rootlayout->addWidget(subtitleLabel);

    QHBoxLayout *hlayout = new QHBoxLayout;
    hlayout->setContentsMargins(0, 4, 0, 4);
    hlayout->setSpacing(12);

    QToolButton *newGroupButton =
        createQuickAction(tr("新建组"), QStringLiteral(":/icons/folder.png"),
                          this);
    connect(newGroupButton, &QToolButton::clicked, this,
            [this]() { createNewGroup(); });

    QToolButton *backupButton = createQuickAction(
        tr("备份/恢复"), QStringLiteral(":/icons/backup_recovery.png"), this);
    connect(backupButton, &QToolButton::clicked, this,
            [this]() { backupAndRecoveryDialog->show(); });

    QToolButton *refreshButton = createQuickAction(
        tr("刷新"), QStringLiteral(":/icons/refresh.png"), this);
    connect(refreshButton, &QToolButton::clicked, this,
            [this]() { refreshTreeWidget(); });

    hlayout->addWidget(newGroupButton);
    hlayout->addWidget(backupButton);
    hlayout->addWidget(refreshButton);
    hlayout->addStretch(1);
    rootlayout->addLayout(hlayout);
  }

  treeView = new QTreeWidget(this);
  treeView->setObjectName(QStringLiteral("assetTree"));
  treeView->setAlternatingRowColors(true);
  treeView->setUniformRowHeights(true);
  treeView->setAnimated(true);
  treeView->setIconSize(QSize(20, 20));
  treeView->setIndentation(sidebarMode ? 14 : 18);
  treeView->setSelectionMode(QAbstractItemView::SingleSelection);
  treeView->setEditTriggers(QAbstractItemView::NoEditTriggers);
  treeView->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(treeView, &QTreeWidget::itemClicked,
          [&](QTreeWidgetItem *item, int column) {
            if (treeView->isExpanded(treeView->currentIndex())) {
              treeView->collapseItem(item);
            } else {
              treeView->expandItem(item);
            }
          });

  connect(
      treeView, &QTreeWidget::itemPressed,
      [&](QTreeWidgetItem *item, int column) { qDebug() << "itemPressed"; });
  connect(treeView, &QTreeWidget::itemDoubleClicked, this,
          [=](QTreeWidgetItem *item, int column) {
            qDebug() << "双击";
            ConnectInfo info = getConnectInfo(item);
            if (info.parentId != 0) {
              // 只配置了串口的资产（主机为空）双击直接打开串口，其余仍默认 SSH。
              if (info.hostName.trimmed().isEmpty() &&
                  !info.serialPortName.trimmed().isEmpty()) {
                emit openSerialConnect(info);
              } else {
                emit openSSHConnect(info);
              }
            }
          });

  connect(treeView, &QTreeWidget::itemActivated,
          [&](QTreeWidgetItem *item, int column) { qDebug() << "回车"; });

  connect(treeView, SIGNAL(customContextMenuRequested(const QPoint &)), this,
          SLOT(popMenu(const QPoint &)));

  // 侧边栏多一列放分组行右侧的“新增连接”按钮；完整窗口仍用 9 列。
  treeView->setColumnCount(sidebarMode ? 10 : 9);
  if (sidebarMode) {
    treeView->setHeaderHidden(true);
    treeView->setRootIsDecorated(true);
    for (int column = 1; column < kGroupActionColumn; ++column) {
      treeView->hideColumn(column);
    }
    // 名称列吃掉剩余宽度，操作列固定在右侧，窗口缩放时按钮始终贴边。
    treeView->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    treeView->header()->setSectionResizeMode(kGroupActionColumn,
                                             QHeaderView::Fixed);
    treeView->setColumnWidth(kGroupActionColumn, 32);
  } else {
    treeView->hideColumn(4);
    treeView->hideColumn(5);
    treeView->setHeaderLabels(QStringList() << "名称"
                                            << "用户名"
                                            << "Host"
                                            << "SSH端口"
                                            << "id"
                                            << "parent_id"
                                            << "VNC端口"
                                            << "RDP端口"
                                            << "串口");
    treeView->setColumnWidth(0, 200);
    treeView->setColumnWidth(1, 150);
    treeView->header()->setStretchLastSection(true);
  }
  rootlayout->addWidget(treeView, 1);

  if (sidebarMode) {
    QLabel *hint = new QLabel(tr("双击打开 · 右键管理"), this);
    hint->setObjectName(QStringLiteral("sidebarHint"));
    rootlayout->addWidget(hint);
  }

  this->refreshTreeWidget();
}

void ConnectManagerUI::addGroupAction(QTreeWidgetItem *groupItem) {
  if (mode_ != Mode::Sidebar || !groupItem) {
    return;
  }

  QWidget *host = new QWidget(treeView);
  host->setObjectName(QStringLiteral("assetGroupActionHost"));
  QHBoxLayout *layout = new QHBoxLayout(host);
  layout->setContentsMargins(0, 0, 4, 0);
  layout->setSpacing(0);
  layout->addStretch(1);

  QToolButton *button = createRowActionButton(
      QStringLiteral(":/icons/add.png"), tr("新增连接"), host);
  connect(button, &QToolButton::clicked, this,
          [this, groupItem]() { addConnectionToGroup(groupItem); });
  layout->addWidget(button);

  treeView->setItemWidget(groupItem, kGroupActionColumn, host);
}

void ConnectManagerUI::addConnectionToGroup(QTreeWidgetItem *groupItem) {
  if (!groupItem) {
    return;
  }
  // 新增连接沿用它所属分组的 id 作为 parentId，保存时由 ConnectEditUI
  // 走“追加子项”的分支。
  const ConnectInfo groupInfo = getConnectInfo(groupItem);
  const int groupId = groupInfo.id;
  ConnectEditUI *editor = new ConnectEditUI(this, tr("新增连接"));
  editor->setConnectInfo(groupInfo);
  editor->show();
  // 对话框是非模态的，期间树可能被刷新（分组节点会重建）。这里按分组 id
  // 找回当前节点，避免持有已经 delete 的 QTreeWidgetItem 指针。
  connect(editor, &ConnectEditUI::addSuccess, this,
          [this, groupId](ConnectInfo info) {
            for (int i = 0; i < treeView->topLevelItemCount(); ++i) {
              QTreeWidgetItem *group = treeView->topLevelItem(i);
              if (group->text(4).toInt() != groupId) {
                continue;
              }
              addChileItem(group, info);
              treeView->expandItem(group);
              return;
            }
            refreshTreeWidget();
          });
}

void ConnectManagerUI::createNewGroup() {
  int id = ConnectDao::GetInstance()->addConnectInfo("新建文件夹");
  if (id > 1) {
    QTreeWidgetItem *group2 = new QTreeWidgetItem(treeView);
    group2->setText(0, "新建文件夹");
    group2->setIcon(0, QIcon(":/icons/folder.png"));
    group2->setText(4, QString::number(id));
    group2->setToolTip(0, QStringLiteral("新建文件夹"));
    addGroupAction(group2);
  }

  //    group2->setFlags(group2->flags() | Qt::ItemIsEditable);
}

void ConnectManagerUI::createNewServer() {
  MessageDialog::information(nullptr, tr("单击"), tr("创建服务器"));
}

void ConnectManagerUI::popMenu(const QPoint &p) {
  // 右键菜单总是作用于鼠标下的节点，而不是上一次选中的节点。
  QTreeWidgetItem *curItem = treeView->itemAt(p);
  if (curItem == NULL) {
    return;  // 在空白位置右击
  }
  treeView->setCurrentItem(curItem);
  QModelIndex modelIndex = treeView->indexAt(p);

  QMenu menu(treeView);
  QString wellName = curItem->text(0);
  int id = curItem->text(4).toInt();
  ConnectInfo info = ConnectDao::GetInstance()->getConnectInfo(id);

  if (info.parentId == 0) {
    QAction *refreshAction = new QAction("刷新", this);
    connect(refreshAction, &QAction::triggered,
            [&]() { treeView->expand(modelIndex); });
    menu.addAction(refreshAction);
    QAction *addconnect = new QAction("新增连接", this);  //新增连接
    connect(addconnect, &QAction::triggered, this,
            [this, curItem]() { addConnectionToGroup(curItem); });
    menu.addAction(addconnect);
  }
  QAction *connectWell;
  QAction *sftpWell;
  QAction *connectVNC;
  QAction *connectRDP;
  if (info.parentId != 0) {
    connectWell = new QAction("SSH连接", this);  //连接
    connect(connectWell, &QAction::triggered,
            [&]() { emit openSSHConnect(info); });
    menu.addAction(connectWell);

    if (!info.serialPortName.trimmed().isEmpty()) {
      QAction *connectSerial = new QAction("串口连接", this);
      connect(connectSerial, &QAction::triggered,
              [&]() { emit openSerialConnect(info); });
      menu.addAction(connectSerial);
    }

    connectVNC = new QAction("VNC连接", this);
    connect(connectVNC, &QAction::triggered,
            [&]() { emit openVNCConnect(info); });
    menu.addAction(connectVNC);
#ifdef Q_OS_LINUX
    connectRDP = new QAction("RDP连接", this);
    connect(connectRDP, &QAction::triggered,
            [&]() { emit openRDPConnect(info); });
    menu.addAction(connectRDP);
#endif

    sftpWell = new QAction("文件管理", this);
    connect(sftpWell, &QAction::triggered,
            [&]() { emit openSFTPConnect(info); });
    menu.addAction(sftpWell);
  }
  QAction *editWell = new QAction("编辑", this);
  connect(editWell, &QAction::triggered, [&]() {
    if (info.parentId == 0) {
      ConfirmDialog *dialog = new ConfirmDialog(this, "请输入资源名称");
      dialog->show();
      connect(dialog, &ConfirmDialog::confirmEditEvent, [=](QString input) {
        int id = curItem->text(4).toInt();
        this->updateConnectName(curItem, id, input);
      });
    } else {
      QString title = curItem->text(0);
      title += "-编辑";
      ConnectEditUI *connectEditUI = new ConnectEditUI(this, title);
      connectEditUI->setConnectInfo(info);
      connectEditUI->show();
      connect(connectEditUI, &ConnectEditUI::updateSuccess,
              [=](ConnectInfo info) { this->upadateChileItem(curItem, info); });
    }
  });
  menu.addAction(editWell);
  QAction *deleteWell;
  if (info.id != 1) {
    deleteWell = new QAction("删除", this);  //删除
    //在界面上删除该item
    connect(deleteWell, &QAction::triggered, this, [this, curItem, info]() {
      if (info.parentId != 0) {
        QString text = tr("确定要删除资源“%1”吗？").arg(info.name);
        if (!info.hostName.isEmpty()) {
          QString host = info.username.isEmpty()
                             ? info.hostName
                             : QStringLiteral("%1@%2").arg(info.username,
                                                           info.hostName);
          if (info.port > 0) {
            host += QStringLiteral(":%1").arg(info.port);
          }
          text += QStringLiteral("\n\n") + host;
        }
        text += QStringLiteral("\n\n") + tr("该操作不可恢复。");
        if (!confirmDelete(this, tr("删除资源"), text)) {
          return;
        }
        if (!ConnectDao::GetInstance()->deleteById(info.id)) {
          MessageDialog::warning(this, tr("删除失败"),
                               tr("无法删除资源，请稍后重试。"));
          return;
        }
        delete curItem;
      } else {
        const QString text =
            tr("确定要删除分组“%1”及其下的所有资源吗？\n\n"
               "该操作不可恢复。")
                .arg(info.name);
        if (!confirmDelete(this, tr("删除分组"), text)) {
          return;
        }
        bool ok = ConnectDao::GetInstance()->deleteByParentId(info.id);
        ok = ConnectDao::GetInstance()->deleteById(info.id) && ok;
        if (!ok) {
          MessageDialog::warning(this, tr("删除失败"),
                               tr("无法删除分组，请稍后重试。"));
          refreshTreeWidget();
          return;
        }
        delete curItem;
      }
    });
    menu.addAction(deleteWell);
  }

  if (info.parentId != 0) {
    QAction *copyAction = new QAction("复制", this);
    connect(copyAction, &QAction::triggered, this,
            [=]() { this->copyInfo = info; });
    menu.addAction(copyAction);
  }

  if (info.parentId == 0 && copyInfo.id > 0) {
    QAction *pasteAction = new QAction("黏贴", this);
    connect(pasteAction, &QAction::triggered, this, [=]() {
      copyInfo.parentId = id;
      bool result =
          ConnectDao::GetInstance()->addConnectInfo(&(this->copyInfo));
      if (result) {
        addChileItem(curItem, this->copyInfo);
        copyInfo = ConnectInfo();
        treeView->expand(modelIndex);
      }
    });
    menu.addAction(pasteAction);
  }

  menu.exec(QCursor::pos());  //在当前鼠标位置显示
}

void ConnectManagerUI::updateConnectName(QTreeWidgetItem *item, int id,
                                         QString name) {
  bool result = ConnectDao::GetInstance()->updateConnectName(id, name);
  if (!result) {
    MessageDialog::warning(this, tr("提示"), tr("名称修改失败"));
    return;
  }
  item->setText(0, name);
}

void ConnectManagerUI::refreshList(QTreeWidgetItem *item) {
  int id = item->text(4).toInt();
  QList<ConnectInfo> infos = ConnectDao::GetInstance()->getConnectInfos(id);
  for (auto info : infos) {
    addChileItem(rootItem, info);
    //    QTreeWidgetItem *child = new QTreeWidgetItem(rootItem);
    //    child->setText(0, info.name);
    //    child->setIcon(0, assetIcon(info));
    //    child->setText(1, info.username);
    //    child->setText(2, info.hostName);
    //    if (info.port > 0) {
    //      child->setText(3, QString::number(info.port));
    //    }
    //    child->setText(4, QString::number(info.id));
    //    if (info.vncPort > 0) {
    //      child->setText(6, QString::number(info.vncPort));
    //    }
    //    if (info.rdpPort > 0) {
    //      child->setText(7, QString::number(info.rdpPort));
    //    }
    //    child->setFlags(child->flags() | Qt::ItemIsEditable);
    //    rootItem->addChild(child);
  }
}

void ConnectManagerUI::addChileItem(QTreeWidgetItem *item, ConnectInfo info) {
  QTreeWidgetItem *child = new QTreeWidgetItem(item);
  child->setText(0, info.name);
  child->setIcon(0, assetIcon(info));
  child->setText(1, info.username);
  child->setText(2, info.hostName);
  //  child->setText(3, QString::number(info.port));
  if (info.port > 0) {
    child->setText(3, QString::number(info.port));
  }
  child->setText(4, QString::number(info.id));
  if (info.vncPort > 0) {
    child->setText(6, QString::number(info.vncPort));
  }
  if (info.rdpPort > 0) {
    child->setText(7, QString::number(info.rdpPort));
  }
  if (!info.serialPortName.isEmpty()) {
    child->setText(8, info.serialPortName);
  }
  child->setToolTip(0, assetToolTip(info));
  item->addChild(child);
}

void ConnectManagerUI::upadateChileItem(QTreeWidgetItem *item,
                                        ConnectInfo info) {
  item->setText(0, info.name);
  item->setIcon(0, assetIcon(info));
  item->setText(1, info.username);
  item->setText(2, info.hostName);
  item->setText(3, QString::number(info.port));
  item->setText(4, QString::number(info.id));
  item->setText(8, info.serialPortName);
  item->setToolTip(0, assetToolTip(info));
}

ConnectInfo ConnectManagerUI::getConnectInfo(QTreeWidgetItem *item) {
  int id = item->text(4).toInt();
  ConnectInfo info = ConnectDao::GetInstance()->getConnectInfo(id);
  return info;
}

void ConnectManagerUI::refreshAssets() { refreshTreeWidget(); }

void ConnectManagerUI::applyFilter(const QString &text) {
  const QString needle = text.trimmed();
  for (int i = 0; i < treeView->topLevelItemCount(); ++i) {
    filterItem(treeView->topLevelItem(i), needle);
  }
}

bool ConnectManagerUI::filterItem(QTreeWidgetItem *item,
                                  const QString &needle) {
  if (needle.isEmpty()) {
    item->setHidden(false);
    if (treeView->columnCount() > kGroupActionColumn) {
      if (QWidget *action = treeView->itemWidget(item, kGroupActionColumn)) {
        action->setVisible(true);
      }
    }
    for (int i = 0; i < item->childCount(); ++i) {
      filterItem(item->child(i), needle);
    }
    return true;
  }

  const bool selfMatches =
      item->text(0).contains(needle, Qt::CaseInsensitive) ||
      item->text(1).contains(needle, Qt::CaseInsensitive) ||
      item->text(2).contains(needle, Qt::CaseInsensitive) ||
      item->text(3).contains(needle, Qt::CaseInsensitive) ||
      item->text(8).contains(needle, Qt::CaseInsensitive);

  bool childMatches = false;
  for (int i = 0; i < item->childCount(); ++i) {
    if (filterItem(item->child(i), needle)) {
      childMatches = true;
    }
  }

  const bool visible = selfMatches || childMatches;
  item->setHidden(!visible);
  // 行被过滤掉时，行内嵌的按钮不会自动跟着隐藏，这里手动同步。
  if (treeView->columnCount() > kGroupActionColumn) {
    if (QWidget *action = treeView->itemWidget(item, kGroupActionColumn)) {
      action->setVisible(visible);
    }
  }
  if (visible) {
    item->setExpanded(true);
  }
  return visible;
}

void ConnectManagerUI::refreshTreeWidget() {
  treeView->clear();
  this->connectInfos = ConnectDao::GetInstance()->getConnectInfos(0);
  for (ConnectInfo info : this->connectInfos) {
    rootItem = new QTreeWidgetItem(treeView);
    rootItem->setText(0, info.name);
    rootItem->setIcon(0, QIcon(":/icons/folder.png"));
    rootItem->setText(4, QString::number(info.id));
    rootItem->setToolTip(0, info.name);
    refreshList(rootItem);
    addGroupAction(rootItem);
    // 侧边栏默认收起分组，避免资产多时占满侧栏；完整资产管理窗口仍默认展开。
    rootItem->setExpanded(mode_ == Mode::Full);
  }
  if (searchEdit_) {
    applyFilter(searchEdit_->text());
  }
}

ConnectManagerUI::~ConnectManagerUI() {}
