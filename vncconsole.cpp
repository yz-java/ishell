#include "vncconsole.h"

#include <QAction>
#include <QEvent>
#include <QLabel>
#include <QResizeEvent>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>

#include "components/connectionstatusoverlay.h"
#include "vncviewerwidget.h"

namespace {

const char kStatusMuted[] = "#64748b";
const char kStatusOk[] = "#15803d";
const char kStatusError[] = "#b91c1c";

}  // namespace

VncConsole::VncConsole(const ConnectInfo &info, QWidget *parent)
    : QWidget(parent), info_(info) {
  setAttribute(Qt::WA_DeleteOnClose);
  setProperty("type", "vnc");
  setMinimumSize(640, 480);
  buildUi();

  // The overlay must be positioned after the layout has allocated the viewer.
  QTimer::singleShot(0, this, [this]() {
    positionOverlay();
    startSession();
  });
}

VncConsole::~VncConsole() {
  if (viewer_) {
    viewer_->stop();
  }
}

QString VncConsole::connectionLabel() const {
  return QStringLiteral("%1:%2")
      .arg(info_.hostName.trimmed())
      .arg(info_.vncPort);
}

void VncConsole::buildUi() {
  QVBoxLayout *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  QToolBar *toolBar = new QToolBar(this);
  toolBar->setObjectName(QStringLiteral("sessionToolBar"));
  toolBar->setMovable(false);
  toolBar->setFloatable(false);
  toolBar->setIconSize(QSize(18, 18));
  toolBar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);

  reconnectAction_ =
      toolBar->addAction(QIcon(QStringLiteral(":/icons/refresh.png")),
                         tr("重新连接"));
  reconnectAction_->setToolTip(tr("断开并使用当前参数重新连接 VNC 服务器"));
  connect(reconnectAction_, &QAction::triggered, this,
          &VncConsole::startSession);

  ctrlAltDelAction_ = toolBar->addAction(tr("Ctrl+Alt+Del"));
  ctrlAltDelAction_->setToolTip(tr("向远程桌面发送 Ctrl+Alt+Del"));
  ctrlAltDelAction_->setEnabled(false);
  connect(ctrlAltDelAction_, &QAction::triggered, this, [this]() {
    if (viewer_) {
      viewer_->sendCtrlAltDel();
    }
  });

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

  QLabel *hostLabel = new QLabel(connectionLabel(), toolBar);
  hostLabel->setObjectName(QStringLiteral("sessionHostLabel"));
  hostLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
  hostLabel->setContentsMargins(0, 0, 8, 0);
  toolBar->addWidget(hostLabel);

  statusLabel_ = new QLabel(toolBar);
  statusLabel_->setObjectName(QStringLiteral("vncStatusLabel"));
  statusLabel_->setMinimumWidth(150);
  statusLabel_->setAlignment(Qt::AlignCenter);
  toolBar->addWidget(statusLabel_);

  layout->addWidget(toolBar);

  viewer_ = new VncViewerWidget(this, info_);
  viewer_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  viewer_->installEventFilter(this);
  layout->addWidget(viewer_, 1);

  connect(viewer_, &VncViewerWidget::connected, this, [this]() {
    if (overlay_) {
      overlay_->hideOverlay();
    }
    if (ctrlAltDelAction_) {
      ctrlAltDelAction_->setEnabled(true);
    }
    setStatus(tr("已连接"), kStatusOk);
    viewer_->setFocus(Qt::OtherFocusReason);
  });
  connect(viewer_, &VncViewerWidget::connectionFailed, this,
          [this](const QString &message) {
            if (ctrlAltDelAction_) {
              ctrlAltDelAction_->setEnabled(false);
            }
            setStatus(tr("连接失败"), kStatusError);
            if (overlay_) {
              overlay_->showFailure(
                  connectionLabel(), tr("无法建立 VNC 会话"),
                  tr("请确认远程主机已开启 VNC 服务、端口和密码配置正确，"
                     "并检查网络是否可达。"),
                  message);
            }
          });
  connect(viewer_, &VncViewerWidget::disconnected, this, [this]() {
    if (ctrlAltDelAction_) {
      ctrlAltDelAction_->setEnabled(false);
    }
    setStatus(tr("已断开"), kStatusError);
    if (overlay_) {
      overlay_->showDisconnected(
          connectionLabel(),
          tr("远程主机关闭了 VNC 会话，或网络连接已中断。"));
    }
  });

  overlay_ = new ConnectionStatusOverlay(this);
  connect(overlay_, &ConnectionStatusOverlay::retryRequested, this,
          &VncConsole::startSession);
  connect(overlay_, &ConnectionStatusOverlay::closeRequested, this,
          [this]() { emit closeRequested(); });

  updateActions();
  setStatus(tr("准备连接"), kStatusMuted);
}

void VncConsole::startSession() {
  if (!viewer_) {
    return;
  }
  setStatus(tr("正在连接…"), kStatusMuted);
  if (ctrlAltDelAction_) {
    ctrlAltDelAction_->setEnabled(false);
  }
  if (overlay_) {
    overlay_->showConnecting(connectionLabel(),
                             tr("正在建立 VNC 会话，请稍候…"));
    positionOverlay();
  }
  viewer_->restart();
}

void VncConsole::setStatus(const QString &text, const QString &color) {
  if (!statusLabel_) {
    return;
  }
  statusLabel_->setText(text);
  statusLabel_->setStyleSheet(QStringLiteral("color:%1;").arg(color));
}

void VncConsole::positionOverlay() {
  if (overlay_ && viewer_) {
    overlay_->setGeometry(viewer_->geometry());
    overlay_->raise();
  }
}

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

void VncConsole::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  positionOverlay();
}

bool VncConsole::eventFilter(QObject *watched, QEvent *event) {
  if (watched == viewer_ && event->type() == QEvent::Resize) {
    positionOverlay();
  } else if (detached_ && watched == parentWidget() &&
             event->type() == QEvent::WindowStateChange) {
    setFullScreen(parentWidget()->isFullScreen());
  }
  return QWidget::eventFilter(watched, event);
}
