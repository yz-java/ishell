#include "appdialog.h"

#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QMouseEvent>
#include <QScreen>
#include <QShowEvent>
#include <QToolButton>
#include <QVBoxLayout>

AppDialog::AppDialog(QWidget *parent) : QDialog(parent) {
  initUi();
}

AppDialog::~AppDialog() = default;

void AppDialog::initUi() {
  setObjectName(QStringLiteral("appDialog"));
  setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
  // 只面向带合成器的现代桌面：透明窗口配合 QSS 圆角即可，不再使用
  // 窗口蒙版兜底，也就不需要查询系统合成器。
  setAttribute(Qt::WA_TranslucentBackground);
  setWindowTitle(tr("对话框"));

  QVBoxLayout *outerLayout = new QVBoxLayout(this);
  outerLayout->setContentsMargins(0, 0, 0, 0);
  outerLayout->setSpacing(0);

  QFrame *card = new QFrame(this);
  card->setObjectName(QStringLiteral("appDialogCard"));
  outerLayout->addWidget(card);

  QVBoxLayout *cardLayout = new QVBoxLayout(card);
  cardLayout->setContentsMargins(0, 0, 0, 0);
  cardLayout->setSpacing(0);

  header = new QWidget(card);
  header->setObjectName(QStringLiteral("appDialogHeader"));
  header->installEventFilter(this);
  QHBoxLayout *headerLayout = new QHBoxLayout(header);
  headerLayout->setContentsMargins(22, 18, 14, 8);
  headerLayout->setSpacing(12);

  titleLabel = new QLabel(header);
  titleLabel->setObjectName(QStringLiteral("appDialogTitle"));
  titleLabel->setTextFormat(Qt::PlainText);
  titleLabel->setWordWrap(true);
  titleLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
  QFont titleFont = font();
  if (titleFont.pointSizeF() > 0) {
    titleFont.setPointSizeF(titleFont.pointSizeF() + 1.5);
  }
  titleFont.setWeight(QFont::DemiBold);
  titleLabel->setFont(titleFont);
  headerLayout->addWidget(titleLabel, 1, Qt::AlignVCenter);

  closeButton = new QToolButton(header);
  closeButton->setObjectName(QStringLiteral("appDialogCloseButton"));
  closeButton->setIcon(QIcon(QStringLiteral(":/icons/close.png")));
  closeButton->setIconSize(QSize(12, 12));
  closeButton->setAutoRaise(true);
  closeButton->setCursor(Qt::PointingHandCursor);
  closeButton->setToolTip(tr("关闭"));
  closeButton->setFixedSize(26, 26);
  connect(closeButton, &QToolButton::clicked, this, &QWidget::close);
  headerLayout->addWidget(closeButton, 0, Qt::AlignVCenter);

  cardLayout->addWidget(header);

  QFrame *headerSeparator = new QFrame(card);
  headerSeparator->setObjectName(QStringLiteral("appDialogHeaderSeparator"));
  headerSeparator->setFixedHeight(1);
  cardLayout->addWidget(headerSeparator);

  contentHost = new QWidget(card);
  contentHost->setObjectName(QStringLiteral("appDialogContent"));
  contentLayout_ = new QVBoxLayout(contentHost);
  contentLayout_->setContentsMargins(0, 0, 0, 0);
  contentLayout_->setSpacing(0);
  cardLayout->addWidget(contentHost, 1);

  footerSeparator = new QFrame(card);
  footerSeparator->setObjectName(QStringLiteral("appDialogFooterSeparator"));
  footerSeparator->setFixedHeight(1);
  footerSeparator->hide();
  cardLayout->addWidget(footerSeparator);

  footerHost = new QWidget(card);
  footerHost->setObjectName(QStringLiteral("appDialogFooter"));
  footerLayout_ = new QHBoxLayout(footerHost);
  footerLayout_->setContentsMargins(22, 12, 22, 16);
  footerLayout_->setSpacing(10);
  footerHost->hide();
  cardLayout->addWidget(footerHost);
}

void AppDialog::setTitleText(const QString &title) {
  if (titleLabel) {
    titleLabel->setText(title);
  }
  setWindowTitle(title.isEmpty() ? tr("对话框") : title);
}

QVBoxLayout *AppDialog::contentLayout() const { return contentLayout_; }

void AppDialog::setContentWidget(QWidget *content) {
  if (!content || !contentLayout_) {
    return;
  }
  while (QLayoutItem *item = contentLayout_->takeAt(0)) {
    if (QWidget *widget = item->widget()) {
      widget->deleteLater();
    }
    delete item;
  }
  contentLayout_->addWidget(content);
  content->show();
}

QHBoxLayout *AppDialog::footerLayout() {
  if (footerHost) {
    footerHost->show();
  }
  if (footerSeparator) {
    footerSeparator->show();
  }
  return footerLayout_;
}

void AppDialog::setFooterWidget(QWidget *footer) {
  if (!footer || !footerLayout_) {
    return;
  }
  while (QLayoutItem *item = footerLayout_->takeAt(0)) {
    if (QWidget *widget = item->widget()) {
      widget->deleteLater();
    }
    delete item;
  }
  footerLayout_->addWidget(footer);
  footer->show();
  footerHost->show();
  if (footerSeparator) {
    footerSeparator->show();
  }
}

void AppDialog::showEvent(QShowEvent *event) {
  QDialog::showEvent(event);
  if (!positioned) {
    positioned = true;
    adjustSize();
    centerOnParent();
  }
  raise();
  activateWindow();
}

void AppDialog::centerOnParent() {
  QRect anchorRect;
  if (QWidget *anchor = parentWidget()) {
    // 侧边栏/页签里的父控件可能很窄，按它居中会把弹窗挤到屏幕边缘；
    // 用父控件所在的顶层窗口作为锚点。
    QWidget *window = anchor->window();
    if (window && window != this) {
      anchor = window;
    }
    anchorRect = QRect(anchor->mapToGlobal(QPoint(0, 0)), anchor->size());
  } else if (QScreen *screen = QGuiApplication::primaryScreen()) {
    anchorRect = screen->availableGeometry();
  }

  QRect target(QPoint(0, 0), size());
  target.moveCenter(anchorRect.center());
  if (QScreen *screen = QGuiApplication::screenAt(anchorRect.center())) {
    const QRect available = screen->availableGeometry();
    if (target.left() < available.left()) {
      target.moveLeft(available.left());
    }
    if (target.top() < available.top()) {
      target.moveTop(available.top());
    }
    if (target.right() > available.right()) {
      target.moveRight(available.right());
    }
    if (target.bottom() > available.bottom()) {
      target.moveBottom(available.bottom());
    }
  }
  move(target.topLeft());
}

bool AppDialog::eventFilter(QObject *watched, QEvent *event) {
  if (watched == header) {
    if (event->type() == QEvent::MouseButtonPress) {
      QMouseEvent *mouseEvent = static_cast<QMouseEvent *>(event);
      if (mouseEvent->button() == Qt::LeftButton) {
        dragging = true;
        dragOffset = mouseEvent->globalPos() - frameGeometry().topLeft();
        return true;
      }
    } else if (event->type() == QEvent::MouseMove && dragging) {
      QMouseEvent *mouseEvent = static_cast<QMouseEvent *>(event);
      if (mouseEvent->buttons() & Qt::LeftButton) {
        move(mouseEvent->globalPos() - dragOffset);
        return true;
      }
    } else if (event->type() == QEvent::MouseButtonRelease) {
      dragging = false;
      return true;
    }
  }
  return QDialog::eventFilter(watched, event);
}
