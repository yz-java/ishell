#include "apptheme.h"

#include <QApplication>
#include <QFile>
#include <QFont>
#include <QFontDatabase>
#include <QPalette>
#include <QPushButton>
#include <QStyle>
#include <QStyleFactory>
#include <QStringList>

namespace {

QString uiFontFamily() {
  const QStringList preferred = {
      QStringLiteral("Noto Sans CJK SC"), QStringLiteral("Source Han Sans SC"),
      QStringLiteral("Microsoft YaHei UI"), QStringLiteral("Microsoft YaHei"),
      QStringLiteral("PingFang SC"),       QStringLiteral("Segoe UI"),
      QStringLiteral("Ubuntu"),            QStringLiteral("DejaVu Sans")};
  const QStringList available = QFontDatabase().families();
  for (const QString &family : preferred) {
    if (available.contains(family, Qt::CaseInsensitive)) {
      return family;
    }
  }
  return QApplication::font().family();
}

}  // namespace

void applyAppTheme(QApplication &app) {
  // Fusion keeps the stylesheet's metrics and colours consistent on every
  // platform instead of mixing native/GTK bevels into the flat design.
  if (QStyle *fusion = QStyleFactory::create(QStringLiteral("Fusion"))) {
    app.setStyle(fusion);
  }

  QFont font(uiFontFamily());
  font.setPointSize(10);
  font.setStyleHint(QFont::SansSerif);
  app.setFont(font);

  QPalette palette = app.palette();
  palette.setColor(QPalette::Window, QColor(QStringLiteral("#f1f5f9")));
  palette.setColor(QPalette::WindowText, QColor(QStringLiteral("#1e293b")));
  palette.setColor(QPalette::Base, QColor(QStringLiteral("#ffffff")));
  palette.setColor(QPalette::AlternateBase, QColor(QStringLiteral("#f8fafc")));
  palette.setColor(QPalette::Text, QColor(QStringLiteral("#0f172a")));
  palette.setColor(QPalette::Button, QColor(QStringLiteral("#ffffff")));
  palette.setColor(QPalette::ButtonText, QColor(QStringLiteral("#334155")));
  palette.setColor(QPalette::BrightText, QColor(QStringLiteral("#ffffff")));
  palette.setColor(QPalette::Highlight, QColor(QStringLiteral("#2563eb")));
  palette.setColor(QPalette::HighlightedText, QColor(QStringLiteral("#ffffff")));
  palette.setColor(QPalette::Link, QColor(QStringLiteral("#2563eb")));
  palette.setColor(QPalette::ToolTipBase, QColor(QStringLiteral("#0f172a")));
  palette.setColor(QPalette::ToolTipText, QColor(QStringLiteral("#e2e8f0")));
  palette.setColor(QPalette::Disabled, QPalette::WindowText,
                   QColor(QStringLiteral("#94a3b8")));
  palette.setColor(QPalette::Disabled, QPalette::Text,
                   QColor(QStringLiteral("#94a3b8")));
  palette.setColor(QPalette::Disabled, QPalette::ButtonText,
                   QColor(QStringLiteral("#94a3b8")));
  app.setPalette(palette);

  QFile styleFile(QStringLiteral(":/theme.qss"));
  if (styleFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
    app.setStyleSheet(QString::fromUtf8(styleFile.readAll()));
  }
}

void markPrimaryButton(QPushButton *button) {
  if (!button) {
    return;
  }
  button->setProperty("primary", true);
  if (button->style()) {
    button->style()->unpolish(button);
    button->style()->polish(button);
  }
  button->update();
}
