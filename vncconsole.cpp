#include "vncconsole.h"

#include <QAction>
#include <QEvent>
#include <QShowEvent>
#include <QLabel>
#include <QToolBar>
#include <QVBoxLayout>

#include "vncviewerwidget.h"

VncConsole::VncConsole(const ConnectInfo &info, QWidget *parent)
    : QWidget(parent), info_(info) {
  setAttribute(Qt::WA_DeleteOnClose);
  setProperty("type", "vnc");
  setMinimumSize(640, 480);

  QVBoxLayout *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  QToolBar *toolBar = new QToolBar(this);
  toolBar->setObjectName(QStringLiteral("sessionToolBar"));
  toolBar->setMovable(false);
  toolBar->setFloatable(false);
  toolBar->setIconSize(QSize(18, 18));
  toolBar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);

  detachAction_ =
      toolBar->addAction(QIcon(QStringLiteral(":/icons/popout.png")),
                         tr("独立窗口"));
  detachAction_->setToolTip(tr("在当前标签页和独立窗口之间切换"));
  connect(detachAction_, &QAction::triggered, this, [this]() {
    if (detached_) {
      emit redockRequested();
    } else {
      emit detachRequested();
    }
  });

  fullScreenAction_ =
      toolBar->addAction(QIcon(QStringLiteral(":/icons/fullscreen.png")),
                         tr("全屏"));
  fullScreenAction_->setToolTip(tr("全屏显示 VNC 画面"));
  connect(fullScreenAction_, &QAction::triggered, this,
          [this]() { emit fullScreenToggleRequested(); });

  QWidget *spacer = new QWidget(toolBar);
  spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  toolBar->addWidget(spacer);

  QLabel *hostLabel = new QLabel(
      QStringLiteral("%1:%2").arg(info_.hostName).arg(info_.vncPort), toolBar);
  hostLabel->setObjectName(QStringLiteral("sessionHostLabel"));
  hostLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
  toolBar->addWidget(hostLabel);

  layout->addWidget(toolBar);

  viewer_ = new VncViewerWidget(this, info_);
  viewer_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  layout->addWidget(viewer_, 1);

  updateActions();
  viewer_->setFocus();
}

VncConsole::~VncConsole() = default;

void VncConsole::setDetached(bool detached) {
  detached_ = detached;
  updateActions();
}

void VncConsole::setFullScreen(bool fullScreen) {
  fullScreen_ = fullScreen;
  updateActions();
}

void VncConsole::updateActions() {
  if (detachAction_) {
    detachAction_->setText(detached_ ? tr("停靠标签页") : tr("独立窗口"));
    detachAction_->setToolTip(detached_
                                  ? tr("把当前 VNC 会话停靠回主窗口标签页")
                                  : tr("把当前 VNC 会话弹出为独立窗口"));
  }
  if (fullScreenAction_) {
    fullScreenAction_->setText(fullScreen_ ? tr("退出全屏") : tr("全屏"));
    fullScreenAction_->setToolTip(fullScreen_ ? tr("退出全屏")
                                              : tr("全屏显示 VNC 画面"));
  }
}

void VncConsole::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  if (viewer_) {
    viewer_->setFocus(Qt::OtherFocusReason);
  }
}

bool VncConsole::eventFilter(QObject *watched, QEvent *event) {
  if (detached_ && watched == parentWidget() &&
      event->type() == QEvent::WindowStateChange) {
    setFullScreen(parentWidget()->isFullScreen());
  }
  return QWidget::eventFilter(watched, event);
}
