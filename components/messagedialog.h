#ifndef MESSAGEDIALOG_H
#define MESSAGEDIALOG_H

#include <QDialog>
#include <QString>

class QLabel;
class QPushButton;
class QTextBrowser;
class QToolButton;
class QWidget;

// 与主题一致的消息弹窗，替代 QMessageBox。
// 无系统标题栏，内容放在带阴影的白色圆角卡片里；标题栏可拖动，右上角关闭。
class MessageDialog : public QDialog {
  Q_OBJECT

 public:
  enum class Icon {
    None,
    Information,
    Success,
    Warning,
    Critical,
    Question,
  };

  // 数值与 QMessageBox::StandardButton 保持一致，方便从 QMessageBox 迁移。
  enum StandardButton {
    NoButton = 0x00000000,
    Ok = 0x00000400,
    Cancel = 0x00400000,
    Yes = 0x00004000,
    No = 0x00010000,
  };

  explicit MessageDialog(QWidget *parent = nullptr);
  ~MessageDialog() override;

  void setIcon(Icon icon);
  void setTitleText(const QString &title);
  void setText(const QString &text);
  // 按位组合：Ok / Cancel / Yes / No。
  void setStandardButtons(int buttons);
  void setDefaultButton(StandardButton button);
  void setConfirmButtonText(const QString &text);
  void setCancelButtonText(const QString &text);
  // 删除、覆盖等破坏性操作：确认按钮用红色。
  void setConfirmDestructive(bool destructive);

  StandardButton clickedButton() const { return clickedButton_; }

  // 阻塞显示，返回被点击的按钮；关闭/Esc 视按钮组合返回 No 或 Ok。
  static StandardButton showMessage(QWidget *parent, Icon icon,
                                    const QString &title, const QString &text,
                                    int buttons = Ok,
                                    StandardButton defaultButton = NoButton);

  static StandardButton information(QWidget *parent, const QString &title,
                                    const QString &text, int buttons = Ok,
                                    StandardButton defaultButton = Ok);
  static StandardButton success(QWidget *parent, const QString &title,
                                const QString &text, int buttons = Ok,
                                StandardButton defaultButton = Ok);
  static StandardButton warning(QWidget *parent, const QString &title,
                                const QString &text, int buttons = Ok,
                                StandardButton defaultButton = Ok);
  static StandardButton critical(QWidget *parent, const QString &title,
                                 const QString &text, int buttons = Ok,
                                 StandardButton defaultButton = Ok);
  static StandardButton question(QWidget *parent, const QString &title,
                                 const QString &text, int buttons = Yes | No,
                                 StandardButton defaultButton = No);

  // 常用确认框：确定返回 true，取消/关闭返回 false。
  static bool confirm(QWidget *parent, const QString &title,
                      const QString &text,
                      const QString &confirmText = QStringLiteral("确定"),
                      const QString &cancelText = QStringLiteral("取消"),
                      bool destructive = false);

 protected:
  void showEvent(QShowEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;
  void accept() override;
  void reject() override;

 private:
  void initUi();
  void updateButtons();
  // 按正文 / 标题 / 按钮的宽度计算弹窗宽度，返回正文可用宽度。
  int updateContentWidth();
  void updateBodyHeight();
  int maxBodyHeight() const;
  void updateWindowMask();
  void applyConfirmStyle();
  void onConfirmClicked();
  void onCancelClicked();

  QWidget *header = nullptr;
  QLabel *iconLabel = nullptr;
  QLabel *titleLabel = nullptr;
  QToolButton *closeButton = nullptr;
  QTextBrowser *body = nullptr;
  QPushButton *confirmButton = nullptr;
  QPushButton *cancelButton = nullptr;

  int buttons = Ok;
  StandardButton defaultButton = Ok;
  StandardButton clickedButton_ = NoButton;
  bool destructive = false;
  bool customConfirmText = false;
  bool customCancelText = false;
  bool useWindowMask = false;
  bool positioned = false;
  bool dragging = false;
  QPoint dragOffset;
};

#endif  // MESSAGEDIALOG_H
