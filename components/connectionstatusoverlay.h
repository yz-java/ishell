#ifndef CONNECTIONSTATUSOVERLAY_H
#define CONNECTIONSTATUSOVERLAY_H

#include <QWidget>

class QFrame;
class QLabel;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;

// 覆盖在 SSH 会话页上的连接状态卡片。
//
// 连接中、连接失败、连接断开时显示在终端上方，用中文说明原因和排查建议，
// 并提供“重试 / 关闭标签页”操作；技术错误只放在可复制的详情框里，不再直接
// 混进终端输出。
class ConnectionStatusOverlay : public QWidget {
  Q_OBJECT

 public:
  enum class State { Connecting, Failed, Disconnected };

  explicit ConnectionStatusOverlay(QWidget *parent = nullptr);

  void showConnecting(const QString &target,
                      const QString &hint = QString());
  void showFailure(const QString &target, const QString &reason,
                   const QString &hint, const QString &detail = QString());
  void showDisconnected(const QString &target, const QString &reason);
  void hideOverlay();

  // 自定义次要按钮文案，例如嵌入文件面板时用“收起文件管理”。
  void setCloseButtonText(const QString &text);

 signals:
  void retryRequested();
  void closeRequested();

 protected:
  void paintEvent(QPaintEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;

 private:
  void buildUi();
  void applyState(State state);
  void setDetail(const QString &detail);
  void updateCardWidth();
  void present();

  QFrame *card_ = nullptr;
  QLabel *icon_ = nullptr;
  QLabel *title_ = nullptr;
  QLabel *target_ = nullptr;
  QLabel *reason_ = nullptr;
  QLabel *hint_ = nullptr;
  QPlainTextEdit *detail_ = nullptr;
  QProgressBar *progress_ = nullptr;
  QPushButton *primary_ = nullptr;
  QPushButton *secondary_ = nullptr;
  State state_ = State::Connecting;
  QString closeButtonText_;
};

#endif  // CONNECTIONSTATUSOVERLAY_H
