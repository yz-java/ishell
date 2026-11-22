#include "transferpanel.h"

#include <QBrush>
#include <QColor>
#include <QEasingCurve>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QProgressBar>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

#include "fileinfo.h"

namespace {

// "1.2 MB/s"：沿用 formatFileSize 的单位和精度，和列表里的文件大小一致。
QString formatSpeed(qint64 bytesPerSecond) {
  if (bytesPerSecond < 0) {
    return QStringLiteral("—");
  }
  return TransferPanel::tr("%1/s").arg(formatFileSize(bytesPerSecond));
}

const int kCollapsedHeight = 0;
const int kAnimationMs = 200;

}  // namespace

TransferPanel::TransferPanel(QWidget *parent) : QWidget(parent) {
  setObjectName(QStringLiteral("transferPanel"));
  // 自定义 QWidget 默认不画样式表背景，这里显式打开。
  setAttribute(Qt::WA_StyledBackground, true);
  initUi();

  heightAnimation = new QPropertyAnimation(this, "panelHeight", this);
  heightAnimation->setDuration(kAnimationMs);
  heightAnimation->setEasingCurve(QEasingCurve::OutCubic);
  connect(heightAnimation, &QPropertyAnimation::finished, this, [this]() {
    if (!expanded) {
      // 收回到 0 高度后再隐藏，避免动画结束后布局还留一条缝。
      setPanelHeight(kCollapsedHeight);
      hide();
    }
  });

  setPanelHeight(kCollapsedHeight);
  hide();
}

void TransferPanel::initUi() {
  QVBoxLayout *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  // 标题栏：和文件列表分隔开，收起按钮放在最右侧。
  QWidget *header = new QWidget(this);
  header->setObjectName(QStringLiteral("transferPanelHeader"));
  header->setAttribute(Qt::WA_StyledBackground, true);
  header->setFixedHeight(38);

  QHBoxLayout *headerLayout = new QHBoxLayout(header);
  headerLayout->setContentsMargins(12, 0, 8, 0);
  headerLayout->setSpacing(8);

  QLabel *title = new QLabel(tr("传输队列"), header);
  title->setObjectName(QStringLiteral("transferPanelTitle"));
  headerLayout->addWidget(title);

  summaryLabel = new QLabel(header);
  summaryLabel->setObjectName(QStringLiteral("transferPanelSummary"));
  headerLayout->addWidget(summaryLabel);
  headerLayout->addStretch(1);

  collapseButton = new QToolButton(header);
  collapseButton->setObjectName(QStringLiteral("transferPanelCollapseButton"));
  collapseButton->setIcon(QIcon(QStringLiteral(":/icons/chevron-down.png")));
  collapseButton->setIconSize(QSize(16, 16));
  collapseButton->setAutoRaise(true);
  collapseButton->setCursor(Qt::PointingHandCursor);
  collapseButton->setToolTip(tr("收起传输队列"));
  connect(collapseButton, &QToolButton::clicked, this,
          &TransferPanel::collapseRequested);
  headerLayout->addWidget(collapseButton);

  layout->addWidget(header);

  QWidget *body = new QWidget(this);
  QVBoxLayout *bodyLayout = new QVBoxLayout(body);
  bodyLayout->setContentsMargins(12, 8, 12, 10);
  bodyLayout->setSpacing(8);

  QHBoxLayout *progressLayout = new QHBoxLayout;
  progressLayout->setSpacing(8);
  progressBar = new QProgressBar(body);
  progressBar->setTextVisible(true);
  progressBar->setFormat(QStringLiteral("%p%"));
  progressBar->setFixedHeight(16);
  progressLayout->addWidget(progressBar, 1);

  speedLabel = new QLabel(body);
  speedLabel->setObjectName(QStringLiteral("transferSpeedLabel"));
  speedLabel->setMinimumWidth(96);
  speedLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  progressLayout->addWidget(speedLabel);
  bodyLayout->addLayout(progressLayout);

  QHBoxLayout *actionLayout = new QHBoxLayout;
  actionLayout->setSpacing(8);

  // 传输中目录树被禁用（避免阻塞式调用和传输抢同一个会话），
  // 但“添加文件”始终可用，可以继续往队列里追加。
  addButton = new QPushButton(tr("添加文件"), body);
  addButton->setObjectName(QStringLiteral("transferActionButton"));
  addButton->setFixedHeight(28);
  connect(addButton, &QPushButton::clicked, this,
          &TransferPanel::addFilesRequested);
  actionLayout->addWidget(addButton);

  // 默认只入队不自动传，由这个按钮开闸。
  startButton = new QPushButton(tr("开始上传"), body);
  startButton->setObjectName(QStringLiteral("transferActionButton"));
  startButton->setFixedHeight(28);
  startButton->setToolTip(tr("开始传输队列中等待的文件"));
  connect(startButton, &QPushButton::clicked, this,
          &TransferPanel::startRequested);
  actionLayout->addWidget(startButton);

  actionLayout->addStretch(1);

  cancelButton = new QPushButton(tr("取消"), body);
  cancelButton->setObjectName(QStringLiteral("transferActionButton"));
  cancelButton->setFixedHeight(28);
  cancelButton->setToolTip(tr("取消当前文件，并放弃队列中其余文件"));
  connect(cancelButton, &QPushButton::clicked, this,
          &TransferPanel::cancelRequested);
  actionLayout->addWidget(cancelButton);

  clearButton = new QPushButton(tr("清空"), body);
  clearButton->setObjectName(QStringLiteral("transferActionButton"));
  clearButton->setFixedHeight(28);
  clearButton->setToolTip(tr("清除传输记录并收起传输队列"));
  connect(clearButton, &QPushButton::clicked, this,
          &TransferPanel::clearRequested);
  actionLayout->addWidget(clearButton);

  bodyLayout->addLayout(actionLayout);

  list = new QTreeWidget(body);
  list->setObjectName(QStringLiteral("transferTaskList"));
  list->setColumnCount(4);
  list->setHeaderLabels(QStringList() << tr("文件名") << tr("大小")
                                      << tr("进度") << tr("状态"));
  list->setRootIsDecorated(false);
  list->setUniformRowHeights(true);
  list->setSelectionMode(QAbstractItemView::NoSelection);
  list->setAlternatingRowColors(true);
  list->setMinimumHeight(70);
  list->header()->setStretchLastSection(false);
  list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  list->setColumnWidth(1, 80);
  list->setColumnWidth(2, 120);
  list->setColumnWidth(3, 100);
  bodyLayout->addWidget(list, 1);

  layout->addWidget(body, 1);

  updateButtons();
  updateSummary();
}

