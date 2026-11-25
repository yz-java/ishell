#include "connectmanagerui.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCursor>
#include <QFontMetrics>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QMouseEvent>
#include <QScrollBar>
#include <QSizePolicy>
#include <QToolButton>
#include <QVBoxLayout>

#include <functional>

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

// 分组在数据库里用 parent_id=0 表示；再排除带有连接字段的顶层资源，
// 确保右侧的“新增连接”按钮只出现在真正的分组上。
bool isGroupInfo(const ConnectInfo &info) {
  return info.parentId == 0 && info.hostName.trimmed().isEmpty() &&
         info.serialPortName.trimmed().isEmpty() &&
         info.username.trimmed().isEmpty();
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

// 完整窗口顶部的三个大按钮：新建组 / 备份、恢复 / 刷新。
QToolButton *createPageAction(const QString &text, const QString &iconPath,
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

// 快捷操作浮层里的一项：图标 + 文字，整行可点击。
struct QuickActionSpec {
  QString text;
  QString iconPath;
  QString tooltip;
  bool danger = false;
  std::function<void()> handler;
};

// 普通 QToolButton 会把“图标 + 文字”居中，这里用自绘容器让文字左对齐，
// 视觉上更接近系统菜单项，同时保留悬停高亮和禁用态。
class QuickActionButton : public QWidget {
 public:
  QuickActionButton(const QuickActionSpec &spec, QWidget *parent)
      : QWidget(parent), handler_(spec.handler) {
    setObjectName(QStringLiteral("assetQuickAction"));
    setAttribute(Qt::WA_StyledBackground, true);
    setAttribute(Qt::WA_Hover, true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    setProperty("danger", spec.danger);
    setAccessibleName(spec.text);
    // 文字已经说明了动作，不再叠一层原生悬停提示，避免提示窗盖住浮层。
    if (!spec.tooltip.isEmpty()) {
      setAccessibleDescription(spec.tooltip);
    }
    setFixedHeight(32);

    QHBoxLayout *layout = new QHBoxLayout(this);
    layout->setContentsMargins(10, 0, 10, 0);
    layout->setSpacing(8);

    QLabel *iconLabel = new QLabel(this);
    iconLabel->setFixedSize(16, 16);
    iconLabel->setPixmap(QIcon(spec.iconPath).pixmap(16, 16));
    iconLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    layout->addWidget(iconLabel);

    textLabel_ = new QLabel(spec.text, this);
    textLabel_->setObjectName(QStringLiteral("assetQuickActionText"));
    textLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
    danger_ = spec.danger;
    updateTextColor(false);
    layout->addWidget(textLabel_);
    layout->addStretch(1);
  }

 protected:
  bool event(QEvent *event) override {
    // 悬停时文字变蓝（危险操作保持红色）。Qt 的样式表在“祖先:hover +
    // 后代”组合下会把颜色当成无条件命中，这里直接按状态改调色板。
    if (event->type() == QEvent::Enter) {
      updateTextColor(true);
    } else if (event->type() == QEvent::Leave) {
      updateTextColor(false);
    }
    return QWidget::event(event);
  }

  void mousePressEvent(QMouseEvent *event) override {
    if (event->button() == Qt::LeftButton) {
      event->accept();
      return;
    }
    QWidget::mousePressEvent(event);
  }

  void mouseReleaseEvent(QMouseEvent *event) override {
    if (event->button() == Qt::LeftButton && rect().contains(event->pos()) &&
        isEnabled()) {
      if (handler_) {
        handler_();
      }
      event->accept();
      return;
    }
    QWidget::mouseReleaseEvent(event);
  }

  void keyPressEvent(QKeyEvent *event) override {
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter ||
        event->key() == Qt::Key_Space) {
      if (handler_) {
        handler_();
      }
      event->accept();
      return;
    }
    QWidget::keyPressEvent(event);
  }

 private:
  void updateTextColor(bool hovered) {
    QPalette palette = textLabel_->palette();
    QColor color(QStringLiteral("#334155"));
    if (danger_) {
      color = QColor(QStringLiteral("#b91c1c"));
    } else if (hovered) {
      color = QColor(QStringLiteral("#1d4ed8"));
    }
    palette.setColor(QPalette::WindowText, color);
    textLabel_->setPalette(palette);
  }

  std::function<void()> handler_;
  QLabel *textLabel_ = nullptr;
  bool danger_ = false;
};

// 与悬停提示同款的浮层：白底、1px 浅灰描边、圆角，外面再加一层柔和阴影。
// 作为 ConnectManagerUI 的子控件实现（而不是独立弹窗），这样双击资产时
// 第二次单击仍然落在树控件上，“双击直接打开连接”不会被浮层抢走。
class QuickActionPopup : public QWidget {
 public:
  explicit QuickActionPopup(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("assetQuickOverlay"));
    setFixedWidth(240);
    contentWidth_ = 204;

    QVBoxLayout *outer = new QVBoxLayout(this);
    outer->setContentsMargins(12, 8, 12, 14);
    outer->setSpacing(0);

    card_ = new QFrame(this);
    card_->setObjectName(QStringLiteral("assetQuickCard"));
    card_->setAttribute(Qt::WA_StyledBackground, true);
    QGraphicsDropShadowEffect *shadow = new QGraphicsDropShadowEffect(card_);
    shadow->setBlurRadius(28);
    shadow->setOffset(0, 6);
    shadow->setColor(QColor(15, 23, 42, 40));
    card_->setGraphicsEffect(shadow);
    outer->addWidget(card_);

    body_ = new QVBoxLayout(card_);
    body_->setContentsMargins(6, 8, 6, 8);
    body_->setSpacing(1);
    hide();
  }

  // 浮层关闭时通知外层移除 qApp 事件过滤器。
  std::function<void()> dismissed;

  // 侧边栏比完整窗口窄，浮层跟着收窄，避免被侧边栏边缘裁掉。
  void fitToWidth(int parentWidth) {
    const int popupWidth = qBound(196, parentWidth - 12, 240);
    setFixedWidth(popupWidth);
    contentWidth_ = popupWidth - 36;  // 左右阴影 24 + 卡片内边距 12
  }

  void setContent(const QString &title, const QString &subtitle,
                  const QList<QuickActionSpec> &actions) {
    while (QLayoutItem *item = body_->takeAt(0)) {
      delete item->widget();
      delete item;
    }

    QLabel *titleLabel = new QLabel(card_);
    titleLabel->setObjectName(QStringLiteral("assetQuickTitle"));
    titleLabel->setFixedWidth(contentWidth_);
    titleLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    titleLabel->setText(QFontMetrics(titleLabel->font())
                            .elidedText(title, Qt::ElideMiddle, contentWidth_));
    body_->addWidget(titleLabel);

    if (!subtitle.isEmpty()) {
      QLabel *subtitleLabel = new QLabel(card_);
      subtitleLabel->setObjectName(QStringLiteral("assetQuickSubtitle"));
      subtitleLabel->setFixedWidth(contentWidth_);
      subtitleLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
      subtitleLabel->setText(QFontMetrics(subtitleLabel->font())
                                 .elidedText(subtitle, Qt::ElideMiddle,
                                             contentWidth_));
      body_->addWidget(subtitleLabel);
    }

    body_->addSpacing(4);
    QFrame *separator = new QFrame(card_);
    separator->setObjectName(QStringLiteral("assetQuickSeparator"));
    separator->setFixedHeight(1);
    body_->addWidget(separator);
    body_->addSpacing(4);

    for (QuickActionSpec action : actions) {
      // 先收起浮层再执行动作：删除、编辑等会弹新窗口或刷新树。
      const std::function<void()> handler = action.handler;
      action.handler = [this, handler]() {
        hide();
        if (handler) {
          handler();
        }
      };
      body_->addWidget(new QuickActionButton(action, card_));
    }

    // 内容换了一组按钮后，Qt 的布局 sizeHint 会晚一拍才更新；直接按
    // 卡片布局的当前提示高度定尺寸，避免沿用上一次（更高）的高度。
    body_->invalidate();
    const int cardHeight = body_->sizeHint().height() + 2;  // 上下各 1px 描边
    setFixedHeight(cardHeight + 8 + 14);                    // 上下留出阴影空间
  }

 protected:
  void hideEvent(QHideEvent *event) override {
    QWidget::hideEvent(event);
    if (dismissed) {
      dismissed();
    }
  }

 private:
  QFrame *card_ = nullptr;
  QVBoxLayout *body_ = nullptr;
  int contentWidth_ = 204;
};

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
    QLabel *subtitleLabel = new QLabel(
        tr("右键资产或分组弹出快捷操作；双击直接打开连接"),
        this);
    subtitleLabel->setObjectName(QStringLiteral("pageSubtitle"));
    rootlayout->addWidget(titleLabel);
    rootlayout->addWidget(subtitleLabel);

    QHBoxLayout *hlayout = new QHBoxLayout;
    hlayout->setContentsMargins(0, 4, 0, 4);
    hlayout->setSpacing(12);

    QToolButton *newGroupButton =
        createPageAction(tr("新建组"), QStringLiteral(":/icons/folder.png"),
                         this);
    connect(newGroupButton, &QToolButton::clicked, this,
            [this]() { createNewGroup(); });

    QToolButton *backupButton = createPageAction(
        tr("备份/恢复"), QStringLiteral(":/icons/backup_recovery.png"), this);
    connect(backupButton, &QToolButton::clicked, this,
            [this]() { backupAndRecoveryDialog->show(); });

    QToolButton *refreshButton = createPageAction(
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
  connect(treeView, &QTreeWidget::itemClicked, this,
          [this](QTreeWidgetItem *item, int) {
            if (mode_ == Mode::Sidebar) {
              // 侧边栏保留原有的单击展开/收起；完整窗口单击只选中。
              if (treeView->isExpanded(treeView->currentIndex())) {
                treeView->collapseItem(item);
              } else {
                treeView->expandItem(item);
              }
            }
          });

  connect(
      treeView, &QTreeWidget::itemPressed,
      [&](QTreeWidgetItem *item, int column) { qDebug() << "itemPressed"; });
  connect(treeView, &QTreeWidget::itemDoubleClicked, this,
          [this](QTreeWidgetItem *item, int) {
            hideQuickActions();
            openItemConnection(item);
          });

  connect(treeView, &QTreeWidget::itemActivated,
          [&](QTreeWidgetItem *item, int column) { qDebug() << "回车"; });

  connect(treeView, SIGNAL(customContextMenuRequested(const QPoint &)), this,
          SLOT(showContextActions(const QPoint &)));
  // 树滚动后浮层会停在错误的位置，直接收起。
  connect(treeView->verticalScrollBar(), &QScrollBar::valueChanged, this,
          [this](int) { hideQuickActions(); });
  connect(treeView, &QTreeWidget::currentItemChanged, this,
          [this](QTreeWidgetItem *, QTreeWidgetItem *) {
            // 键盘切换选中项时浮层里的目标已经过期，直接收起。
            hideQuickActions();
          });

  // 侧边栏多一列放分组行右侧的“新增连接”按钮；完整窗口仍用 9 列。
  treeView->setColumnCount(sidebarMode ? 10 : 9);
  if (sidebarMode) {
    treeView->setHeaderHidden(true);
    treeView->setRootIsDecorated(true);
    for (int column = 1; column < kGroupActionColumn; ++column) {
      treeView->hideColumn(column);
    }
    // 名称列吃掉剩余宽度，操作列固定在右侧，窗口缩放时按钮始终贴边。
    // 必须先关掉“拉伸最后一列”，否则最后一列会抢走宽度，名称列被压窄。
    treeView->header()->setStretchLastSection(false);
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
    QLabel *hint = new QLabel(tr("双击打开 · 右键弹出快捷操作"), this);
    hint->setObjectName(QStringLiteral("sidebarHint"));
    rootlayout->addWidget(hint);
  }

  this->refreshTreeWidget();
}

void ConnectManagerUI::showQuickActions(QTreeWidgetItem *item,
                                        const QPoint &globalPos) {
  if (!item || !treeView) {
    return;
  }

  const ConnectInfo info = getConnectInfo(item);
  const bool group = isGroupInfo(info);

  if (!quickActions_) {
    QuickActionPopup *popup = new QuickActionPopup(this);
    popup->dismissed = [this]() {
      if (QApplication *app =
              qobject_cast<QApplication *>(QCoreApplication::instance())) {
        app->removeEventFilter(this);
      }
      // 收起后把键盘焦点还给资产树；随后动作若打开新窗口，焦点会自然转过去。
      if (treeView) {
        treeView->setFocus();
      }
    };
    quickActions_ = popup;
  }

  // 副标题与悬停提示保持一致：用户名@主机:端口，串口资产再补上设备名。
  QString subtitle;
  if (group) {
    subtitle = tr("分组");
  } else {
    if (!info.username.isEmpty() && !info.hostName.isEmpty()) {
      subtitle = QStringLiteral("%1@%2").arg(info.username, info.hostName);
    } else {
      subtitle = info.hostName;
    }
    if (info.port > 0 && !info.hostName.isEmpty()) {
      subtitle += QStringLiteral(":%1").arg(info.port);
    }
    if (!info.serialPortName.isEmpty()) {
      if (!subtitle.isEmpty()) {
        subtitle += QStringLiteral("  ·  ");
      }
      subtitle += tr("串口 %1").arg(info.serialPortName);
    }
    if (subtitle.isEmpty()) {
      subtitle = tr("未配置主机");
    }
  }

  auto makeAction = [](const QString &text, const QString &iconPath,
                       const QString &tooltip, bool danger,
                       const std::function<void()> &handler) {
    QuickActionSpec spec;
    spec.text = text;
    spec.iconPath = iconPath;
    spec.tooltip = tooltip;
    spec.danger = danger;
    spec.handler = handler;
    return spec;
  };

  QList<QuickActionSpec> actions;
  if (group) {
    actions << makeAction(tr("新增连接"), QStringLiteral(":/icons/add.png"),
                          tr("在该分组下新增连接"), false,
                          [this, item]() { addConnectionToGroup(item); });
    actions << makeAction(tr("编辑"), QStringLiteral(":/icons/settings.png"),
                          tr("重命名分组"), false,
                          [this, item]() { editItem(item); });
    actions << makeAction(tr("删除"), QStringLiteral(":/icons/delete.png"),
                          tr("删除分组及其下的所有资源"), true,
                          [this, item]() { deleteItem(item); });
    if (copyInfo.id > 0) {
      const int groupId = info.id;
      actions << makeAction(
          tr("粘贴"), QStringLiteral(":/icons/copy.png"),
          tr("把复制的资产粘贴到该分组"), false,
          [this, item, groupId]() {
            ConnectInfo copied = copyInfo;
            copied.parentId = groupId;
            if (ConnectDao::GetInstance()->addConnectInfo(&copied)) {
              addChileItem(item, copied);
              copyInfo = ConnectInfo();
              treeView->expandItem(item);
            }
          });
    }
  } else {
    actions << makeAction(tr("SSH"), QStringLiteral(":/icons/console.png"),
                          tr("打开 SSH 连接"), false,
                          [this, item]() { openItemSsh(item); });
    if (!info.serialPortName.trimmed().isEmpty()) {
      actions << makeAction(tr("串口"), QStringLiteral(":/icons/console.png"),
                            tr("打开串口连接"), false,
                            [this, info]() { emit openSerialConnect(info); });
    }
#ifdef WITH_LIBVNCSERVER
    actions << makeAction(tr("VNC"), QStringLiteral(":/icons/desktop.png"),
                          tr("打开 VNC 连接"), false,
                          [this, item]() { openItemVnc(item); });
#endif
#if defined(Q_OS_LINUX) && defined(WITH_FREERDP)
    actions << makeAction(tr("RDP"), QStringLiteral(":/icons/server.png"),
                          tr("打开 RDP 连接"), false,
                          [this, item]() { openItemRdp(item); });
#endif
    actions << makeAction(tr("文件管理"), QStringLiteral(":/icons/folder.png"),
                          tr("打开文件管理"), false,
                          [this, item]() { openItemFileManager(item); });
    actions << makeAction(tr("编辑"), QStringLiteral(":/icons/settings.png"),
                          tr("编辑连接"), false,
                          [this, item]() { editItem(item); });
    actions << makeAction(tr("删除"), QStringLiteral(":/icons/delete.png"),
                          tr("删除资源"), true,
                          [this, item]() { deleteItem(item); });
    actions << makeAction(tr("复制"), QStringLiteral(":/icons/copy.png"),
                          tr("复制资产，可在分组上粘贴"), false,
                          [this, item]() { copyItem(item); });
  }

  QuickActionPopup *popup = static_cast<QuickActionPopup *>(quickActions_);
  popup->fitToWidth(width());
  popup->setContent(info.name, subtitle, actions);

  // 贴着鼠标/按钮弹出；超出窗口时往回收，保证浮层完整可见。
  const QSize popupSize = quickActions_->size();
  QPoint pos = mapFromGlobal(globalPos) + QPoint(16, 10);
  pos.setX(qBound(8, pos.x(), qMax(8, width() - popupSize.width() - 8)));
  pos.setY(qBound(8, pos.y(), qMax(8, height() - popupSize.height() - 8)));
  quickActions_->move(pos);
  quickActions_->show();
  quickActions_->raise();

  if (QApplication *app =
          qobject_cast<QApplication *>(QCoreApplication::instance())) {
    app->installEventFilter(this);
  }
}

void ConnectManagerUI::hideQuickActions() {
  if (quickActions_ && quickActions_->isVisible()) {
    // dismissed 回调里会移除 qApp 事件过滤器。
    quickActions_->hide();
  }
}

bool ConnectManagerUI::eventFilter(QObject *watched, QEvent *event) {
  if (quickActions_ && quickActions_->isVisible()) {
    if (event->type() == QEvent::KeyPress) {
      if (static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
        hideQuickActions();
        return true;
      }
    } else if (event->type() == QEvent::MouseButtonPress ||
               event->type() == QEvent::Wheel) {
      // 只处理发到控件上的事件：Qt 会先给 QWindow（非 QWidget）发一份
      // 鼠标事件，若在那里就收起浮层，点击浮层内的按钮也会被误关掉。
      if (QWidget *widget = qobject_cast<QWidget *>(watched)) {
        const bool inside =
            widget == quickActions_ || quickActions_->isAncestorOf(widget);
        if (!inside) {
          hideQuickActions();
        }
      }
    }
  }

  if (watched == this) {
    const QEvent::Type type = event->type();
    if (type == QEvent::Resize || type == QEvent::Move ||
        type == QEvent::Hide || type == QEvent::WindowDeactivate) {
      hideQuickActions();
    }
  }
  return QWidget::eventFilter(watched, event);
}

void ConnectManagerUI::openItemConnection(QTreeWidgetItem *item) {
  if (!item) {
    return;
  }
  const ConnectInfo info = getConnectInfo(item);
  if (isGroupInfo(info)) {
    return;
  }
  if (info.hostName.trimmed().isEmpty() &&
      !info.serialPortName.trimmed().isEmpty()) {
    emit openSerialConnect(info);
  } else {
    emit openSSHConnect(info);
  }
}

void ConnectManagerUI::openItemSsh(QTreeWidgetItem *item) {
  if (!item || isGroupInfo(getConnectInfo(item))) {
    return;
  }
  emit openSSHConnect(getConnectInfo(item));
}

void ConnectManagerUI::openItemVnc(QTreeWidgetItem *item) {
  if (!item || isGroupInfo(getConnectInfo(item))) {
    return;
  }
  emit openVNCConnect(getConnectInfo(item));
}

void ConnectManagerUI::openItemRdp(QTreeWidgetItem *item) {
  if (!item || isGroupInfo(getConnectInfo(item))) {
    return;
  }
  emit openRDPConnect(getConnectInfo(item));
}

void ConnectManagerUI::openItemFileManager(QTreeWidgetItem *item) {
  if (!item) {
    return;
  }
  const ConnectInfo info = getConnectInfo(item);
  if (isGroupInfo(info)) {
    return;
  }
  emit openSFTPConnect(info);
}

void ConnectManagerUI::editItem(QTreeWidgetItem *item) {
  if (!item) {
    return;
  }
  const ConnectInfo info = getConnectInfo(item);
  const int itemId = info.id;
  if (isGroupInfo(info)) {
    ConfirmDialog *dialog = new ConfirmDialog(this, tr("请输入分组名称"));
    dialog->show();
    connect(dialog, &ConfirmDialog::confirmEditEvent, this,
            [this, itemId](QString input) {
              QTreeWidgetItem *target = nullptr;
              for (int i = 0; i < treeView->topLevelItemCount(); ++i) {
                QTreeWidgetItem *candidate = treeView->topLevelItem(i);
                if (candidate->text(4).toInt() == itemId) {
                  target = candidate;
                  break;
                }
              }
              if (target) {
                updateConnectName(target, itemId, input);
              }
            });
    return;
  }

  ConnectEditUI *editor = new ConnectEditUI(this, item->text(0) + tr("-编辑"));
  editor->setConnectInfo(info);
  editor->show();
  connect(editor, &ConnectEditUI::updateSuccess, this,
          [this, itemId](ConnectInfo updated) {
            QTreeWidgetItem *target = nullptr;
            for (int i = 0; i < treeView->topLevelItemCount(); ++i) {
              QTreeWidgetItem *group = treeView->topLevelItem(i);
              for (int j = 0; j < group->childCount(); ++j) {
                if (group->child(j)->text(4).toInt() == itemId) {
                  target = group->child(j);
                  break;
                }
              }
              if (target) {
                break;
              }
            }
            if (target) {
              upadateChileItem(target, updated);
            } else {
              refreshTreeWidget();
            }
          });
}

void ConnectManagerUI::deleteItem(QTreeWidgetItem *item) {
  if (!item) {
    return;
  }
  const ConnectInfo info = getConnectInfo(item);
  if (!isGroupInfo(info)) {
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
    delete item;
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
    delete item;
  }
}

void ConnectManagerUI::copyItem(QTreeWidgetItem *item) {
  if (!item) {
    return;
  }
  const ConnectInfo info = getConnectInfo(item);
  if (isGroupInfo(info)) {
    return;
  }
  copyInfo = info;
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
  // 先让用户输入组名，确认后再插入，避免直接生成一堆“新建文件夹”。
  auto *dialog =
      new ConfirmDialog(this, tr("请输入组名"), tr("新建"), tr("取消"));
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  // 校验失败时只提示，不关闭输入框，用户可以接着改。
  dialog->setInputValidator([dialog](const QString &input) {
    if (input.trimmed().isEmpty()) {
      MessageDialog::warning(dialog, tr("提示"), tr("组名不能为空"));
      return false;
    }
    return true;
  });
  dialog->show();
  connect(dialog, &ConfirmDialog::confirmEditEvent, this,
          [this](QString input) {
            const QString groupName = input.trimmed();
            if (groupName.isEmpty()) {
              return;
            }

            const int id =
                ConnectDao::GetInstance()->addConnectInfo(groupName);
            if (id <= 1) {
              return;
            }
            auto *groupItem = new QTreeWidgetItem(treeView);
            groupItem->setText(0, groupName);
            groupItem->setIcon(0, QIcon(":/icons/folder.png"));
            groupItem->setText(4, QString::number(id));
            groupItem->setToolTip(0, groupName);
            addGroupAction(groupItem);
            treeView->setCurrentItem(groupItem);
            treeView->scrollToItem(groupItem);
          });
}

void ConnectManagerUI::createNewServer() {
  MessageDialog::information(nullptr, tr("单击"), tr("创建服务器"));
}

void ConnectManagerUI::showContextActions(const QPoint &p) {
  hideQuickActions();
  // 右键总是作用于鼠标下的节点，而不是上一次选中的节点。
  QTreeWidgetItem *item = treeView->itemAt(p);
  if (!item) {
    return;  // 在空白位置右击
  }
  treeView->setCurrentItem(item);
  showQuickActions(item, QCursor::pos());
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
  // 树节点会被整体重建，先收起挂在树上的浮层，避免它指向已删除的节点。
  hideQuickActions();
  treeView->clear();
  this->connectInfos = ConnectDao::GetInstance()->getConnectInfos(0);
  for (ConnectInfo info : this->connectInfos) {
    const bool group = isGroupInfo(info);
    rootItem = new QTreeWidgetItem(treeView);
    rootItem->setText(0, info.name);
    rootItem->setIcon(0, group ? QIcon(QStringLiteral(":/icons/folder.png"))
                               : assetIcon(info));
    rootItem->setText(4, QString::number(info.id));
    rootItem->setToolTip(0, group ? info.name : assetToolTip(info));
    refreshList(rootItem);
    if (group) {
      addGroupAction(rootItem);
    }
    // 侧边栏默认收起分组，避免资产多时占满侧栏；完整资产管理窗口仍默认展开。
    rootItem->setExpanded(mode_ == Mode::Full);
  }
  if (searchEdit_) {
    applyFilter(searchEdit_->text());
  }
}

ConnectManagerUI::~ConnectManagerUI() {
  // 浮层显示期间会把 this 作为事件过滤器挂到 qApp 上。
  if (QApplication *app = qobject_cast<QApplication *>(QCoreApplication::instance())) {
    app->removeEventFilter(this);
  }
}
