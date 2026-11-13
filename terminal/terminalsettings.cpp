#include "terminalsettings.h"

#include <QCoreApplication>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QSettings>

namespace {

const char *const kFontFamilyKey = "terminal/fontFamily";
const char *const kFontSizeKey = "terminal/fontSize";
const char *const kScrollbackKey = "terminal/scrollbackLines";
const char *const kTermTypeKey = "terminal/termType";
const char *const kForegroundColorKey = "terminal/foregroundColor";
const char *const kBackgroundColorKey = "terminal/backgroundColor";

QColor opaqueColor(const QColor &color, const QColor &fallback) {
  if (!color.isValid()) {
    return fallback;
  }
  QColor result = color;
  result.setAlpha(255);
  return result;
}

QColor readColor(const QSettings &settings, const char *key,
                 const QColor &fallback) {
  const QString value = settings.value(QLatin1String(key)).toString().trimmed();
  if (value.isEmpty()) {
    return fallback;
  }
  return opaqueColor(QColor(value), fallback);
}

// Families that render both Latin and CJK well in a terminal.
const QStringList &preferredFamilies() {
  static const QStringList families = {
      QStringLiteral("Sarasa Mono SC"),       QStringLiteral("Sarasa Term SC"),
      QStringLiteral("Noto Sans Mono CJK SC"), QStringLiteral("Sarasa Mono TC"),
      QStringLiteral("JetBrains Mono"),       QStringLiteral("Cascadia Mono"),
      QStringLiteral("Consolas"),             QStringLiteral("Menlo"),
      QStringLiteral("Monaco"),               QStringLiteral("DejaVu Sans Mono"),
      QStringLiteral("Liberation Mono"),      QStringLiteral("Noto Mono"),
      QStringLiteral("Ubuntu Mono"),          QStringLiteral("Courier New")};
  return families;
}

}  // namespace

TerminalSettings::TerminalSettings(QObject *parent) : QObject(parent) {
  // A stable location for the settings file, even when the host application
  // never called setOrganizationName()/setApplicationName().
  if (QCoreApplication::organizationName().isEmpty()) {
    QCoreApplication::setOrganizationName(QStringLiteral("ishell"));
  }
  if (QCoreApplication::applicationName().isEmpty()) {
    QCoreApplication::setApplicationName(QStringLiteral("ishell"));
  }
  load();
}

TerminalSettings *TerminalSettings::instance() {
  static TerminalSettings *settings = new TerminalSettings;
  return settings;
}

QFont TerminalSettings::defaultFont() {
  const QStringList available = QFontDatabase().families();
  QString family = QStringLiteral("monospace");
  for (const QString &candidate : preferredFamilies()) {
    if (available.contains(candidate, Qt::CaseInsensitive)) {
      family = candidate;
      break;
    }
  }

  QFont font(family);
  font.setPointSize(11);
  font.setStyleHint(QFont::Monospace);
  font.setFixedPitch(true);
  font.setKerning(false);
  return font;
}

QColor TerminalSettings::defaultForegroundColor() {
  return QColor(0xd0, 0xd0, 0xd0);
}

QColor TerminalSettings::defaultBackgroundColor() {
  return QColor(0x10, 0x14, 0x18);
}

QString TerminalSettings::defaultTermType() {
  return QStringLiteral("xterm-256color");
}

QList<TerminalTypeInfo> TerminalSettings::terminalTypes() {
  QList<TerminalTypeInfo> types;
  types.append({QStringLiteral("xterm-256color"), tr("XTerm 256 色"),
                tr("默认。支持 256 色、备用屏、鼠标和 OSC 52 等 xterm 扩展，"
                   "与 libvterm 的兼容性最好。")});
  types.append({QStringLiteral("xterm"), tr("XTerm"),
                tr("经典 xterm 能力集，不含 256 色扩展，"
                   "适合只识别 xterm 的旧系统。")});
  types.append({QStringLiteral("screen-256color"), tr("Screen 256 色"),
                tr("GNU Screen / tmux 常用的 256 色能力集，"
                   "适合在远端复用 screen/tmux 会话。")});
  types.append({QStringLiteral("screen"), tr("Screen"),
                tr("GNU Screen / tmux 的基础能力集，不含 256 色扩展。")});
  types.append({QStringLiteral("vt220"), tr("VT220"),
                tr("传统 DEC VT220 能力集，兼容较老的 Unix 全屏程序。")});
  types.append({QStringLiteral("vt100"), tr("VT100"),
                tr("传统 DEC VT100 能力集，功能最少，"
                   "仅在兼容极老程序时使用。")});
  types.append({QStringLiteral("ansi"), tr("ANSI"),
                tr("最小 ANSI/ECMA-48 能力集，不依赖 xterm 扩展。")});
  return types;
}

bool TerminalSettings::isSupportedTermType(const QString &termType) {
  const QString trimmed = termType.trimmed();
  for (const TerminalTypeInfo &info : terminalTypes()) {
    if (info.term == trimmed) {
      return true;
    }
  }
  return false;
}

