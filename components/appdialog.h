#ifndef APPDIALOG_H
#define APPDIALOG_H

#include <QDialog>

class QFrame;
class QHBoxLayout;
class QLabel;
class QToolButton;
class QVBoxLayout;
class QWidget;

// 应用内统一风格的无边框对话框基类：
// 白色圆角卡片 + 自绘标题栏（标题、关闭按钮）+ 内容区 + 可选底部按钮区。
// 使用方式：
//   class MyDialog : public AppDialog {
//     MyDialog() { setTitleText(...); setContentWidget(new QWidget...); }
//   };
class AppDialog : public QDialog {
  Q_OBJECT

 public:
  explicit AppDialog(QWidget *parent = nullptr);
  ~AppDialog() override;

  void setTitleText(const QString &title);
  // 以父控件所在顶层窗口为锚点重新居中。
  void centerOnParent();
  // 内容区：直接 addWidget 或整块设置内容控件。
  // 如果内容来自 .ui：ui->setupUi(content) 后，派生类构造函数里还需要
  // 调用 QMetaObject::connectSlotsByName(this)，因为生成的 setupUi 只在
  // 内容控件上做自动连接，找不到对话框自身的 on_* 槽。
  QVBoxLayout *contentLayout() const;
  void setContentWidget(QWidget *content);
  // 可选底部按钮区；调用 footerLayout() 或 setFooterWidget() 后自动显示。
  QHBoxLayout *footerLayout();
  void setFooterWidget(QWidget *footer);

 protected:
  void showEvent(QShowEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;

 private:
  void initUi();
  void updateWindowMask();

  QWidget *header = nullptr;
  QLabel *titleLabel = nullptr;
  QToolButton *closeButton = nullptr;
  QWidget *contentHost = nullptr;
  QVBoxLayout *contentLayout_ = nullptr;
  QWidget *footerHost = nullptr;
  QHBoxLayout *footerLayout_ = nullptr;
  QFrame *footerSeparator = nullptr;

  bool useWindowMask = false;
  bool positioned = false;
  bool dragging = false;
  QPoint dragOffset;
};

#endif  // APPDIALOG_H