int TransferPanel::rowCount() const { return rows.size(); }

int TransferPanel::appendRow(const TransferItem &item) {
  rows.append(item);
  QTreeWidgetItem *row = new QTreeWidgetItem(list);
  const int index = rows.size() - 1;
  updateRow(index, item);
  row->setToolTip(0, item.name);
  list->scrollToItem(row);
  updateSummary();
  return index;
}

void TransferPanel::updateRow(int row, const TransferItem &item) {
  if (row < 0 || row >= rows.size() || row >= list->topLevelItemCount()) {
    return;
  }
  rows[row] = item;
  QTreeWidgetItem *rowItem = list->topLevelItem(row);

  rowItem->setText(0, item.name);
  rowItem->setText(1, item.totalSize > 0 ? formatFileSize(item.totalSize)
                                         : QStringLiteral("-"));

  QString progressText = QStringLiteral("-");
  QString stateText;
  switch (item.state) {
    case TransferItem::Running:
      if (item.totalSize > 0) {
        const int percent =
            int(qMin<qint64>(100, item.doneSize * 100 / item.totalSize));
        // 总大小已经单独占一列，这里只显示百分比和已传字节，窄面板下不会被截断。
        progressText = QStringLiteral("%1%  (%2)")
                           .arg(percent)
                           .arg(formatFileSize(item.doneSize));
      } else {
        progressText = formatFileSize(item.doneSize);
      }
      stateText = item.upload ? tr("上传中") : tr("下载中");
      break;
    case TransferItem::Done:
      progressText = QStringLiteral("100%");
      stateText = tr("完成");
      break;
    case TransferItem::Failed:
      stateText = item.message.isEmpty() ? tr("失败")
                                         : tr("失败: %1").arg(item.message);
      break;
    case TransferItem::Cancelled:
      stateText = tr("已取消");
      break;
    case TransferItem::Pending:
    default:
      stateText = tr("等待中");
      break;
  }
  rowItem->setText(2, progressText);
  rowItem->setText(3, stateText);
  // 状态列可能被省略号截断，悬停时显示完整原因。
  rowItem->setToolTip(3, stateText);

  // 失败标红、完成标绿，一眼能扫到异常。
  QBrush brush = list->palette().text();
  if (item.state == TransferItem::Failed) {
    brush = QBrush(QColor(0xd9, 0x53, 0x4f));
  } else if (item.state == TransferItem::Done) {
    brush = QBrush(QColor(0x5c, 0xb8, 0x5c));
  }
  rowItem->setForeground(3, brush);

  updateSummary();
}