TerminalTypeInfo TerminalSettings::terminalTypeInfo(const QString &termType) {
  const QString trimmed = termType.trimmed();
  for (const TerminalTypeInfo &info : terminalTypes()) {
    if (info.term == trimmed) {
      return info;
    }
  }
  const QString fallback = defaultTermType();
  for (const TerminalTypeInfo &info : terminalTypes()) {
    if (info.term == fallback) {
      return info;
    }
  }
  return TerminalTypeInfo{fallback, fallback, QString()};
}

QStringList TerminalSettings::monospaceFamilies(const QString &currentFamily) {
  const QFontDatabase database;
  QStringList fixedPitch;
  const QStringList all = database.families();
  for (const QString &family : all) {
    if (database.isFixedPitch(family)) {
      fixedPitch.append(family);
    }
  }
  fixedPitch.sort(Qt::CaseInsensitive);

  // Preferred families first, then everything else alphabetically.
  QStringList ordered;
  for (const QString &preferred : preferredFamilies()) {
    for (const QString &family : fixedPitch) {
      if (family.compare(preferred, Qt::CaseInsensitive) == 0) {
        ordered.append(family);
      }
    }
  }
  for (const QString &family : fixedPitch) {
    if (!ordered.contains(family, Qt::CaseInsensitive)) {
      ordered.append(family);
    }
  }

  if (!currentFamily.isEmpty() && !ordered.contains(currentFamily, Qt::CaseInsensitive)) {
    ordered.prepend(currentFamily);
  }
  if (ordered.isEmpty()) {
    ordered.append(currentFamily.isEmpty() ? QStringLiteral("monospace") : currentFamily);
  }
  return ordered;
}

void TerminalSettings::load() {
  font_ = defaultFont();

  QSettings settings;
  const QString family = settings.value(QLatin1String(kFontFamilyKey)).toString();
  const int pointSize = settings.value(QLatin1String(kFontSizeKey), 0).toInt();

  if (!family.isEmpty() &&
      QFontDatabase().families().contains(family, Qt::CaseInsensitive)) {
    font_.setFamily(family);
  }
  if (pointSize >= 6 && pointSize <= 48) {
    font_.setPointSize(pointSize);
  }

  scrollbackLines_ = qBound(0, settings.value(QLatin1String(kScrollbackKey),
                                              defaultScrollbackLines())
                                   .toInt(),
                            100000);

  foregroundColor_ = readColor(settings, kForegroundColorKey,
                               defaultForegroundColor());
  backgroundColor_ = readColor(settings, kBackgroundColorKey,
                               defaultBackgroundColor());

  termType_ = settings.value(QLatin1String(kTermTypeKey), defaultTermType())
                  .toString()
                  .trimmed();
  if (!isSupportedTermType(termType_)) {
    termType_ = defaultTermType();
  }
}

void TerminalSettings::setFont(const QFont &font) {
  QFont normalized = font;
  normalized.setStyleHint(QFont::Monospace);
  normalized.setFixedPitch(true);
  normalized.setKerning(false);
  if (normalized.pointSizeF() <= 0) {
    normalized.setPointSize(11);
  }

  font_ = normalized;

  QSettings settings;
  settings.setValue(QLatin1String(kFontFamilyKey), font_.family());
  settings.setValue(QLatin1String(kFontSizeKey), int(qRound(font_.pointSizeF())));

  emit fontChanged(font_);
}

void TerminalSettings::setForegroundColor(const QColor &color) {
  const QColor normalized = opaqueColor(color, defaultForegroundColor());
  if (normalized == foregroundColor_) {
    return;
  }
  foregroundColor_ = normalized;

  QSettings settings;
  settings.setValue(QLatin1String(kForegroundColorKey),
                    foregroundColor_.name(QColor::HexRgb));

  emit colorsChanged(foregroundColor_, backgroundColor_);
}

void TerminalSettings::setBackgroundColor(const QColor &color) {
  const QColor normalized = opaqueColor(color, defaultBackgroundColor());
  if (normalized == backgroundColor_) {
    return;
  }
  backgroundColor_ = normalized;

  QSettings settings;
  settings.setValue(QLatin1String(kBackgroundColorKey),
                    backgroundColor_.name(QColor::HexRgb));

  emit colorsChanged(foregroundColor_, backgroundColor_);
}

void TerminalSettings::setTermType(const QString &termType) {
  const QString trimmed = termType.trimmed();
  const QString normalized =
      isSupportedTermType(trimmed) ? trimmed : defaultTermType();
  if (normalized == termType_) {
    return;
  }
  termType_ = normalized;

  QSettings settings;
  settings.setValue(QLatin1String(kTermTypeKey), termType_);

  emit termTypeChanged(termType_);
}

void TerminalSettings::setScrollbackLines(int lines) {
  const int clamped = qBound(0, lines, 100000);
  if (clamped == scrollbackLines_) {
    return;
  }
  scrollbackLines_ = clamped;

  QSettings settings;
  settings.setValue(QLatin1String(kScrollbackKey), scrollbackLines_);

  emit scrollbackLinesChanged(scrollbackLines_);
}
