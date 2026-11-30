#include "rdpconsole.h"

#include <QAction>
#include <QComboBox>
#include <QEvent>
#include <QLabel>
#include <QResizeEvent>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>

#include "components/connectionstatusoverlay.h"
#include "rdpviewerwidget.h"

namespace {

const char kStatusMuted[] = "#64748b";
const char kStatusOk[] = "#15803d";
const char kStatusError[] = "#b91c1c";

}  // namespace

RdpConsole::RdpConsole(const ConnectInfo &info, QWidget *parent)
    : QWidget(parent), info_(info) {
  setAttribute(Qt::WA_DeleteOnClose);
  setProperty("type", "rdp");
  setMinimumSize(640, 480);
  buildUi();

  // The overlay must be positioned after the layout has allocated the viewer.
  QTimer::singleShot(0, this, [this]() {
    if (overlay_ && viewer_) {
      overlay_->setGeometry(viewer_->geometry());
      overlay_->raise();
    }
    startSession();
  });
}

RdpConsole::~RdpConsole() {
  if (viewer_) {
    viewer_->stop();
  }
}

QString RdpConsole::connectionLabel() const {
  const QString host = info_.hostName.trimmed();
  const QString user = info_.rdpUserName.trimmed();
  if (user.isEmpty()) {
    return QStringLiteral("%1:%2").arg(host).arg(info_.rdpPort);
  }
  return QStringLiteral("%1@%2:%3").arg(user, host).arg(info_.rdpPort);
}

void RdpConsole::buildUi() {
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
  reconnectAction_->setToolTip(tr("断开并使用当前参数重新连接"));
  connect(reconnectAction_, &QAction::triggered, this,
          &RdpConsole::startSession);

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
  fullScreenAction_->setToolTip(tr("全屏显示 RDP 画面"));
  connect(fullScreenAction_, &QAction::triggered, this,
          [this]() { emit fullScreenToggleRequested(); });

  QWidget *spacer = new QWidget(toolBar);
  spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  toolBar->addWidget(spacer);

  QLabel *resolutionLabel = new QLabel(tr("分辨率"), toolBar);
  resolutionLabel->setObjectName(QStringLiteral("rdpResolutionLabel"));
  toolBar->addWidget(resolutionLabel);

  resolutionCombo_ = new QComboBox(toolBar);
  resolutionCombo_->setObjectName(QStringLiteral("rdpResolutionCombo"));
  resolutionCombo_->setFixedHeight(28);
  resolutionCombo_->addItem(QStringLiteral("1024 × 768"), QSize(1024, 768));
  resolutionCombo_->addItem(QStringLiteral("1280 × 720"), QSize(1280, 720));
  resolutionCombo_->addItem(QStringLiteral("1280 × 800"), QSize(1280, 800));
  resolutionCombo_->addItem(QStringLiteral("1600 × 900"), QSize(1600, 900));
  resolutionCombo_->addItem(QStringLiteral("1920 × 1080"), QSize(1920, 1080));
  resolutionCombo_->setCurrentIndex(2);
  resolutionCombo_->setToolTip(tr("切换分辨率会重新连接远程桌面"));
  toolBar->addWidget(resolutionCombo_);
  connect(resolutionCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
          this, [this](int) { startSession(); });

  hostLabel_ = new QLabel(connectionLabel(), toolBar);
  hostLabel_->setObjectName(QStringLiteral("sessionHostLabel"));
  hostLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  hostLabel_->setContentsMargins(10, 0, 8, 0);
  toolBar->addWidget(hostLabel_);

  statusLabel_ = new QLabel(toolBar);
  statusLabel_->setObjectName(QStringLiteral("rdpStatusLabel"));
  statusLabel_->setMinimumWidth(170);
  statusLabel_->setAlignment(Qt::AlignCenter);
  toolBar->addWidget(statusLabel_);

  layout->addWidget(toolBar);

  viewer_ = new RdpViewerWidget(this, info_);
  viewer_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  viewer_->installEventFilter(this);
  layout->addWidget(viewer_, 1);

  connect(viewer_, &RdpViewerWidget::connected, this, [this]() {
    if (overlay_) {
      overlay_->hideOverlay();
    }
    if (ctrlAltDelAction_) {
      ctrlAltDelAction_->setEnabled(true);
    }
    setStatus(tr("已连接"), kStatusOk);
    viewer_->setFocus(Qt::OtherFocusReason);
  });
  connect(viewer_, &RdpViewerWidget::desktopResized, this,
          [this](const QSize &size) {
            setStatus(tr("已连接 · %1×%2").arg(size.width()).arg(size.height()),
                      kStatusOk);
          });
  connect(viewer_, &RdpViewerWidget::connectionFailed, this,
          [this](const QString &reason, const QString &hint,
                 const QString &detail) {
            if (ctrlAltDelAction_) {
              ctrlAltDelAction_->setEnabled(false);
            }
            setStatus(tr("连接失败"), kStatusError);
            if (overlay_) {
              overlay_->showFailure(connectionLabel(), reason, hint, detail);
            }
          });
  connect(viewer_, &RdpViewerWidget::disconnected, this,
          [this](const QString &reason) {
            if (ctrlAltDelAction_) {
              ctrlAltDelAction_->setEnabled(false);
            }
            setStatus(tr("已断开"), kStatusError);
            if (overlay_) {
              overlay_->showDisconnected(connectionLabel(), reason);
            }
          });

  overlay_ = new ConnectionStatusOverlay(this);
  connect(overlay_, &ConnectionStatusOverlay::retryRequested, this,
          &RdpConsole::startSession);
  connect(overlay_, &ConnectionStatusOverlay::closeRequested, this, [this]() {
    emit closeRequested();
  });

  updateActions();
  setStatus(tr("准备连接"), kStatusMuted);
}

