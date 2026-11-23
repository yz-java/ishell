#ifndef FOLDERITEMWIDGET_H
#define FOLDERITEMWIDGET_H

#include <QElapsedTimer>
#include <QList>
#include <QString>
#include <QWidget>

#include "fileinfo.h"
#include "transferpanel.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QResizeEvent;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;
class ConfirmDialog;
class SFTPClient;

class FolderItemWidget : public QWidget {
  Q_OBJECT

 public:
  enum FileColumn {
    NameColumn = 0,
    SizeColumn,
    LinkCountColumn,
    TypeColumn,
    PermissionColumn,
    OwnerColumn,
    PathColumn,
    ModifiedColumn,
    ColumnCount
  };

  enum FileOption {
    DEFAULT = 0,
    MKDIR,
    RENAME,
  };

  // 传输协议：SFTP（默认）或真正的 SCP。
  enum class TransferProtocol {
    Sftp = 0,
    Scp = 1,
  };

  FolderItemWidget(QWidget *parent, SFTPClient *sftpClient);
  ~FolderItemWidget() override;

  // 切换到指定目录并请求刷新列表。
  void navigateTo(const QString &dirPath);

  // 当前目录（已规范化）。
  QString currentDir() const { return currentDirPath; }

  // 根据 FileInfo_S 创建一行；供本控件和 SftpDialog 的目录树复用。
  static QTreeWidgetItem *createFileItem(QTreeWidgetItem *parent,
                                         const FileInfo_S &info);

 signals:
  // 当前目录已成功切换（刷新同一目录不会重复发出）。独立文件管理页签
  // 据此把左侧目录树展开并选中到当前目录。
  void directoryChanged(const QString &dirPath);

 private:
  // 传输任务状态；传输列表里每一行对应一个任务。
  enum TransferState {
    TransferPending = 0,
    TransferRunning,
    TransferDone,
    TransferFailed,
    TransferCancelled,
  };

  // 一个上传/下载任务。上传按队列串行执行（同一时刻只有一个 Running），
  // 下载目前是单任务。
  struct TransferTask {
    bool upload = true;
    QString name;
    QString localPath;  // 上传：本地源文件；下载：本地目标文件
    QString remotePath;
    qint64 totalSize = 0;  // 0 表示未知
    qint64 doneSize = 0;
    TransferState state = TransferPending;
    QString message;                  // 失败原因
    QTreeWidgetItem *item = nullptr;  // 列表里对应的行
  };

  void initUi();
  void connectClient();
  void refresh();
  void setTransferBusy(bool busy);
  // 传输开始时复位速率显示与取消状态；结束（含失败/取消）时收尾。
  void beginTransfer(bool upload);
  void endTransfer();
  void updateProgress(qint64 totalSize, qint64 currentSize,
                      qint64 bytesPerSecond);
  // 按 lastRate/progressIsUpload 刷新速率标签；-1 表示样本不足。
  void updateSpeedLabel();

  // 传输队列：任务的增删、列表行刷新、串行调度与整批收尾。
  void appendTask(const TransferTask &task);
  void updateTaskRow(int index);
  void updateOverallProgress();
  // 任务状态 -> 展示数据（TransferPanel 只认这个结构）。
  TransferItem toTransferItem(const TransferTask &task) const;
  // 底部传输面板的展开/收起，并同步工具栏开关。
  void setTransferPanelVisible(bool visible);
  // 窄面板下把工具栏按钮收成图标，避免挤出可视区域。
  void updateToolbarForWidth();
  // 清掉任务和面板内容，但不改变展开状态（重新入队时避免闪一下）。
  void resetTransferState();
  void cancelActiveTransfer();
  // 队列里是否有等待中的任务（决定“开始上传”是否可点）。
  bool hasPendingTask() const;
  void updateStartButton();
  // “开始上传”：把等待中的任务交给串行调度。
  void startPendingUploads();
  int startNextPendingTask();
  void startTask(int index);
  void completeActiveTask(TransferState state, const QString &message);
  void finishBatch();
  void markPendingCancelled();
  void clearTasks();

  void onDirectoryLoaded(const QString &dirPath,
                         const QList<FileInfo_S> &entries);

  void chooseFilesAndUpload();
  void enqueueUploads(const QStringList &localPaths);
  void startDownload(const QString &remotePath, const QString &localPath);
  void fileDownload(const QString &remotePath);

  void createFolder();
  void renameSelected();
  void deleteSelected();
  void deleteItems(const QList<QTreeWidgetItem *> &items);

  // 嵌入底部的传输面板：进度、速率、任务列表都在里面。
  TransferPanel *transferPanel = nullptr;
  // 工具栏上的“传输队列”开关，和面板展开状态保持同步。
  QPushButton *transferToggleButton = nullptr;
  // 传输中若长时间没有新样本来，说明卡住了，用它把速率刷成 0。
  QTimer *speedWatchdog = nullptr;
  QLabel *protocolLabel_ = nullptr;
  QComboBox *protocolCombo_ = nullptr;
  QTreeWidget *treeView = nullptr;
  QLineEdit *currentDirEdit = nullptr;
  QPushButton *returnButton = nullptr;
  QPushButton *gotoButton = nullptr;
  ConfirmDialog *confirmDialog = nullptr;
  SFTPClient *sftpClient = nullptr;

  QString currentDirPath = QStringLiteral("/");
  // 上一次发出 directoryChanged 的目录，用来过滤刷新产生的重复信号。
  QString notifiedDirPath;
  FileOption fileOption = FileOption::DEFAULT;
  TransferProtocol transferProtocol_ = TransferProtocol::Sftp;

  QList<TransferTask> transferTasks;
  int activeTask = -1;  // 正在传输的任务下标，-1 表示空闲
  bool transferInProgress = false;
  // 队列是否已被“开始上传”放行：只有放行后才会自动接着传下一个。
  bool batchArmed = false;

  // 速率显示状态：lastRate 来自工作线程的滑动窗口平均速率，< 0 表示未知。
  qint64 lastRate = -1;
  QElapsedTimer lastSampleClock;
  bool cancelRequested = false;
  bool progressIsUpload = false;

 protected:
  bool eventFilter(QObject *watched, QEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;
  void dragEnterEvent(QDragEnterEvent *event) override;
  void dragMoveEvent(QDragMoveEvent *event) override;
  void dropEvent(QDropEvent *event) override;

 private slots:
  void popMenu(const QPoint &position);
  void jumpDir();
};

#endif  // FOLDERITEMWIDGET_H
