#include "terminalsettingsdialog.h"

#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFontMetricsF>
#include <QIcon>
#include <QFormLayout>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSpinBox>
#include <QStyle>
#include <QVBoxLayout>

#include "terminalsettings.h"

TerminalSettingsDialog::TerminalSettingsDialog(QWidget *parent) : QDialog(parent) {
  setWindowTitle(tr("终端设置"));
  setMinimumWidth(560);

  const QFont current = TerminalSettings::instance()->font();
  foregroundColor_ = TerminalSettings::instance()->foregroundColor();
  backgroundColor_ = TerminalSettings::instance()->backgroundColor();

  auto *layout = new QVBoxLayout(this);

  auto *form = new QFormLayout;

  termCombo_ = new QComboBox(this);
  termCombo_->setMinimumContentsLength(22);
  termCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  const QList<TerminalTypeInfo> termTypes = TerminalSettings::terminalTypes();
  for (const TerminalTypeInfo &info : termTypes) {
    termCombo_->addItem(info.label, info.term);
    termCombo_->setItemData(termCombo_->count() - 1, info.description,
                            Qt::ToolTipRole);
  }
  int termIndex =
      termCombo_->findData(TerminalSettings::instance()->termType());
  if (termIndex < 0) {
    termIndex = termCombo_->findData(TerminalSettings::defaultTermType());
  }
  termCombo_->setCurrentIndex(termIndex);
  termCombo_->setToolTip(
      tr("发送给远端主机的 TERM 环境变量，仅对新建会话生效"));
  form->addRow(tr("终端类型"), termCombo_);

  fontCombo_ = new QComboBox(this);
  fontCombo_->setMinimumContentsLength(28);
  fontCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  fontCombo_->addItems(TerminalSettings::monospaceFamilies(current.family()));
  int familyIndex = fontCombo_->findText(current.family(), Qt::MatchFixedString);
  if (familyIndex < 0) {
    fontCombo_->addItem(current.family());
    familyIndex = fontCombo_->count() - 1;
  }
  fontCombo_->setCurrentIndex(familyIndex);
  form->addRow(tr("字体"), fontCombo_);

  sizeSpin_ = new QSpinBox(this);
  sizeSpin_->setRange(6, 48);
  sizeSpin_->setSuffix(tr(" pt"));
  sizeSpin_->setValue(current.pointSize() > 0 ? current.pointSize() : 11);
  form->addRow(tr("字号"), sizeSpin_);

  foregroundButton_ = new QPushButton(this);
  foregroundButton_->setObjectName(QStringLiteral("foregroundColorButton"));
  foregroundButton_->setMinimumWidth(130);
  foregroundButton_->setToolTip(tr("点击选择终端默认文字颜色"));
  connect(foregroundButton_, &QPushButton::clicked, this,
          [this]() { chooseColor(true); });
  form->addRow(tr("文字颜色"), foregroundButton_);

  backgroundButton_ = new QPushButton(this);
  backgroundButton_->setObjectName(QStringLiteral("backgroundColorButton"));
  backgroundButton_->setMinimumWidth(130);
  backgroundButton_->setToolTip(
      tr("点击选择终端背景色；浅色背景建议同时调整文字颜色"));
  connect(backgroundButton_, &QPushButton::clicked, this,
          [this]() { chooseColor(false); });
  form->addRow(tr("背景色"), backgroundButton_);
  updateColorButtons();

  scrollbackSpin_ = new QSpinBox(this);
  scrollbackSpin_->setRange(0, 100000);
  scrollbackSpin_->setSingleStep(500);
  scrollbackSpin_->setSuffix(tr(" 行"));
  scrollbackSpin_->setSpecialValueText(tr("不保留"));
  scrollbackSpin_->setValue(TerminalSettings::instance()->scrollbackLines());
  scrollbackSpin_->setToolTip(tr("0 表示不保留历史输出"));
  form->addRow(tr("回滚行数"), scrollbackSpin_);
  layout->addLayout(form);

  termHint_ = new QLabel(this);
  termHint_->setWordWrap(true);
  termHint_->setStyleSheet(QStringLiteral("color: #64748b;"));
  layout->addWidget(termHint_);

  scrollbackHint_ = new QLabel(this);
  scrollbackHint_->setStyleSheet(QStringLiteral("color: #64748b;"));
  layout->addWidget(scrollbackHint_);

  auto *previewTitle = new QLabel(tr("预览"), this);
  layout->addWidget(previewTitle);

  preview_ = new QLabel(this);
  preview_->setTextFormat(Qt::PlainText);
  preview_->setWordWrap(false);
  preview_->setMinimumHeight(200);
  preview_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  preview_->setStyleSheet(QStringLiteral(
      "QLabel { background: #101418; color: #d0d0d0; padding: 10px;"
      " border: 1px solid #2a3138; }"));
  layout->addWidget(preview_, 1);

  auto *buttons = new QDialogButtonBox(
      QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  QPushButton *resetButton = buttons->addButton(tr("恢复默认"),
                                                QDialogButtonBox::ResetRole);
  if (QPushButton *okButton = buttons->button(QDialogButtonBox::Ok)) {
    okButton->setDefault(true);
    okButton->setProperty("primary", true);
    okButton->style()->unpolish(okButton);
    okButton->style()->polish(okButton);
  }
  connect(buttons, &QDialogButtonBox::accepted, this, &TerminalSettingsDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect(resetButton, &QPushButton::clicked, this,
          &TerminalSettingsDialog::restoreDefaults);
  layout->addWidget(buttons);

  connect(termCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
          &TerminalSettingsDialog::updatePreview);
  connect(fontCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
          &TerminalSettingsDialog::updatePreview);
  connect(sizeSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this,
          &TerminalSettingsDialog::updatePreview);
  connect(scrollbackSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this,
          &TerminalSettingsDialog::updatePreview);

  updatePreview();
  resize(660, 620);
}

QFont TerminalSettingsDialog::selectedFont() const {
  QFont font = TerminalSettings::instance()->font();
  const QString family = fontCombo_->currentText();
  if (!family.isEmpty()) {
    font.setFamily(family);
  }
  font.setPointSize(sizeSpin_->value());
  return font;
}

void TerminalSettingsDialog::updatePreview() {
  const QFont font = selectedFont();
  preview_->setFont(font);
  preview_->setStyleSheet(
      QStringLiteral("QLabel { background: %1; color: %2; padding: 10px;"
                     " border: 1px solid #2a3138; }")
          .arg(backgroundColor_.name(QColor::HexRgb),
               foregroundColor_.name(QColor::HexRgb)));

  const TerminalTypeInfo termInfo = TerminalSettings::terminalTypeInfo(
      termCombo_ ? termCombo_->currentData().toString() : QString());
  if (termHint_) {
    termHint_->setText(
        tr("%1：%2（该设置对新建 SSH 会话生效）")
            .arg(termInfo.label, termInfo.description));
  }

  const QFontMetricsF metrics(font);
  const QString sample =
      QStringLiteral("$ echo $TERM\n") + termInfo.term +
      QStringLiteral("\n$ ls -la\n"
                     "drwxr-xr-x  3 user user 4096 终端示例 0123\n"
                     "中文注释：等宽字体对齐检查 Check 0123456789\n"
                     "$ █");
  preview_->setText(sample + QStringLiteral("\n\n")
                    + tr("单元格 %1 x %2 px，%3 列 x %4 行（按 1000x600 估算）")
                          .arg(QString::number(metrics.horizontalAdvance(QLatin1Char('W')),
                                                'f', 1))
                          .arg(QString::number(metrics.height(), 'f', 1))
                          .arg(int(1000.0 / qMax<qreal>(1.0, metrics.horizontalAdvance(QLatin1Char('W')))))
                          .arg(int(600.0 / qMax<qreal>(1.0, metrics.height()))));

  const int columns =
      qMax(1, int(1000.0 / qMax<qreal>(1.0, metrics.horizontalAdvance(QLatin1Char('W')))));
  const int lines = scrollbackSpin_ ? scrollbackSpin_->value() : 0;
  if (scrollbackHint_) {
    if (lines <= 0) {
      scrollbackHint_->setText(tr("不保留历史输出（回滚功能关闭）"));
    } else {
      const double megabytes = double(lines) * columns * 40.0 / (1024.0 * 1024.0);
      scrollbackHint_->setText(
          tr("回滚区约 %1 MB（按 %2 列、每行 40 字节估算）")
              .arg(megabytes, 0, 'f', 1)
              .arg(columns));
    }
  }
}

void TerminalSettingsDialog::restoreDefaults() {
  const QFont defaults = TerminalSettings::defaultFont();
  int index = fontCombo_->findText(defaults.family(), Qt::MatchFixedString);
  if (index >= 0) {
    fontCombo_->setCurrentIndex(index);
  }
  sizeSpin_->setValue(defaults.pointSize());
  int termIndex =
      termCombo_->findData(TerminalSettings::defaultTermType());
  if (termIndex >= 0) {
    termCombo_->setCurrentIndex(termIndex);
  }
  scrollbackSpin_->setValue(TerminalSettings::defaultScrollbackLines());
  foregroundColor_ = TerminalSettings::defaultForegroundColor();
  backgroundColor_ = TerminalSettings::defaultBackgroundColor();
  updateColorButtons();
  updatePreview();
}

void TerminalSettingsDialog::chooseColor(bool foreground) {
  const QColor initial = foreground ? foregroundColor_ : backgroundColor_;
  const QColor selected = QColorDialog::getColor(
      initial, this, foreground ? tr("选择文字颜色") : tr("选择背景色"));
  if (!selected.isValid()) {
    return;
  }

  QColor normalized = selected;
  normalized.setAlpha(255);
  if (foreground) {
    foregroundColor_ = normalized;
  } else {
    backgroundColor_ = normalized;
  }
  updateColorButtons();
  updatePreview();
}

void TerminalSettingsDialog::updateColorButtons() {
  const auto applyColor = [](QPushButton *button, const QColor &color) {
    QPixmap swatch(28, 16);
    swatch.fill(color);
    {
      QPainter painter(&swatch);
      painter.setPen(QColor(0, 0, 0, 90));
      painter.drawRect(swatch.rect().adjusted(0, 0, -1, -1));
    }
    button->setIcon(QIcon(swatch));
    button->setIconSize(QSize(28, 16));
    button->setText(color.name(QColor::HexRgb).toUpper());
  };

  if (foregroundButton_) {
    applyColor(foregroundButton_, foregroundColor_);
  }
  if (backgroundButton_) {
    applyColor(backgroundButton_, backgroundColor_);
  }
}

void TerminalSettingsDialog::accept() {
  TerminalSettings::instance()->setFont(selectedFont());
  TerminalSettings::instance()->setForegroundColor(foregroundColor_);
  TerminalSettings::instance()->setBackgroundColor(backgroundColor_);
  if (termCombo_) {
    TerminalSettings::instance()->setTermType(
        termCombo_->currentData().toString());
  }
  TerminalSettings::instance()->setScrollbackLines(scrollbackSpin_->value());
  QDialog::accept();
}
