#include "transferdialog.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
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
  return TransferDialog::tr("%1/s").arg(formatFileSize(bytesPerSecond));
}

}  // namespace

TransferDialog::TransferDialog(QWidget *parent) : QDialog(parent) {
  setWindowTitle(tr("传输队列"));
  setModal(false);
  setSizeGripEnabled(true);
  resize(760, 380);

  QVBoxLayout *layout = new QVBoxLayout(this);

  QHBoxLayout *controlLayout = new QHBoxLayout;
  progressBar = new QProgressBar(this);
  progressBar->setTextVisible(true);
  progressBar->setFormat(QStringLiteral("%p%"));

  speedLabel = new QLabel(this);
  speedLabel->setMinimumWidth(110);
  speedLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

  // 传输中目录树被禁用（避免阻塞式调用和传输抢同一个会话），
  // 但“添加文件”始终可用，可以继续往队列里追加。
  addButton = new QPushButton(tr("添加文件"), this);
  addButton->setFixedHeight(30);
  connect(addButton, &QPushButton::clicked, this,
          &TransferDialog::addFilesRequested);

  // 默认只入队不自动传，由这个按钮开闸。
  startButton = new QPushButton(tr("开始上传"), this);
  startButton->setFixedHeight(30);
  startButton->setToolTip(tr("开始传输队列中等待的文件"));
  connect(startButton, &QPushButton::clicked, this,
          &TransferDialog::startRequested);

  cancelButton = new QPushButton(tr("取消"), this);
  cancelButton->setFixedHeight(30);
  cancelButton->setToolTip(tr("取消当前文件，并放弃队列中其余文件"));
  connect(cancelButton, &QPushButton::clicked, this,
          &TransferDialog::cancelRequested);

  clearButton = new QPushButton(tr("清空"), this);
  clearButton->setFixedHeight(30);
  clearButton->setToolTip(tr("清除已结束的传输记录并关闭窗口"));
  connect(clearButton, &QPushButton::clicked, this,
          &TransferDialog::clearRequested);

  controlLayout->addWidget(progressBar, 1);
  controlLayout->addWidget(speedLabel);
  controlLayout->addWidget(addButton);
  controlLayout->addWidget(startButton);
  controlLayout->addWidget(cancelButton);
  controlLayout->addWidget(clearButton);

  list = new QTreeWidget(this);
  list->setColumnCount(4);
  list->setHeaderLabels(QStringList()
                        << tr("文件名") << tr("大小") << tr("进度") << tr("状态"));
  list->setRootIsDecorated(false);
  list->setUniformRowHeights(true);
  list->setSelectionMode(QAbstractItemView::NoSelection);
  list->setAlternatingRowColors(true);
  list->header()->setStretchLastSection(false);
  list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  list->setColumnWidth(1, 90);
  list->setColumnWidth(2, 170);
  list->setColumnWidth(3, 200);

  layout->addLayout(controlLayout);
  layout->addWidget(list, 1);

  updateButtons();
}

int TransferDialog::rowCount() const { return list->topLevelItemCount(); }

int TransferDialog::appendRow(const TransferItem &item) {
  QTreeWidgetItem *row = new QTreeWidgetItem(list);
  const int index = list->topLevelItemCount() - 1;
  updateRow(index, item);
  row->setToolTip(0, item.name);
  return index;
}

void TransferDialog::updateRow(int row, const TransferItem &item) {
  if (row < 0 || row >= list->topLevelItemCount()) {
    return;
  }
  QTreeWidgetItem *itemWidget = list->topLevelItem(row);

  itemWidget->setText(0, item.name);
  itemWidget->setText(1, item.totalSize > 0 ? formatFileSize(item.totalSize)
                                           : QStringLiteral("-"));

  QString progressText = QStringLiteral("-");
  QString stateText;
  switch (item.state) {
    case TransferItem::Running:
      if (item.totalSize > 0) {
        const int percent =
            int(qMin<qint64>(100, item.doneSize * 100 / item.totalSize));
        progressText = QStringLiteral("%1%  (%2 / %3)")
                           .arg(percent)
                           .arg(formatFileSize(item.doneSize),
                                formatFileSize(item.totalSize));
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
  itemWidget->setText(2, progressText);
  itemWidget->setText(3, stateText);

  // 失败标红、完成标绿，一眼能扫到异常。
  QBrush brush = list->palette().text();
  if (item.state == TransferItem::Failed) {
    brush = QBrush(QColor(0xd9, 0x53, 0x4f));
  } else if (item.state == TransferItem::Done) {
    brush = QBrush(QColor(0x5c, 0xb8, 0x5c));
  }
  itemWidget->setForeground(3, brush);
}

void TransferDialog::clearRows() { list->clear(); }

void TransferDialog::setOverallProgress(qint64 doneSize, qint64 totalSize) {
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

void TransferDialog::setSpeed(qint64 bytesPerSecond, bool known, bool upload) {
  if (!known) {
    speedLabel->setText(upload ? tr("↑ 计算中…") : tr("↓ 计算中…"));
    return;
  }
  const QString arrow = upload ? QStringLiteral("↑") : QStringLiteral("↓");
  speedLabel->setText(tr("%1 %2").arg(arrow, formatSpeed(bytesPerSecond)));
}

void TransferDialog::setTransferring(bool transferring) {
  this->transferring = transferring;
  if (transferring) {
    cancelPending = false;
  }
  updateButtons();
}

void TransferDialog::setStartEnabled(bool enabled) {
  startEnabled = enabled;
  updateButtons();
}

void TransferDialog::clearSpeed() { speedLabel->clear(); }

void TransferDialog::setCancelPending(bool pending) {
  cancelPending = pending;
  updateButtons();
}

void TransferDialog::updateButtons() {
  cancelButton->setEnabled(transferring && !cancelPending);
  cancelButton->setText(cancelPending ? tr("取消中…") : tr("取消"));
  clearButton->setEnabled(!transferring);
  addButton->setEnabled(true);
  startButton->setEnabled(startEnabled && !transferring);
}
