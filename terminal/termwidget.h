#ifndef TERMWIDGET_H
#define TERMWIDGET_H

#include <QByteArray>
#include <QColor>
#include <QFont>
#include <QHash>
#include <QInputMethodEvent>
#include <QList>
#include <QPair>
#include <QPixmap>
#include <QRect>
#include <QString>
#include <QTimer>
#include <QVector>
#include <QWidget>
#include <deque>

#include <vterm.h>

class QMenu;
class QScrollBar;

// A Qt widget terminal emulator built on libvterm (parser + screen model) and
// QPainter (rendering).  Bytes come in through feed(); user input leaves
// through the input() signal; window winsize changes are reported through
// sizeChanged().
class TerminalWidget : public QWidget {
  Q_OBJECT

 public:
  explicit TerminalWidget(QWidget *parent = nullptr);
  ~TerminalWidget() override;

  // Feed raw bytes from the pty/SSH channel.  Partial UTF-8 sequences are
  // fine: libvterm keeps the decoder state across calls.
  void feed(const QByteArray &bytes);

  int columns() const { return cols_; }
  int rows() const { return rows_; }
  QString title() const { return title_; }
  bool isAlternateScreen() const { return altScreen_; }
  // Text currently being composed by the input method (shown as an overlay).
  QString preeditText() const { return preeditString_; }

  QFont terminalFont() const { return font_; }
  void setTerminalFont(const QFont &font);
  void setFontPointSize(qreal pointSize);

  void setColorScheme(const QColor &foreground, const QColor &background);
  QColor defaultForeground() const { return defaultFg_; }
  QColor defaultBackground() const { return defaultBg_; }

  // Maximum number of history lines kept (0 disables the scrollback).
  void setScrollbackLimit(int lines);
  int scrollbackLimit() const { return scrollbackLimit_; }
  int scrollbackLines() const { return int(scrollback_.size()); }
  // Plain text of the visible screen (used by tests and future search).
  QString screenText() const;
  bool hasSelection() const { return hasSelection_; }

  QSize sizeHint() const override;
  QSize minimumSizeHint() const override;

 public slots:
  void copySelection();
  void paste();
  void selectAll();
  void clearSelection();
  void scrollToBottom();
  void clearScrollback();

 signals:
  void input(const QByteArray &bytes);
  void sizeChanged(int columns, int rows);
  void titleChanged(const QString &title);
  void bell();

