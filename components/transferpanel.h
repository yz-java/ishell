#ifndef TRANSFERPANEL_H
#define TRANSFERPANEL_H

#include <QList>
#include <QString>
#include <QWidget>

class QLabel;
class QProgressBar;
class QPropertyAnimation;
class QPushButton;
class QToolButton;
class QTreeWidget;

// 传输列表里一行的展示数据。真正的任务状态、调度都在 FolderItemWidget，
// 这个面板只负责画，不参与传输。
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

// 文件管理界面底部的传输面板：总进度、实时速率，以及每个任务一行。
// 不独立成窗口，而是嵌在 FolderItemWidget 的底部，展开时从下往上滑出，
// 收起时滑回 0 高度；传输任务仍由 FolderItemWidget 调度。
class TransferPanel : public QWidget {
  Q_OBJECT
  // 动画驱动的高度：内部读写 min/max，保证展开/收起过程中每一步都精确。
  Q_PROPERTY(int panelHeight READ panelHeight WRITE setPanelHeight)

 public:
  explicit TransferPanel(QWidget *parent = nullptr);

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

  bool isExpanded() const { return expanded; }
  // 从底部滑出 / 收回。animate=false 时立即到位（用于初始化和收起后的复位）。
  void setExpanded(bool expanded, bool animate = true);

 signals:
  void addFilesRequested();
  void startRequested();
  void cancelRequested();
  void clearRequested();
  // 点击标题栏的收起按钮：由文件管理界面同步工具栏开关状态。
  void collapseRequested();

 private:
  void initUi();
  void updateButtons();
  // 进度百分比和速率合并到进度条文字里，避免另起一行占空间。
  void updateBarText();
  // 标题栏右侧的摘要，例如“3 个任务 · 进行中 1 · 完成 2”。
  void updateSummary();
  int panelHeight() const;
  void setPanelHeight(int height);
  // 展开后的目标高度：按父控件高度取 40%，限制在 200~340 之间。
  int targetHeight() const;

  QLabel *summaryLabel = nullptr;
  QToolButton *collapseButton = nullptr;
  QProgressBar *progressBar = nullptr;
  QTreeWidget *list = nullptr;
  QPushButton *addButton = nullptr;
  QPushButton *startButton = nullptr;
  QPushButton *cancelButton = nullptr;
  QPushButton *clearButton = nullptr;

  QPropertyAnimation *heightAnimation = nullptr;
  QList<TransferItem> rows;
  QString progressText = QStringLiteral("%p%");
  QString speedText;
  bool expanded = false;
  bool transferring = false;
  bool cancelPending = false;
  bool startEnabled = false;
};

#endif  // TRANSFERPANEL_H
