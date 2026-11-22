#ifndef SESSIONTABS_H
#define SESSIONTABS_H

#include <QWidget>

class QHBoxLayout;
class QIcon;
class QScrollArea;
class QStackedWidget;
class QTabBar;
class QToolButton;

class SessionTabs : public QWidget {
  Q_OBJECT

 public:
  explicit SessionTabs(QWidget *parent = nullptr);

  void setLeadingWidget(QWidget *widget);
  int count() const;
  int indexOf(QWidget *page) const;
  QWidget *widget(int index) const;
  int addTab(QWidget *page, const QIcon &icon, const QString &title);
  int insertTab(int index, QWidget *page, const QIcon &icon,
                const QString &title);
  void removeTab(int index);
  void setCurrentIndex(int index);
  QString tabText(int index) const;
  QIcon tabIcon(int index) const;
  QString tabToolTip(int index) const;
  void setTabToolTip(int index, const QString &tooltip);

 signals:
  void tabCloseRequested(int index);
  void newTabRequested();

 protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

 private:
  void updateStripSize();
  void revealCurrentTab();

  QWidget *leadingHost_;
  QHBoxLayout *leadingLayout_;
  QWidget *tabControls_;
  QScrollArea *scrollArea_;
  QWidget *content_;
  QWidget *dock_;
  QToolButton *inlineAdd_;
  QTabBar *bar_;
  QStackedWidget *pages_;
};

#endif  // SESSIONTABS_H