 protected:
  void paintEvent(QPaintEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;
  void keyPressEvent(QKeyEvent *event) override;
  void inputMethodEvent(QInputMethodEvent *event) override;
  QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
  void focusInEvent(QFocusEvent *event) override;
  void focusOutEvent(QFocusEvent *event) override;
  // Tab/Shift+Tab must reach the shell (completion / backtab), not Qt's
  // focus chain. Returning false makes QWidget::event fall through to
  // keyPressEvent instead of moving focus to the sidebar/toolbar.
  bool focusNextPrevChild(bool next) override;
  void mousePressEvent(QMouseEvent *event) override;
  void mouseMoveEvent(QMouseEvent *event) override;
  void mouseReleaseEvent(QMouseEvent *event) override;
  void mouseDoubleClickEvent(QMouseEvent *event) override;
  void wheelEvent(QWheelEvent *event) override;
  void contextMenuEvent(QContextMenuEvent *event) override;

 private:
  // libvterm callback trampolines
  static int cbDamage(VTermRect rect, void *user);
  static int cbMoveRect(VTermRect dest, VTermRect src, void *user);
  static int cbMoveCursor(VTermPos pos, VTermPos oldpos, int visible, void *user);
  static int cbSetTermProp(VTermProp prop, VTermValue *value, void *user);
  static int cbBell(void *user);
  static int cbResize(int rows, int cols, void *user);
  static int cbPushLine(int cols, const VTermScreenCell *cells, void *user);
  static int cbPopLine(int cols, VTermScreenCell *cells, void *user);
  static int cbClearScrollback(void *user);
  static void cbOutput(const char *bytes, size_t len, void *user);
  static int cbSelectionSet(VTermSelectionMask mask, VTermStringFragment fragment,
                            void *user);
  static int cbSelectionQuery(VTermSelectionMask mask, void *user);

  void initTerminal(int rows, int cols);
  void applyPaletteAndColors();
  void updateCellMetrics();
  void chooseDefaultFont();
  void recalcSize();

  int globalLineForViewportRow(int viewportRow) const;
  bool cellAtGlobal(int globalLine, int column, VTermScreenCell *cell) const;
  bool cellAtViewport(int viewportRow, int column, VTermScreenCell *cell) const;
  QPoint cellAtPosition(const QPoint &position) const;
  QRect cursorRect() const;

  void drawLine(QPainter *painter, int viewportRow, int globalLine);
  void drawSelection(QPainter *painter);
  void drawCursor(QPainter *painter);
  void drawPreedit(QPainter *painter);
  void clearPreedit();
  // Rendered once per (text, colour, weight, width, dpr) and then blitted.
  QPixmap glyphPixmap(const QString &text, int cells, bool bold,
                      const QColor &color, qreal devicePixelRatio);
  void clearGlyphCache();
  QColor colorFor(const VTermColor &color, bool background) const;

  void addDamage(const VTermRect &rect);
  void addCellDamage(int row, int column);
  void scheduleRepaint();
  void flushRepaint();
  void onCursorMoved(const VTermPos &oldPos, const VTermPos &pos);

  void updateScrollBar();
  void scrollBy(int lines);

  void sendKey(VTermKey key, Qt::KeyboardModifiers modifiers);
  void sendText(const QString &text, Qt::KeyboardModifiers modifiers);
  static VTermModifier toVTermModifier(Qt::KeyboardModifiers modifiers);
  void reportMouseMove(const QPoint &position, Qt::KeyboardModifiers modifiers);
  void reportMouseButton(QMouseEvent *event, bool pressed);
  void reportWheel(const QPoint &position, int delta,
                   Qt::KeyboardModifiers modifiers);

  void startSelection(const QPoint &position);
  void extendSelection(const QPoint &position);
  void selectWordAt(const QPoint &position);
  void normalizeSelection();
  // true when the mouse has not left the cell where the press started.
  bool selectionIsEmpty() const;
  QString selectedText() const;

  VTerm *vt_ = nullptr;
  VTermScreen *screen_ = nullptr;
  VTermState *state_ = nullptr;

  int rows_ = 24;
  int cols_ = 80;

  QFont font_;
  QFont boldFont_;
  QFont cjkBaseFont_;  // unscaled CJK-capable font
  QFont cjkFont_;      // scaled so a full-width glyph occupies exactly two cells
  qreal cellWidth_ = 8.0;
  qreal cellHeight_ = 16.0;
  qreal fontAscent_ = 12.0;

  QColor defaultFg_ = QColor(0xd0, 0xd0, 0xd0);
  QColor defaultBg_ = QColor(0x10, 0x14, 0x18);
  QColor cursorColor_;
  QColor selectionColor_ = QColor(0x33, 0x99, 0xff, 0x66);

  bool mouseReportActive_ = false;
  bool cursorVisible_ = true;
  bool cursorBlink_ = true;
  bool cursorOn_ = true;
  int cursorShape_ = VTERM_PROP_CURSORSHAPE_BLOCK;
  int mouseMode_ = VTERM_PROP_MOUSE_NONE;
  bool altScreen_ = false;

  std::deque<QVector<VTermScreenCell>> scrollback_;
  int scrollbackLimit_ = 2000;
  int scrollOffset_ = 0;

  QScrollBar *scrollBar_ = nullptr;
  QTimer repaintTimer_;
  QTimer cursorTimer_;
  QRect dirtyCells_;

  bool glyphCacheEnabled_ = true;
  QHash<QPair<QString, quint64>, QPixmap> glyphCache_;
  qreal glyphCacheDpr_ = 0.0;

  QString preeditString_;
  QList<QInputMethodEvent::Attribute> preeditAttributes_;
  int preeditCursorPosition_ = 0;
  bool preeditCursorVisible_ = false;

  QString title_;
  QString pendingTitle_;
  QByteArray oscSelectionBuffer_;
  char oscSelectionStorage_[8192] = {0};  // libvterm decodes OSC 52 into this
  QByteArray utf8Pending_;  // trailing bytes of a UTF-8 sequence split across feeds

  bool selecting_ = false;
  bool hasSelection_ = false;
  int selectionAnchorLine_ = 0;
  int selectionAnchorColumn_ = 0;
  int selectionCurrentLine_ = 0;
  int selectionCurrentColumn_ = 0;
  int selectionStartLine_ = 0;
  int selectionStartColumn_ = 0;
  int selectionEndLine_ = 0;
  int selectionEndColumn_ = 0;
};

#endif  // TERMWIDGET_H
