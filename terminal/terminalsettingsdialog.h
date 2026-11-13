#ifndef TERMINALSETTINGSDIALOG_H
#define TERMINALSETTINGSDIALOG_H

#include <QColor>
#include <QDialog>

class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;

// Font family / point size picker for the native terminal.
class TerminalSettingsDialog : public QDialog {
  Q_OBJECT

 public:
  explicit TerminalSettingsDialog(QWidget *parent = nullptr);

 public slots:
  void accept() override;

 private slots:
  void updatePreview();
  void restoreDefaults();
  void chooseColor(bool foreground);
  void updateColorButtons();

 private:
  QFont selectedFont() const;

  QComboBox *termCombo_ = nullptr;
  QComboBox *fontCombo_ = nullptr;
  QSpinBox *sizeSpin_ = nullptr;
  QPushButton *foregroundButton_ = nullptr;
  QPushButton *backgroundButton_ = nullptr;
  QColor foregroundColor_;
  QColor backgroundColor_;
  QLabel *termHint_ = nullptr;
  QSpinBox *scrollbackSpin_ = nullptr;
  QLabel *scrollbackHint_ = nullptr;
  QLabel *preview_ = nullptr;
};

#endif  // TERMINALSETTINGSDIALOG_H
