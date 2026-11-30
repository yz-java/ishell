// term-demo: exercises TerminalWidget without any SSH layer.
//
//   term-demo                       interactive demo, echoes key bytes
//   term-demo --shell               runs $SHELL in a local pty (Unix only)
//   term-demo --screenshot out.png  renders one frame and exits (headless)
//   term-demo --script file.bin     feeds raw bytes from a file
//
// Server side:  TERM=xterm-256color is expected.

#include <QApplication>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QKeyEvent>
#include <QScrollBar>
#include <QPainter>
#include <QTimer>
#include <QDebug>

#include "terminalsettings.h"
#include "terminalsettingsdialog.h"
#include "termwidget.h"

#ifdef Q_OS_UNIX
#include "ptyprocess.h"
#endif

namespace {

// Terminal cell width of a string: CJK / full-width glyphs occupy two cells.
int displayWidth(const QString &text) {
  int width = 0;
  for (int i = 0; i < text.size(); ++i) {
    const ushort u = text.at(i).unicode();
    const bool wide = (u >= 0x1100 && u <= 0x115F) || (u >= 0x2E80 && u <= 0xA4CF) ||
                      (u >= 0xAC00 && u <= 0xD7A3) || (u >= 0xF900 && u <= 0xFAFF) ||
                      (u >= 0xFE30 && u <= 0xFE4F) || (u >= 0xFF00 && u <= 0xFF60) ||
                      (u >= 0xFFE0 && u <= 0xFFE6);
    width += wide ? 2 : 1;
  }
  return width;
}

// A canned screen that shows colors, attributes and CJK width handling.
QByteArray demoScript() {
  QString text;
  text += QStringLiteral("\x1b[2J\x1b[H");

  text += QStringLiteral("\x1b[1;38;5;39m  ishell  \x1b[0m");
  text += QStringLiteral(
      "\x1b[38;5;245m原生终端  ·  libvterm 0.3.3 + QPainter\x1b[0m\r\n");
  text += QStringLiteral("\x1b[38;5;240m");
  text += QString(74, QChar(0x2500));
  text += QStringLiteral("\x1b[0m\r\n");

  text += QStringLiteral("\x1b[1m16 色\x1b[0m   ");
  for (int i = 0; i < 8; ++i) {
    text += QStringLiteral("\x1b[%1m   \x1b[0m").arg(40 + i);
  }
  text += QLatin1Char(' ');
  for (int i = 0; i < 8; ++i) {
    text += QStringLiteral("\x1b[%1m   \x1b[0m").arg(100 + i);
  }
  text += QStringLiteral("\r\n");

  text += QStringLiteral("\x1b[1m256 色\x1b[0m  ");
  for (int i = 16; i < 52; ++i) {
    text += QStringLiteral("\x1b[48;5;%1m \x1b[0m").arg(i);
  }
  text += QStringLiteral("\r\n");

  text += QStringLiteral("\x1b[1m真彩色\x1b[0m  ");
  for (int i = 0; i < 40; ++i) {
    const int r = 255 - i * 6;
    const int g = i * 6;
    const int b = 96 + (i % 3) * 40;
    text += QStringLiteral("\x1b[48;2;%1;%2;%3m \x1b[0m").arg(r).arg(g).arg(b);
  }
  text += QStringLiteral("\r\n");

  text += QStringLiteral(
      "\x1b[1m粗体\x1b[0m  \x1b[3m斜体\x1b[0m  \x1b[4m下划线\x1b[0m  "
      "\x1b[7m反显\x1b[0m  \x1b[9m删除线\x1b[0m  \x1b[38;5;245m灰色\x1b[0m\r\n");

  text += QStringLiteral("\x1b[1m中文宽度\x1b[0m  ");
  text += QStringLiteral("汉字占 2 列 · abcdefg · 混合 CJK+ASCII 对齐检查\r\n");

  text += QStringLiteral("\x1b[38;5;240m");
  const int boxInnerWidth = 64;
  text += QStringLiteral("+") + QString(boxInnerWidth, QLatin1Char('-')) +
          QStringLiteral("+\r\n");
  const QStringList boxLines = {
      QStringLiteral("libvterm 负责解析转义序列，QPainter 负责绘制单元格"),
      QStringLiteral("scrollback / 选择复制 / 鼠标上报 / bracketed paste 均已接入"),
      QStringLiteral("中文按 2 列宽绘制，缺少等宽中文字体时自动缩放")};
  for (const QString &boxLine : boxLines) {
    text += QStringLiteral("|") + boxLine;
    text += QString(qMax(0, boxInnerWidth - displayWidth(boxLine)),
                    QLatin1Char(' '));
    text += QStringLiteral("|\r\n");
  }
  text += QStringLiteral("+") + QString(boxInnerWidth, QLatin1Char('-')) +
          QStringLiteral("+\r\n");
  text += QStringLiteral("\x1b[0m");

  text += QStringLiteral(
      "\r\n\x1b[38;5;245m按键会以转义文本回显，可据此核对 keymap。"
      "Ctrl+Shift+C/V 复制粘贴，滚轮查看回滚。\x1b[0m\r\n");
  text += QStringLiteral("\x1b[1;32m$\x1b[0m ");

  return text.toUtf8();
}

int runSelfTest(TerminalWidget *terminal) {
  int failures = 0;
  QByteArray captured;
  QObject::connect(terminal, &TerminalWidget::input, terminal,
                   [&captured](const QByteArray &bytes) { captured += bytes; });

  auto press = [&](int key, Qt::KeyboardModifiers modifiers, const QString &text) {
    captured.clear();
    QKeyEvent event(QEvent::KeyPress, key, modifiers, text);
    QApplication::sendEvent(terminal, &event);
    return captured;
  };

  auto expect = [&](const QString &name, const QByteArray &actual,
                    const QByteArray &expected) {
    if (actual == expected) {
      qInfo().noquote() << "PASS" << name;
    } else {
      ++failures;
      qWarning().noquote() << "FAIL" << name << "got" << actual.toHex()
                           << "expected" << expected.toHex();
    }
  };

  expect(QStringLiteral("key Up"), press(Qt::Key_Up, Qt::NoModifier, QString()),
         QByteArray("\x1b[A"));
  expect(QStringLiteral("key Ctrl+Up"), press(Qt::Key_Up, Qt::ControlModifier, QString()),
         QByteArray("\x1b[1;5A"));
  expect(QStringLiteral("key F5"), press(Qt::Key_F5, Qt::NoModifier, QString()),
         QByteArray("\x1b[15~"));
  expect(QStringLiteral("key Home"), press(Qt::Key_Home, Qt::NoModifier, QString()),
         QByteArray("\x1b[H"));
  expect(QStringLiteral("key Enter"), press(Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r")),
         QByteArray("\r"));
  expect(QStringLiteral("key Backspace"), press(Qt::Key_Backspace, Qt::NoModifier, QString()),
         QByteArray("\x7f"));
  expect(QStringLiteral("key Shift+Tab"), press(Qt::Key_Backtab, Qt::ShiftModifier, QString()),
         QByteArray("\x1b[Z"));
  expect(QStringLiteral("key Ctrl+C"), press(Qt::Key_C, Qt::ControlModifier, QStringLiteral("\x03")),
         QByteArray("\x03"));
  expect(QStringLiteral("key Alt+x"), press(Qt::Key_X, Qt::AltModifier, QStringLiteral("x")),
         QByteArray("\x1bx"));
  expect(QStringLiteral("key UTF-8 char"),
         press(Qt::Key_unknown, Qt::NoModifier, QString::fromUtf8("\xe6\xb1\x89")),
         QByteArray("\xe6\xb1\x89"));

  // IME: the preedit is an overlay, the commit produces terminal input.
  {
    QList<QInputMethodEvent::Attribute> attributes;
    attributes.append(QInputMethodEvent::Attribute(QInputMethodEvent::Cursor, 2, 1,
                                                   QVariant()));
    QInputMethodEvent ime(QStringLiteral("ni"), attributes);
    QApplication::sendEvent(terminal, &ime);
    if (terminal->preeditText() == QStringLiteral("ni")) {
      qInfo().noquote() << "PASS IME preedit";
    } else {
      ++failures;
      qWarning() << "FAIL IME preedit, got" << terminal->preeditText();
    }

    captured.clear();
    QInputMethodEvent commit;
    commit.setCommitString(QString::fromUtf8("\xe4\xbd\xa0"));
    QApplication::sendEvent(terminal, &commit);
    expect(QStringLiteral("IME commit"), captured, QByteArray("\xe4\xbd\xa0"));
    if (terminal->preeditText().isEmpty()) {
      qInfo().noquote() << "PASS IME preedit cleared on commit";
    } else {
      ++failures;
      qWarning() << "FAIL IME preedit still" << terminal->preeditText();
    }
  }

  // A UTF-8 sequence split across two writes must not be mangled.
  terminal->feed(QByteArray("A\xe6", 2));
  terminal->feed(QByteArray("\xb1\x89", 2));
  const QString screen = terminal->screenText();
  if (!screen.startsWith(QString::fromUtf8("A\xe6\xb1\x89"))) {
    ++failures;
    qWarning().noquote() << "FAIL split UTF-8 feed, screen starts with" << screen.left(8);
  } else {
    qInfo().noquote() << "PASS split UTF-8 feed";
  }

  terminal->feed(QByteArray("\x1b]0;selftest-title\x07"));
  if (terminal->title() != QStringLiteral("selftest-title")) {
    ++failures;
    qWarning() << "FAIL OSC title, got" << terminal->title();
  } else {
    qInfo().noquote() << "PASS OSC title";
  }

  const int columnsBefore = terminal->columns();
  const int rowsBefore = terminal->rows();
  terminal->resize(320, 200);
  if (terminal->columns() >= columnsBefore || terminal->rows() >= rowsBefore) {
    ++failures;
    qWarning() << "FAIL resize:" << columnsBefore << "x" << rowsBefore << "->"
               << terminal->columns() << "x" << terminal->rows();
  } else {
    qInfo().noquote() << "PASS resize grid" << terminal->columns() << "x"
                      << terminal->rows();
  }

  for (int i = 0; i < 200; ++i) {
    terminal->feed(QByteArray("line\r\n"));
  }
  if (terminal->scrollbackLines() <= 0) {
    ++failures;
    qWarning() << "FAIL scrollback is empty after 200 lines";
  } else {
    qInfo().noquote() << "PASS scrollback lines" << terminal->scrollbackLines();
  }

  // Scrollbar direction: value 0 = top (oldest), maximum = bottom (newest).
  QScrollBar *bar = terminal->findChild<QScrollBar *>();
  if (!bar) {
    ++failures;
    qWarning() << "FAIL no scrollbar child found";
  } else {
    terminal->feed(QByteArray("\x1b[2J\x1b[H"));
    terminal->clearScrollback();
    terminal->feed(QByteArray("OLDEST-MARK\r\n"));
    for (int i = 0; i < 200; ++i) {
      terminal->feed(QByteArray("filler\r\n"));
    }
    terminal->feed(QByteArray("NEWEST-MARK\r\n"));

    bar->setValue(bar->maximum());
    const bool bottomIsNewest =
        terminal->screenText().contains(QStringLiteral("NEWEST-MARK"));
    bar->setValue(0);
    const bool topIsOldest =
        terminal->screenText().contains(QStringLiteral("OLDEST-MARK"));
    if (bottomIsNewest && topIsOldest) {
      qInfo().noquote() << "PASS scrollbar direction";
    } else {
      ++failures;
      qWarning() << "FAIL scrollbar direction: bottom shows newest =" << bottomIsNewest
                 << ", top shows oldest =" << topIsOldest
                 << "| max =" << bar->maximum() << "value =" << bar->value()
                 << "scrollback =" << terminal->scrollbackLines()
                 << "| first screen line =" << terminal->screenText().left(40);
    }
    terminal->scrollToBottom();
  }

  // Typing after scrolling up must bring the live prompt back into view.
  if (bar) {
    bar->setValue(0);
    const bool scrolledUp =
        terminal->screenText().contains(QStringLiteral("OLDEST-MARK"));
    captured.clear();
    QKeyEvent upKey(QEvent::KeyPress, Qt::Key_Up, Qt::NoModifier);
    QApplication::sendEvent(terminal, &upKey);
    const bool backAtBottom =
        terminal->screenText().contains(QStringLiteral("NEWEST-MARK"));
    if (scrolledUp && backAtBottom && captured == QByteArray("\x1b[A") &&
        bar->value() == bar->maximum()) {
      qInfo().noquote() << "PASS typing returns to bottom";
    } else {
      ++failures;
      qWarning() << "FAIL typing returns to bottom: scrolledUp =" << scrolledUp
                 << "backAtBottom =" << backAtBottom
                 << "bytes =" << captured.toHex() << "value =" << bar->value()
                 << "max =" << bar->maximum();
    }

    // Shift+PageUp browses the scrollback and must not reach the application.
    captured.clear();
    QKeyEvent pageUpKey(QEvent::KeyPress, Qt::Key_PageUp, Qt::ShiftModifier);
    QApplication::sendEvent(terminal, &pageUpKey);
    const int afterPageUp = bar->value();
    if (captured.isEmpty() && afterPageUp < bar->maximum()) {
      qInfo().noquote() << "PASS Shift+PageUp scrolls scrollback";
    } else {
      ++failures;
      qWarning() << "FAIL Shift+PageUp: bytes =" << captured.toHex()
                 << "value =" << afterPageUp << "max =" << bar->maximum();
    }
    terminal->scrollToBottom();
  }

  // vim / less / tmux (alternate screen): entering it must snap back to the
  // live screen and scrolling inside it must not pollute the scrollback.
  if (bar) {
    terminal->feed(QByteArray("\x1b[?1049l"));
    terminal->feed(QByteArray("\x1b[2J\x1b[H"));
    terminal->clearScrollback();
    terminal->feed(QByteArray("PRIMARY-LINE\r\n"));
    for (int i = 0; i < 120; ++i) {
      terminal->feed(QByteArray("filler\r\n"));
    }
    bar->setValue(0);  // user scrolls into the history first
    const bool scrolledBeforeAlt = bar->value() == 0;

    terminal->feed(QByteArray("\x1b[?1049h"));  // vim starts
    terminal->feed(QByteArray("\x1b[2J\x1b[H"));
    terminal->feed(QByteArray("ALT-MARK\r\n"));
    const bool altVisible =
        terminal->screenText().contains(QStringLiteral("ALT-MARK"));
    const int altStart = terminal->scrollbackLines();
    for (int i = 0; i < 60; ++i) {
      terminal->feed(QByteArray("alt-filler\r\n"));
    }
    const bool altNoScrollback = terminal->scrollbackLines() == altStart;

    if (scrolledBeforeAlt && altVisible && altNoScrollback &&
        terminal->isAlternateScreen() && bar->value() == bar->maximum()) {
      qInfo().noquote() << "PASS alternate screen isolation";
    } else {
      ++failures;
      qWarning() << "FAIL alternate screen: scrolled =" << scrolledBeforeAlt
                 << "visible =" << altVisible << "noGrowth =" << altNoScrollback
                 << "alt =" << terminal->isAlternateScreen()
                 << "value =" << bar->value() << "max =" << bar->maximum();
    }
    terminal->feed(QByteArray("\x1b[?1049l"));
  }

  // Mouse reporting: a plain click belongs to the application, Shift+click
  // selects text (so vim with :set mouse=a stays usable).
  if (bar) {
    terminal->feed(QByteArray("\x1b[?1000h\x1b[?1006h"));
    const QPoint centre(terminal->width() / 2, terminal->height() / 2);

    captured.clear();
    QMouseEvent plainPress(QEvent::MouseButtonPress, QPointF(centre),
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(terminal, &plainPress);
    const QByteArray plainBytes = captured;
    QMouseEvent plainRelease(QEvent::MouseButtonRelease, QPointF(centre),
                             Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(terminal, &plainRelease);

    captured.clear();
    QMouseEvent shiftPress(QEvent::MouseButtonPress, QPointF(centre),
                           Qt::LeftButton, Qt::LeftButton, Qt::ShiftModifier);
    QApplication::sendEvent(terminal, &shiftPress);
    const bool shiftSilent = captured.isEmpty();
    QMouseEvent shiftRelease(QEvent::MouseButtonRelease, QPointF(centre),
                             Qt::LeftButton, Qt::NoButton, Qt::ShiftModifier);
    QApplication::sendEvent(terminal, &shiftRelease);
    terminal->feed(QByteArray("\x1b[?1000l\x1b[?1006l"));

    if (!plainBytes.isEmpty() && shiftSilent) {
      qInfo().noquote() << "PASS mouse reporting vs Shift+select";
    } else {
      ++failures;
      qWarning() << "FAIL mouse reporting: bytes =" << plainBytes.toHex()
                 << "shiftSilent =" << shiftSilent;
    }
  }

  // A plain click without dragging must not leave a one-cell selection
  // highlight behind (blue block at the click position).
  {
    terminal->scrollToBottom();
    terminal->feed(QByteArray("\x1b[2J\x1b[HCLICK-TEST"));
    const QPoint clickedCell(2, 2);

    QMouseEvent press(QEvent::MouseButtonPress, QPointF(clickedCell),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(terminal, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(clickedCell),
                        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(terminal, &release);
    const bool clickClearsSelection = !terminal->hasSelection();

    const QPoint dragCell(60, 2);
    QMouseEvent dragPress(QEvent::MouseButtonPress, QPointF(clickedCell),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(terminal, &dragPress);
    QMouseEvent dragMove(QEvent::MouseMove, QPointF(dragCell), Qt::NoButton,
                         Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(terminal, &dragMove);
    QMouseEvent dragRelease(QEvent::MouseButtonRelease, QPointF(dragCell),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(terminal, &dragRelease);
    const bool dragSelects = terminal->hasSelection();
    terminal->clearSelection();

    if (clickClearsSelection && dragSelects) {
      qInfo().noquote() << "PASS click without drag has no selection";
    } else {
      ++failures;
      qWarning() << "FAIL selection: clickClears =" << clickClearsSelection
                 << "dragSelects =" << dragSelects;
    }
  }

  // Settings: defaults are sane and changing the font reflows the grid.
  {
    const QFont defaults = TerminalSettings::defaultFont();
    const QStringList families =
        TerminalSettings::monospaceFamilies(defaults.family());
    const int columnsBefore = terminal->columns();

    QFont bigger = terminal->terminalFont();
    bigger.setPointSizeF(bigger.pointSizeF() + 6.0);
    terminal->setTerminalFont(bigger);
    const int columnsAfter = terminal->columns();

    if (!defaults.family().isEmpty() && defaults.pointSize() > 0 &&
        !families.isEmpty() &&
        families.contains(defaults.family(), Qt::CaseInsensitive) &&
        columnsAfter < columnsBefore) {
      qInfo().noquote() << "PASS terminal settings" << defaults.family()
                        << defaults.pointSize() << "pt," << columnsBefore
                        << "->" << columnsAfter << "columns";
    } else {
      ++failures;
      qWarning() << "FAIL terminal settings: family =" << defaults.family()
                 << "size =" << defaults.pointSize()
                 << "families =" << families.size()
                 << "columns =" << columnsBefore << "->" << columnsAfter;
    }
    terminal->setTerminalFont(defaults);
  }

  // Configurable scrollback capacity.
  {
    const int savedLimit = terminal->scrollbackLimit();
    terminal->setScrollbackLimit(50);
    terminal->feed(QByteArray("\x1b[2J\x1b[H"));
    terminal->clearScrollback();
    for (int i = 0; i < 120; ++i) {
      terminal->feed(QByteArray("buf\r\n"));
    }
    const bool capped = terminal->scrollbackLines() == 50;

    terminal->setScrollbackLimit(10);
    const bool shrunk = terminal->scrollbackLines() == 10;

    terminal->setScrollbackLimit(0);
    terminal->feed(QByteArray("more\r\n"));
    const bool disabled = terminal->scrollbackLines() == 0;

    terminal->setScrollbackLimit(savedLimit);
    if (capped && shrunk && disabled) {
      qInfo().noquote() << "PASS scrollback limit (cap 50, shrink 10, disable 0)";
    } else {
      ++failures;
      qWarning() << "FAIL scrollback limit: capped =" << capped
                 << "shrunk =" << shrunk << "disabled =" << disabled
                 << "lines =" << terminal->scrollbackLines();
    }
  }

  if (failures == 0) {
    qInfo().noquote() << "SELFTEST OK";
  } else {
    qWarning().noquote() << "SELFTEST FAILED:" << failures;
  }
  return failures;
}

// Turn raw key bytes into something printable, e.g. ESC[A -> \e[A
QString visibleBytes(const QByteArray &bytes) {
  QByteArray printable;
  for (int i = 0; i < bytes.size(); ++i) {
    const unsigned char byte = static_cast<unsigned char>(bytes.at(i));
    switch (byte) {
      case 0x1b:
        printable += "\\e";
        break;
      case '\r':
        printable += "\\r";
        break;
      case '\n':
        printable += "\\n";
        break;
      case '\t':
        printable += "\\t";
        break;
      default:
        if (byte < 0x20 || byte == 0x7f) {
          printable += QStringLiteral("\\x%1").arg(byte, 2, 16, QLatin1Char('0')).toLatin1();
        } else {
          printable.append(char(byte));
        }
        break;
    }
  }
  return QString::fromUtf8(printable);
}

}  // namespace

int main(int argc, char *argv[]) {
  QApplication app(argc, argv);
  QApplication::setApplicationName(QStringLiteral("ishell-term-demo"));

  QCommandLineParser parser;
  parser.setApplicationDescription(
      QStringLiteral("TerminalWidget demo: libvterm parser + QPainter renderer"));
  parser.addHelpOption();

  QCommandLineOption fontOption(QStringLiteral("font"),
                                QStringLiteral("monospace font family"),
                                QStringLiteral("family"));
  QCommandLineOption sizeOption(QStringLiteral("size"),
                                QStringLiteral("font point size"),
                                QStringLiteral("pt"), QStringLiteral("11"));
  QCommandLineOption scriptOption(QStringLiteral("script"),
                                  QStringLiteral("feed raw bytes from a file"),
                                  QStringLiteral("path"));
  QCommandLineOption screenshotOption(
      QStringLiteral("screenshot"),
      QStringLiteral("render one frame to a PNG file and exit"),
      QStringLiteral("png"));
  QCommandLineOption shellOption(
      QStringLiteral("shell"),
      QStringLiteral("run $SHELL in a local pty (Unix only)"));
  QCommandLineOption selfTestOption(
      QStringLiteral("selftest"),
      QStringLiteral("run keyboard/parser assertions and exit"));
  QCommandLineOption ptyTestOption(
      QStringLiteral("ptytest"),
      QStringLiteral("run a pty round-trip check and exit (Unix only)"));
  QCommandLineOption benchOption(
      QStringLiteral("bench"),
      QStringLiteral("render N frames and report milliseconds per frame"),
      QStringLiteral("frames"), QStringLiteral("120"));
  QCommandLineOption preeditOption(
      QStringLiteral("preedit"),
      QStringLiteral("show an IME preedit overlay with the given text"),
      QStringLiteral("text"));
  QCommandLineOption settingsOption(
      QStringLiteral("settings"),
      QStringLiteral("open the terminal font settings dialog"));
  QCommandLineOption scrollbackOption(
      QStringLiteral("scrollback"),
      QStringLiteral("scrollback capacity in lines (0 disables it)"),
      QStringLiteral("lines"));
  QCommandLineOption geometryOption(QStringLiteral("geometry"),
                                    QStringLiteral("window size, e.g. 1000x640"),
                                    QStringLiteral("WxH"),
                                    QStringLiteral("1000x640"));
  parser.addOptions({fontOption, sizeOption, scriptOption, screenshotOption,
                     shellOption, geometryOption, selfTestOption,
                     ptyTestOption, benchOption, preeditOption, settingsOption,
                     scrollbackOption});
  parser.process(app);

  TerminalWidget terminal;
  if (parser.isSet(fontOption)) {
    QFont font(parser.value(fontOption));
    font.setPointSizeF(parser.value(sizeOption).toDouble());
    terminal.setTerminalFont(font);
  } else if (parser.isSet(sizeOption)) {
    terminal.setFontPointSize(parser.value(sizeOption).toDouble());
  }

  int windowWidth = 1000;
  int windowHeight = 640;
  const QStringList geometry = parser.value(geometryOption).split(QLatin1Char('x'));
  if (geometry.size() == 2) {
    windowWidth = qMax(200, geometry.at(0).toInt());
    windowHeight = qMax(120, geometry.at(1).toInt());
  }

  QByteArray payload;
  if (parser.isSet(scriptOption)) {
    QFile scriptFile(parser.value(scriptOption));
    if (!scriptFile.open(QIODevice::ReadOnly)) {
      qWarning() << "cannot open script file:" << parser.value(scriptOption);
      return 1;
    }
    payload = scriptFile.readAll();
  } else {
    payload = demoScript();
  }

  if (parser.isSet(scrollbackOption)) {
    terminal.setScrollbackLimit(parser.value(scrollbackOption).toInt());
  }

  qInfo() << "font:" << terminal.terminalFont().family()
          << "size:" << terminal.terminalFont().pointSizeF()
          << "scrollback:" << terminal.scrollbackLimit();

  terminal.resize(windowWidth, windowHeight);
  terminal.show();

  if (parser.isSet(settingsOption)) {
    TerminalSettingsDialog dialog;
    dialog.show();
    if (parser.isSet(screenshotOption)) {
      const QString path = parser.value(screenshotOption);
      QTimer::singleShot(200, &dialog, [&dialog, path]() {
        QImage image(dialog.size(), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::black);
        dialog.render(&image);
        if (image.save(path)) {
          qInfo() << "saved settings dialog:" << path << image.size();
        }
        QCoreApplication::quit();
      });
    }
    return app.exec();
  }

  if (parser.isSet(benchOption)) {
    const int frames = qMax(1, parser.value(benchOption).toInt());
    // Dense, realistic content: full width, mostly ASCII, some CJK and a
    // 16-colour palette (the case the glyph cache is designed for).
    QByteArray heavy;
    for (int line = 0; line < 60; ++line) {
      for (int column = 0; column < 220; ++column) {
        if (column % 9 == 0) {
          heavy += "\x1b[38;5;";
          heavy += QByteArray::number(16 + (column % 16));
          heavy += "m";
        }
        heavy += (column % 13 == 0) ? QByteArray("\xe6\xb1\x89") : QByteArray("x");
      }
      heavy += "\r\n";
    }
    QTimer::singleShot(0, &terminal, [&terminal, frames, heavy]() {
      terminal.feed(heavy);
      QImage image(terminal.size(), QImage::Format_ARGB32_Premultiplied);
      QElapsedTimer timer;
      timer.start();
      for (int i = 0; i < frames; ++i) {
        image.fill(Qt::black);
        terminal.render(&image);
      }
      const double elapsedMs = double(timer.nsecsElapsed()) / 1e6;
      qInfo().noquote()
          << QStringLiteral("bench: %1 frames, %2 ms/frame, grid %3x%4, cache %5")
                 .arg(frames)
                 .arg(elapsedMs / frames, 0, 'f', 2)
                 .arg(terminal.columns())
                 .arg(terminal.rows())
                 .arg(qgetenv("TERMWIDGET_NO_GLYPH_CACHE").isEmpty()
                          ? "on"
                          : "off");
      QCoreApplication::quit();
    });
    app.exec();
    return 0;
  }

  if (parser.isSet(selfTestOption)) {
    int exitCode = 0;
    QTimer::singleShot(0, &terminal, [&terminal, &exitCode]() {
      exitCode = runSelfTest(&terminal);
      QCoreApplication::exit(exitCode == 0 ? 0 : 1);
    });
    app.exec();
    return exitCode == 0 ? 0 : 1;
  }

  if (parser.isSet(ptyTestOption)) {
#ifdef Q_OS_UNIX
    bool okay = false;
    auto *pty = new PtyProcess(&terminal);
    QObject::connect(pty, &PtyProcess::readyRead, &terminal,
                     [&terminal](const QByteArray &bytes) { terminal.feed(bytes); });
    QObject::connect(pty, &PtyProcess::exited, &terminal, [&terminal, &okay](int) {
      QTimer::singleShot(50, &terminal, [&terminal, &okay]() {
        okay = terminal.screenText().contains(QStringLiteral("pty-ok"));
        QCoreApplication::quit();
      });
    });
    QTimer::singleShot(0, &terminal, [&terminal, pty]() {
      pty->start(QStringLiteral("/bin/sh"),
                 QStringList() << QStringLiteral("-c")
                               << QStringLiteral("printf 'pty-ok\\n'"),
                 terminal.columns(), terminal.rows());
    });
    app.exec();
    if (okay) {
      qInfo().noquote() << "PASS pty round-trip";
      return 0;
    }
    qWarning().noquote() << "FAIL pty round-trip";
    return 1;
#else
    qWarning() << "pty test is only supported on Unix";
    return 1;
#endif
  }

  if (parser.isSet(screenshotOption)) {
    const QString path = parser.value(screenshotOption);
    const QString preedit = parser.value(preeditOption);
    QTimer::singleShot(0, &terminal, [&terminal, payload, preedit]() {
      terminal.feed(payload);
      if (preedit.isEmpty()) {
        return;
      }
      QList<QInputMethodEvent::Attribute> attributes;
      attributes.append(QInputMethodEvent::Attribute(
          QInputMethodEvent::Cursor, preedit.size(), 1, QVariant()));
      QInputMethodEvent event(preedit, attributes);
      QApplication::sendEvent(&terminal, &event);
    });
    QTimer::singleShot(150, &terminal, [&terminal, path]() {
      QImage image(terminal.size(), QImage::Format_ARGB32_Premultiplied);
      image.fill(Qt::black);
      terminal.render(&image);
      if (image.save(path)) {
        qInfo() << "saved screenshot:" << path << image.size()
                << "grid:" << terminal.columns() << "x" << terminal.rows();
      } else {
        qWarning() << "failed to save screenshot:" << path;
      }
      QCoreApplication::quit();
    });
    return app.exec();
  }

  QObject::connect(&terminal, &TerminalWidget::titleChanged, &terminal,
                   [&terminal](const QString &title) {
                     terminal.setWindowTitle(title);
                   });

  if (parser.isSet(shellOption)) {
#ifdef Q_OS_UNIX
    auto *pty = new PtyProcess(&terminal);
    QObject::connect(&terminal, &TerminalWidget::input, pty, &PtyProcess::write);
    QObject::connect(&terminal, &TerminalWidget::sizeChanged, pty,
                     &PtyProcess::resize);
    QObject::connect(pty, &PtyProcess::readyRead, &terminal,
                     &TerminalWidget::feed);
    QObject::connect(pty, &PtyProcess::exited, &terminal, [](int status) {
      qInfo() << "pty exited with status" << status;
    });
    QTimer::singleShot(0, &terminal, [&terminal, pty]() {
      const QString shell = qEnvironmentVariableIsSet("SHELL")
                                ? qEnvironmentVariable("SHELL")
                                : QStringLiteral("/bin/bash");
      if (!pty->start(shell, QStringList(), terminal.columns(), terminal.rows())) {
        qWarning() << "failed to start pty for" << shell;
        return;
      }
      terminal.setFocus();
    });
#else
    qWarning() << "--shell is only supported on Unix";
#endif
  } else {
    // Echo the generated escape sequences back as visible text: a keymap probe.
    QObject::connect(&terminal, &TerminalWidget::input, &terminal,
                     [&terminal](const QByteArray &bytes) {
                       const QString line =
                           QStringLiteral("\r\n  ") + visibleBytes(bytes) +
                           QStringLiteral("\r\n\x1b[1;32m$\x1b[0m ");
                       terminal.feed(line.toUtf8());
                     });
    QTimer::singleShot(0, &terminal, [&terminal, payload]() {
      terminal.feed(payload);
      terminal.setFocus();
    });
  }

  terminal.setWindowTitle(QStringLiteral("ishell term-demo"));
  return app.exec();
}