void TransferPanel::clearRows() {
  rows.clear();
  list->clear();
  updateSummary();
}

void TransferPanel::setOverallProgress(qint64 doneSize, qint64 totalSize) {
  if (totalSize <= 0) {
    progressBar->setValue(0);
    progressBar->setFormat(QStringLiteral("%p%"));
    return;
  }
  const int percent =
      int(qMin(100.0, double(doneSize) * 100.0 / double(totalSize)));
  progressBar->setValue(percent);
  progressBar->setFormat(QStringLiteral("%1%  (%2 / %3)")
                             .arg(percent)
                             .arg(formatFileSize(doneSize),
                                  formatFileSize(totalSize)));
}

void TransferPanel::setSpeed(qint64 bytesPerSecond, bool known, bool upload) {
  if (!known) {
    speedLabel->setText(upload ? tr("↑ 计算中…") : tr("↓ 计算中…"));
    return;
  }
  const QString arrow = upload ? QStringLiteral("↑") : QStringLiteral("↓");
  speedLabel->setText(tr("%1 %2").arg(arrow, formatSpeed(bytesPerSecond)));
}

void TransferPanel::setTransferring(bool transferring) {
  this->transferring = transferring;
  if (transferring) {
    cancelPending = false;
  }
  updateButtons();
  updateSummary();
}

void TransferPanel::setStartEnabled(bool enabled) {
  startEnabled = enabled;
  updateButtons();
}

void TransferPanel::clearSpeed() { speedLabel->clear(); }

void TransferPanel::setCancelPending(bool pending) {
  cancelPending = pending;
  updateButtons();
}

void TransferPanel::updateButtons() {
  cancelButton->setEnabled(transferring && !cancelPending);
  cancelButton->setText(cancelPending ? tr("取消中…") : tr("取消"));
  clearButton->setEnabled(!transferring);
  addButton->setEnabled(true);
  startButton->setEnabled(startEnabled && !transferring);
}

void TransferPanel::updateSummary() {
  if (rows.isEmpty()) {
    if (summaryLabel->text() != tr("暂无传输任务")) {
      summaryLabel->setText(tr("暂无传输任务"));
    }
    return;
  }

  int running = 0;
  int pending = 0;
  int done = 0;
  int failed = 0;
  int cancelled = 0;
  for (const TransferItem &item : rows) {
    switch (item.state) {
      case TransferItem::Running:
        ++running;
        break;
      case TransferItem::Done:
        ++done;
        break;
      case TransferItem::Failed:
        ++failed;
        break;
      case TransferItem::Cancelled:
        ++cancelled;
        break;
      case TransferItem::Pending:
      default:
        ++pending;
        break;
    }
  }

  QStringList parts;
  parts << tr("%1 个任务").arg(rows.size());
  if (running > 0) {
    parts << tr("进行中 %1").arg(running);
  }
  if (pending > 0) {
    parts << tr("等待 %1").arg(pending);
  }
  if (done > 0) {
    parts << tr("完成 %1").arg(done);
  }
  if (failed > 0) {
    parts << tr("失败 %1").arg(failed);
  }
  if (cancelled > 0) {
    parts << tr("取消 %1").arg(cancelled);
  }
  const QString text = parts.join(QStringLiteral(" · "));
  if (summaryLabel->text() != text) {
    summaryLabel->setText(text);
  }
}

void TransferPanel::setExpanded(bool expand, bool animate) {
  if (expanded == expand && (expand ? isVisible() : !isVisible())) {
    return;
  }
  expanded = expand;
  heightAnimation->stop();

  if (expand) {
    show();
    const int target = targetHeight();
    if (!animate) {
      setPanelHeight(target);
      return;
    }
    heightAnimation->setStartValue(panelHeight());
    heightAnimation->setEndValue(target);
    heightAnimation->start();
    return;
  }

  if (!isVisible()) {
    setPanelHeight(kCollapsedHeight);
    return;
  }
  if (!animate) {
    setPanelHeight(kCollapsedHeight);
    hide();
    return;
  }
  heightAnimation->setStartValue(panelHeight());
  heightAnimation->setEndValue(kCollapsedHeight);
  heightAnimation->start();
}

int TransferPanel::panelHeight() const { return height(); }

void TransferPanel::setPanelHeight(int value) {
  setFixedHeight(qMax(0, value));
}

int TransferPanel::targetHeight() const {
  const int available = parentWidget() ? parentWidget()->height() : 640;
  // 大约占文件管理区域的 40%，同时保证任务列表至少有几十像素可见。
  return qBound(200, available * 2 / 5, 340);
}
