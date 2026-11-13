#ifndef TRANSFERDIALOG_H
#define TRANSFERDIALOG_H

#include <QDialog>
#include <QString>

class QLabel;
class QProgressBar;
class QPushButton;
class QTreeWidget;

// 传输列表里一行的展示数据。真正的任务状态、调度都在 FolderItemWidget，
// 这个窗口只负责画，不参与传输。
struct TransferItem {
  enum State {
    Pending = 0,
    Running,
    Done,
    Failed,
    Cancelled,
  };

  bool upload = true;
  QString name;
  qint64 totalSize = 0;  // 0 表示未知
  qint64 doneSize = 0;
  State state = Pending;
  QString message;  // 失败原因
};

// 独立的传输窗口：总进度、实时速率，以及每个任务一行。
// 非模态；关闭只是隐藏，传输继续进行，下次有任务时自动再显示。
class TransferDialog : public QDialog {
  Q_OBJECT

 public:
  explicit TransferDialog(QWidget *parent = nullptr);

  int rowCount() const;
  // 追加一行，返回行号（与任务下标一一对应）。
  int appendRow(const TransferItem &item);
  void updateRow(int row, const TransferItem &item);
  void clearRows();

  // totalSize 为 0 时只显示百分比。
  void setOverallProgress(qint64 doneSize, qint64 totalSize);
  // known 为 false 表示还算不出速率；upload 决定箭头方向。
  void setSpeed(qint64 bytesPerSecond, bool known, bool upload);
  void clearSpeed();
  // 传输中/空闲：决定“取消”“清空”的可用性。
  void setTransferring(bool transferring);
  // 是否有排队中的文件：决定“开始上传”的可用性。
  void setStartEnabled(bool enabled);
  // 已发出取消请求：按钮变灰并显示“取消中…”。
  void setCancelPending(bool pending);

 signals:
  void addFilesRequested();
  void startRequested();
  void cancelRequested();
  void clearRequested();

 private:
  void updateButtons();

  QProgressBar *progressBar = nullptr;
  QLabel *speedLabel = nullptr;
  QTreeWidget *list = nullptr;
  QPushButton *addButton = nullptr;
  QPushButton *startButton = nullptr;
  QPushButton *cancelButton = nullptr;
  QPushButton *clearButton = nullptr;
  bool transferring = false;
  bool cancelPending = false;
  bool startEnabled = false;
};

#endif  // TRANSFERDIALOG_H
