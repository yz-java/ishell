#ifndef TERMINALSETTINGS_H
#define TERMINALSETTINGS_H

#include <QColor>
#include <QFont>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

// 可选的终端类型。term 是发送给远端主机的 TERM 值，label/description
// 只用于设置界面。
struct TerminalTypeInfo {
  QString term;
  QString label;
  QString description;
};

// Persisted terminal settings (terminal type, font family/point size and
// scrollback capacity), shared by every TerminalWidget and SSH session.
// Stored with QSettings, so a change made in the settings dialog also applies
// to terminals that are already open.  The terminal type is the exception: it
// is sent in the SSH pty request, so it only affects newly opened sessions.
class TerminalSettings : public QObject {
  Q_OBJECT

 public:
  static TerminalSettings *instance();

  QFont font() const { return font_; }
  void setFont(const QFont &font);

  // Default foreground/background colors used for terminal text and cells.
  QColor foregroundColor() const { return foregroundColor_; }
  QColor backgroundColor() const { return backgroundColor_; }
  void setForegroundColor(const QColor &color);
  void setBackgroundColor(const QColor &color);
  static QColor defaultForegroundColor();
  static QColor defaultBackgroundColor();

  // TERM value requested from the remote host (e.g. "xterm-256color").
  // Unsupported values fall back to defaultTermType().
  QString termType() const { return termType_; }
  void setTermType(const QString &termType);
  static QString defaultTermType();
  static QList<TerminalTypeInfo> terminalTypes();
  static TerminalTypeInfo terminalTypeInfo(const QString &termType);
  static bool isSupportedTermType(const QString &termType);

  // Scrollback capacity in lines (0 disables the history buffer).
  int scrollbackLines() const { return scrollbackLines_; }
  void setScrollbackLines(int lines);
  static int defaultScrollbackLines() { return 2000; }

  // The font used on first run (or after "restore defaults").
  static QFont defaultFont();

  // Fixed-pitch families, with |currentFamily| guaranteed to be present even
  // when the font database does not flag it as fixed pitch.
  static QStringList monospaceFamilies(const QString &currentFamily);

 signals:
  void fontChanged(const QFont &font);
  void colorsChanged(const QColor &foreground, const QColor &background);
  void termTypeChanged(const QString &termType);
  void scrollbackLinesChanged(int lines);

 private:
  explicit TerminalSettings(QObject *parent = nullptr);
  void load();

  QFont font_;
  QColor foregroundColor_;
  QColor backgroundColor_;
  QString termType_;
  int scrollbackLines_ = 2000;
};

#endif  // TERMINALSETTINGS_H