void RdpConsole::startSession() {
  if (!viewer_) {
    return;
  }
  const QSize size = resolutionCombo_
                         ? resolutionCombo_->currentData().toSize()
                         : QSize(1280, 800);
  setStatus(tr("正在连接…"), kStatusMuted);
  if (ctrlAltDelAction_) {
    ctrlAltDelAction_->setEnabled(false);
  }
  if (overlay_) {
    overlay_->showConnecting(connectionLabel(),
                             tr("正在建立 RDP 会话，请稍候…"));
    overlay_->setGeometry(viewer_->geometry());
    overlay_->raise();
  }
  viewer_->restart(size.isValid() && !size.isEmpty() ? size
                                                     : QSize(1280, 800));
}

void RdpConsole::setStatus(const QString &text, const QString &color) {
  if (!statusLabel_) {
    return;
  }
  statusLabel_->setText(text);
  statusLabel_->setStyleSheet(QStringLiteral("color:%1;").arg(color));
}

void RdpConsole::focusViewer() {
  if (viewer_) {
    viewer_->setFocus(Qt::OtherFocusReason);
  }
}

void RdpConsole::setDetached(bool detached) {
  detached_ = detached;
  updateActions();
}

void RdpConsole::setFullScreen(bool fullScreen) {
  fullScreen_ = fullScreen;
  updateActions();
}

void RdpConsole::updateActions() {
  if (detachAction_) {
    detachAction_->setText(detached_ ? tr("停靠标签页") : tr("独立窗口"));
    detachAction_->setToolTip(detached_
                                  ? tr("把当前 RDP 会话停靠回主窗口标签页")
                                  : tr("把当前 RDP 会话弹出为独立窗口"));
  }
  if (fullScreenAction_) {
    fullScreenAction_->setText(fullScreen_ ? tr("退出全屏") : tr("全屏"));
    fullScreenAction_->setToolTip(fullScreen_ ? tr("退出全屏")
                                              : tr("全屏显示 RDP 画面"));
  }
}

void RdpConsole::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  if (viewer_) {
    viewer_->setFocus(Qt::OtherFocusReason);
  }
}

void RdpConsole::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  if (overlay_ && viewer_) {
    overlay_->setGeometry(viewer_->geometry());
    overlay_->raise();
  }
}

bool RdpConsole::eventFilter(QObject *watched, QEvent *event) {
  if (watched == viewer_ && event->type() == QEvent::Resize && overlay_) {
    overlay_->setGeometry(viewer_->geometry());
    overlay_->raise();
  } else if (detached_ && watched == parentWidget() &&
             event->type() == QEvent::WindowStateChange) {
    setFullScreen(parentWidget()->isFullScreen());
  }
  return QWidget::eventFilter(watched, event);
}
