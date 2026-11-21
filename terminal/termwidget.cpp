#include "termwidget.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QWheelEvent>

#include <cmath>
#include <cstring>

#include "termpalette.h"
#include "terminalsettings.h"

namespace {

const int kRepaintIntervalMs = 8;
const int kCursorBlinkIntervalMs = 500;
const int kScrollStep = 3;

QString cellText(const VTermScreenCell &cell) {
  QString text;
  for (int i = 0; i < VTERM_MAX_CHARS_PER_CELL; ++i) {
    const uint32_t codePoint = cell.chars[i];
    if (codePoint == 0) {
      break;
    }
    if (codePoint == 0xFFFFFFFFu) {  // wide-char continuation marker
      continue;
    }
    uint unit = codePoint;
    text.append(QString::fromUcs4(&unit, 1));
  }
  return text;
}

bool isWideContinuation(const VTermScreenCell &cell) {
  return cell.chars[0] == 0xFFFFFFFFu;
}

bool isWideCodePoint(uint codePoint) {
  return (codePoint >= 0x1100 && codePoint <= 0x115F) ||
         (codePoint >= 0x2E80 && codePoint <= 0x303E) ||
         (codePoint >= 0x3041 && codePoint <= 0x33FF) ||
         (codePoint >= 0x3400 && codePoint <= 0x4DBF) ||
         (codePoint >= 0x4E00 && codePoint <= 0x9FFF) ||
         (codePoint >= 0xA000 && codePoint <= 0xA4CF) ||
         (codePoint >= 0xAC00 && codePoint <= 0xD7A3) ||
         (codePoint >= 0xF900 && codePoint <= 0xFAFF) ||
         (codePoint >= 0xFE30 && codePoint <= 0xFE4F) ||
         (codePoint >= 0xFF00 && codePoint <= 0xFF60) ||
         (codePoint >= 0xFFE0 && codePoint <= 0xFFE6) ||
         (codePoint >= 0x1F300 && codePoint <= 0x1F64F) ||
         (codePoint >= 0x20000 && codePoint <= 0x3FFFD);
}

bool isCombiningCodePoint(uint codePoint) {
  return (codePoint >= 0x0300 && codePoint <= 0x036F) ||
         (codePoint >= 0x1AB0 && codePoint <= 0x1AFF) ||
         (codePoint >= 0x20D0 && codePoint <= 0x20FF) ||
         (codePoint >= 0xFE20 && codePoint <= 0xFE2F);
}

int codePointWidth(uint codePoint) {
  if (codePoint == 0) {
    return 0;
  }
  if (isCombiningCodePoint(codePoint)) {
    return 0;
  }
  return isWideCodePoint(codePoint) ? 2 : 1;
}

// Length of the longest prefix of |data| that ends on a UTF-8 character
// boundary.  libvterm keeps decoder state per encoding instance, and a text
// run that starts with an ASCII byte uses a different instance than a run that
// starts with a continuation byte, so callers must not split a sequence.
int completeUtf8Prefix(const QByteArray &data) {
  const int size = data.size();
  if (size == 0) {
    return 0;
  }

  int leadIndex = size - 1;
  int continuationCount = 0;
  while (leadIndex >= 0 &&
         (static_cast<unsigned char>(data.at(leadIndex)) & 0xC0) == 0x80) {
    --leadIndex;
    ++continuationCount;
    if (continuationCount > 3) {
      return size;  // bogus data, let libvterm deal with it
    }
  }
  if (leadIndex < 0) {
    return size;  // only continuation bytes: not ours to judge
  }

  const unsigned char lead = static_cast<unsigned char>(data.at(leadIndex));
  int expected = 0;
  if (lead < 0x80) {
    expected = 1;
  } else if ((lead & 0xE0) == 0xC0) {
    expected = 2;
  } else if ((lead & 0xF0) == 0xE0) {
    expected = 3;
  } else if ((lead & 0xF8) == 0xF0) {
    expected = 4;
  } else {
    return size;  // invalid lead byte: pass everything through
  }

  const int available = size - leadIndex;
  if (available < expected) {
    return leadIndex;  // hold the partial sequence back
  }
  return size;
}

}  // namespace

TerminalWidget::TerminalWidget(QWidget *parent) : QWidget(parent) {
  setAttribute(Qt::WA_OpaquePaintEvent);
  setAttribute(Qt::WA_InputMethodEnabled);
  setAttribute(Qt::WA_KeyCompression, false);
  setFocusPolicy(Qt::StrongFocus);
  setMouseTracking(true);
  setCursor(Qt::IBeamCursor);

  glyphCacheEnabled_ = qgetenv("TERMWIDGET_NO_GLYPH_CACHE").isEmpty();

  chooseDefaultFont();
  updateCellMetrics();
  initTerminal(rows_, cols_);

  scrollBar_ = new QScrollBar(Qt::Vertical, this);
  scrollBar_->setRange(0, 0);
  scrollBar_->setSingleStep(1);
  scrollBar_->setFocusPolicy(Qt::NoFocus);
  connect(scrollBar_, &QScrollBar::valueChanged, this, [this](int value) {
    // Scrollbar value grows downwards (0 = oldest line at the top), while
    // scrollOffset_ counts lines up from the newest line, so invert.
    const int offset = scrollBar_->maximum() - value;
    if (offset == scrollOffset_) {
      return;
    }
    scrollOffset_ = offset;
    update();
  });

  repaintTimer_.setSingleShot(true);
  repaintTimer_.setInterval(kRepaintIntervalMs);
  connect(&repaintTimer_, &QTimer::timeout, this, &TerminalWidget::flushRepaint);

  cursorTimer_.setInterval(kCursorBlinkIntervalMs);
  connect(&cursorTimer_, &QTimer::timeout, this, [this]() {
    if (!cursorBlink_ || !cursorVisible_ || !hasFocus() || scrollOffset_ != 0) {
      return;
    }
    cursorOn_ = !cursorOn_;
    const QRect cursor = cursorRect();
    if (!cursor.isEmpty()) {
      update(cursor);
    }
  });
  cursorTimer_.start();
}

TerminalWidget::~TerminalWidget() {
  if (vt_) {
    vterm_free(vt_);
    vt_ = nullptr;
    screen_ = nullptr;
    state_ = nullptr;
  }
}

// ---------------------------------------------------------------------------
// setup
// ---------------------------------------------------------------------------

void TerminalWidget::chooseDefaultFont() {
  const QStringList available = QFontDatabase().families();

  QFont font = TerminalSettings::defaultFont();
  font_ = font;
  boldFont_ = font;
  boldFont_.setBold(true);

  // CJK glyphs are drawn with their own font, scaled in updateCellMetrics() so
  // that one full-width glyph covers exactly two cells even when no mono CJK
  // font is installed (the common case on stock Linux/Windows systems).
  const QStringList cjkCandidates = {
      QStringLiteral("Sarasa Mono SC"),      QStringLiteral("Sarasa Term SC"),
      QStringLiteral("Noto Sans Mono CJK SC"), QStringLiteral("Sarasa Mono TC"),
      QStringLiteral("Microsoft YaHei"),     QStringLiteral("Noto Sans CJK SC"),
      QStringLiteral("Source Han Sans SC"),  QStringLiteral("WenQuanYi Micro Hei"),
      QStringLiteral("PingFang SC"),         QStringLiteral("Hiragino Sans GB")};

  QString cjkFamily;
  for (const QString &candidate : cjkCandidates) {
    if (available.contains(candidate, Qt::CaseInsensitive)) {
      cjkFamily = candidate;
      break;
    }
  }
  if (cjkFamily.isEmpty()) {
    cjkFamily = font_.family();
  }

  QFont cjkFont(cjkFamily);
  cjkFont.setPointSize(11);
  cjkFont.setKerning(false);
  cjkBaseFont_ = cjkFont;
  cjkFont_ = cjkFont;
}

void TerminalWidget::updateCellMetrics() {
  const QFontMetricsF metrics(font_);
  cellWidth_ = qMax<qreal>(1.0, metrics.horizontalAdvance(QStringLiteral("W")));
  cellHeight_ = qMax<qreal>(1.0, std::ceil(metrics.height()));
  fontAscent_ = metrics.ascent();

  // Scale the CJK font so a full-width glyph is exactly 2 cells wide.
  cjkFont_ = cjkBaseFont_;
  const QFontMetricsF cjkMetrics(cjkFont_);
  const qreal cjkAdvance =
      cjkMetrics.horizontalAdvance(QString(QChar(0x4E2D)));  // U+4E2D 中
  if (cjkAdvance > 0.1) {
    const qreal factor = (2.0 * cellWidth_) / cjkAdvance;
    if (qAbs(factor - 1.0) > 0.02 && factor > 0.1) {
      cjkFont_.setPointSizeF(qMax<qreal>(4.0, cjkFont_.pointSizeF() * factor));
    }
  }
}

void TerminalWidget::initTerminal(int rows, int cols) {
  rows_ = qMax(1, rows);
  cols_ = qMax(1, cols);

  vt_ = vterm_new(rows_, cols_);
  vterm_set_utf8(vt_, 1);
  screen_ = vterm_obtain_screen(vt_);
  state_ = vterm_obtain_state(vt_);

  static const VTermScreenCallbacks screenCallbacks = {
      &TerminalWidget::cbDamage,      &TerminalWidget::cbMoveRect,
      &TerminalWidget::cbMoveCursor,  &TerminalWidget::cbSetTermProp,
      &TerminalWidget::cbBell,        &TerminalWidget::cbResize,
      &TerminalWidget::cbPushLine,    &TerminalWidget::cbPopLine,
      &TerminalWidget::cbClearScrollback};
  vterm_screen_set_callbacks(screen_, &screenCallbacks, this);
  vterm_screen_set_damage_merge(screen_, VTERM_DAMAGE_ROW);
  vterm_screen_enable_altscreen(screen_, 1);
  vterm_screen_enable_reflow(screen_, true);

  vterm_output_set_callback(vt_, &TerminalWidget::cbOutput, this);

  // OSC 52 (clipboard) support: libvterm base64-decodes into this buffer.
  static const VTermSelectionCallbacks selectionCallbacks = {
      &TerminalWidget::cbSelectionSet, &TerminalWidget::cbSelectionQuery};
  vterm_state_set_selection_callbacks(state_, &selectionCallbacks, this,
                                      oscSelectionStorage_,
                                      sizeof(oscSelectionStorage_));

  vterm_state_set_bold_highbright(state_, 1);
  applyPaletteAndColors();
  vterm_screen_reset(screen_, 1);
}

void TerminalWidget::applyPaletteAndColors() {
  if (!state_ || !screen_) {
    return;
  }
  const QColor *palette = terminalPalette();
  for (int i = 0; i < 256; ++i) {
    VTermColor color;
    vterm_color_rgb(&color, uint8_t(palette[i].red()), uint8_t(palette[i].green()),
                    uint8_t(palette[i].blue()));
    vterm_state_set_palette_color(state_, i, &color);
  }

  VTermColor fg;
  VTermColor bg;
  vterm_color_rgb(&fg, uint8_t(defaultFg_.red()), uint8_t(defaultFg_.green()),
                  uint8_t(defaultFg_.blue()));
  vterm_color_rgb(&bg, uint8_t(defaultBg_.red()), uint8_t(defaultBg_.green()),
                  uint8_t(defaultBg_.blue()));
  vterm_state_set_default_colors(state_, &fg, &bg);
  vterm_screen_set_default_colors(screen_, &fg, &bg);
}

void TerminalWidget::setTerminalFont(const QFont &font) {
  font_ = font;
  font_.setStyleHint(QFont::Monospace);
  font_.setFixedPitch(true);
  boldFont_ = font_;
  boldFont_.setBold(true);

  // If the chosen family covers CJK, draw wide cells with it directly;
  // otherwise keep the fallback CJK family and follow the new point size.
  if (QFontMetricsF(font_).inFont(QChar(0x4E2D))) {
    cjkBaseFont_ = font_;
    cjkBaseFont_.setBold(false);
  } else {
    cjkBaseFont_.setPointSizeF(font_.pointSizeF());
  }
  updateCellMetrics();
  clearGlyphCache();
  recalcSize();
  update();
}

void TerminalWidget::setFontPointSize(qreal pointSize) {
  QFont font = font_;
  font.setPointSizeF(pointSize);
  setTerminalFont(font);
}

void TerminalWidget::setColorScheme(const QColor &foreground,
                                    const QColor &background) {
  defaultFg_ = foreground;
  defaultBg_ = background;
  applyPaletteAndColors();
  clearGlyphCache();
  update();
}

void TerminalWidget::setScrollbackLimit(int lines) {
  scrollbackLimit_ = qBound(0, lines, 100000);
  const int overflow = int(scrollback_.size()) - scrollbackLimit_;
  if (overflow > 0) {
    scrollback_.erase(scrollback_.begin(), scrollback_.begin() + overflow);
    clearSelection();
  }
  updateScrollBar();
  update();
}

// ---------------------------------------------------------------------------
// data in
// ---------------------------------------------------------------------------

void TerminalWidget::feed(const QByteArray &bytes) {
  if (!vt_ || bytes.isEmpty()) {
    return;
  }

  utf8Pending_.append(bytes);
  const int completeLength = completeUtf8Prefix(utf8Pending_);
  if (completeLength <= 0) {
    if (utf8Pending_.size() > 4) {  // give up on malformed input
      vterm_input_write(vt_, utf8Pending_.constData(), size_t(utf8Pending_.size()));
      utf8Pending_.clear();
      vterm_screen_flush_damage(screen_);
      scheduleRepaint();
    }
    return;
  }

  vterm_input_write(vt_, utf8Pending_.constData(), size_t(completeLength));
  if (completeLength < utf8Pending_.size()) {
    utf8Pending_.remove(0, completeLength);
  } else {
    utf8Pending_.clear();
  }
  vterm_screen_flush_damage(screen_);
  scheduleRepaint();
}

// ---------------------------------------------------------------------------
// geometry
// ---------------------------------------------------------------------------

void TerminalWidget::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  recalcSize();
}

void TerminalWidget::recalcSize() {
  if (!vt_) {
    return;
  }

  const int scrollBarWidth = scrollBar_ ? scrollBar_->sizeHint().width() : 0;
  if (scrollBar_) {
    scrollBar_->setGeometry(width() - scrollBarWidth, 0, scrollBarWidth, height());
  }

  const int availableWidth = qMax(1, width() - scrollBarWidth);
  const int availableHeight = qMax(1, height());
  const int newCols = qMax(1, int(availableWidth / cellWidth_));
  const int newRows = qMax(1, int(availableHeight / cellHeight_));

  if (newCols == cols_ && newRows == rows_) {
    updateScrollBar();
    return;
  }

  cols_ = newCols;
  rows_ = newRows;
  vterm_set_size(vt_, rows_, cols_);
  updateScrollBar();
  update();
  emit sizeChanged(cols_, rows_);
}

int TerminalWidget::globalLineForViewportRow(int viewportRow) const {
  return int(scrollback_.size()) + viewportRow - scrollOffset_;
}

bool TerminalWidget::cellAtGlobal(int globalLine, int column,
                                  VTermScreenCell *cell) const {
  if (!cell || column < 0 || column >= cols_ || globalLine < 0) {
    return false;
  }

  const int scrollbackCount = int(scrollback_.size());
  if (globalLine < scrollbackCount) {
    const QVector<VTermScreenCell> &line = scrollback_.at(size_t(globalLine));
    if (column >= line.size()) {
      return false;
    }
    *cell = line.at(column);
    return true;
  }

  const int screenRow = globalLine - scrollbackCount;
  if (screenRow >= rows_) {
    return false;
  }
  VTermPos pos;
  pos.row = screenRow;
  pos.col = column;
  return vterm_screen_get_cell(screen_, pos, cell) != 0;
}

bool TerminalWidget::cellAtViewport(int viewportRow, int column,
                                    VTermScreenCell *cell) const {
  return cellAtGlobal(globalLineForViewportRow(viewportRow), column, cell);
}

QPoint TerminalWidget::cellAtPosition(const QPoint &position) const {
  const int column = qBound(0, int(position.x() / cellWidth_), cols_ - 1);
  const int row = qBound(0, int(position.y() / cellHeight_), rows_ - 1);
  return QPoint(column, row);
}

QRect TerminalWidget::cursorRect() const {
  if (!vt_ || scrollOffset_ != 0) {
    return QRect();
  }
  VTermPos pos;
  vterm_state_get_cursorpos(state_, &pos);
  if (pos.row < 0 || pos.row >= rows_ || pos.col < 0 || pos.col >= cols_) {
    return QRect();
  }
  return QRect(qRound(pos.col * cellWidth_), qRound(pos.row * cellHeight_),
               int(std::ceil(cellWidth_)), int(std::ceil(cellHeight_)));
}

QSize TerminalWidget::sizeHint() const {
  return QSize(int(std::ceil(cols_ * cellWidth_)),
               int(std::ceil(rows_ * cellHeight_)));
}

QSize TerminalWidget::minimumSizeHint() const {
  return QSize(int(std::ceil(20 * cellWidth_)),
               int(std::ceil(5 * cellHeight_)));
}

// ---------------------------------------------------------------------------
// painting
// ---------------------------------------------------------------------------

QColor TerminalWidget::colorFor(const VTermColor &color, bool background) const {
  return terminalColor(color, defaultFg_, defaultBg_);
}

void TerminalWidget::paintEvent(QPaintEvent *event) {
  QPainter painter(this);
  painter.fillRect(event->rect(), defaultBg_);

  const qreal devicePixelRatio = devicePixelRatioF();
  if (devicePixelRatio != glyphCacheDpr_) {
    glyphCache_.clear();
    glyphCacheDpr_ = devicePixelRatio;
  }
  painter.setRenderHint(QPainter::TextAntialiasing, true);

  const int scrollbackCount = int(scrollback_.size());
  const int totalLines = scrollbackCount + rows_;
  const QRect clip = event->rect();

  for (int viewportRow = 0; viewportRow < rows_; ++viewportRow) {
    const qreal y = viewportRow * cellHeight_;
    if (y + cellHeight_ < clip.top() || y > clip.bottom()) {
      continue;
    }
    const int globalLine = globalLineForViewportRow(viewportRow);
    if (globalLine < 0 || globalLine >= totalLines) {
      continue;
    }
    drawLine(&painter, viewportRow, globalLine);
  }

  drawSelection(&painter);
  drawCursor(&painter);
  drawPreedit(&painter);
}

void TerminalWidget::drawLine(QPainter *painter, int viewportRow,
                              int globalLine) {
  const qreal y = viewportRow * cellHeight_;
  const qreal baseline = y + fontAscent_;

  for (int column = 0; column < cols_;) {
    VTermScreenCell cell;
    if (!cellAtGlobal(globalLine, column, &cell)) {
      break;
    }
    if (isWideContinuation(cell)) {
      ++column;
      continue;
    }

    const int width = (cell.width == 2 && column + 1 < cols_) ? 2 : 1;
    const QRectF cellRect(column * cellWidth_, y, width * cellWidth_, cellHeight_);

    QColor fg = colorFor(cell.fg, false);
    QColor bg = colorFor(cell.bg, true);
    if (cell.attrs.reverse) {
      qSwap(fg, bg);
    }
    if (cell.attrs.conceal) {
      fg = bg;
    }

    if (bg != defaultBg_) {
      painter->fillRect(cellRect, bg);
    }

    if (cell.chars[0] != 0) {
      const QString text = cellText(cell);
      if (glyphCacheEnabled_) {
        const QPixmap &glyph = glyphPixmap(text, width, cell.attrs.bold, fg,
                                           devicePixelRatioF());
        painter->drawPixmap(QPointF(cellRect.left(), cellRect.top()), glyph);
      } else {
        painter->setPen(fg);
        if (width == 2) {
          painter->setFont(cjkFont_);
          painter->drawText(cellRect, Qt::AlignHCenter | Qt::AlignVCenter, text);
        } else {
          painter->setFont(cell.attrs.bold ? boldFont_ : font_);
          painter->drawText(QPointF(cellRect.left(), baseline), text);
        }
      }

      if (cell.attrs.underline) {
        const qreal underlineY = baseline + qMax<qreal>(1.0, cellHeight_ / 12);
        painter->drawLine(QPointF(cellRect.left(), underlineY),
                          QPointF(cellRect.right(), underlineY));
      }
      if (cell.attrs.strike) {
        const qreal strikeY = y + cellHeight_ / 2;
        painter->drawLine(QPointF(cellRect.left(), strikeY),
                          QPointF(cellRect.right(), strikeY));
      }
    }

    column += width;
  }
}

void TerminalWidget::drawSelection(QPainter *painter) {
  if (!hasSelection_) {
    return;
  }
  painter->setPen(Qt::NoPen);
  painter->setBrush(selectionColor_);

  for (int viewportRow = 0; viewportRow < rows_; ++viewportRow) {
    const int line = globalLineForViewportRow(viewportRow);
    if (line < selectionStartLine_ || line > selectionEndLine_) {
      continue;
    }
    const int startColumn = (line == selectionStartLine_) ? selectionStartColumn_ : 0;
    const int endColumn = (line == selectionEndLine_) ? selectionEndColumn_ : cols_ - 1;
    if (endColumn < startColumn) {
      continue;
    }
    painter->drawRect(QRectF(startColumn * cellWidth_, viewportRow * cellHeight_,
                             (endColumn - startColumn + 1) * cellWidth_,
                             cellHeight_));
  }
}

void TerminalWidget::drawCursor(QPainter *painter) {
  if (scrollOffset_ != 0 || !cursorVisible_ || !cursorOn_ || !hasFocus() ||
      !preeditString_.isEmpty()) {  // the preedit overlay owns the caret
    return;
  }

  VTermPos pos;
  vterm_state_get_cursorpos(state_, &pos);
  if (pos.row < 0 || pos.row >= rows_ || pos.col < 0 || pos.col >= cols_) {
    return;
  }

  const QRectF rect(pos.col * cellWidth_, pos.row * cellHeight_, cellWidth_,
                    cellHeight_);
  const QColor color = cursorColor_.isValid() ? cursorColor_ : defaultFg_;

  switch (cursorShape_) {
    case VTERM_PROP_CURSORSHAPE_UNDERLINE: {
      const qreal thickness = qMax<qreal>(1.0, cellHeight_ / 12);
      painter->fillRect(QRectF(rect.left(), rect.bottom() - thickness,
                               rect.width(), thickness),
                        color);
      break;
    }
    case VTERM_PROP_CURSORSHAPE_BAR_LEFT: {
      const qreal thickness = qMax<qreal>(1.0, cellWidth_ / 8);
      painter->fillRect(QRectF(rect.left(), rect.top(), thickness, rect.height()),
                        color);
      break;
    }
    default: {
      painter->fillRect(rect, color);
      VTermScreenCell cell;
      if (cellAtViewport(pos.row, pos.col, &cell) && cell.chars[0] != 0 &&
          !isWideContinuation(cell)) {
        painter->setFont(cell.width == 2 ? cjkFont_ : font_);
        painter->setPen(defaultBg_);
        painter->drawText(QPointF(rect.left(), pos.row * cellHeight_ + fontAscent_),
                          cellText(cell));
      }
      break;
    }
  }
}

void TerminalWidget::clearGlyphCache() { glyphCache_.clear(); }

QPixmap TerminalWidget::glyphPixmap(const QString &text, int cells, bool bold,
                                    const QColor &color,
                                    qreal devicePixelRatio) {
  const quint64 meta = (quint64(color.rgba()) << 16) |
                       (quint64(cells & 0x3) << 3) | (bold ? 2u : 0u) |
                       (devicePixelRatio >= 2.0 ? 1u : 0u);
  const QPair<QString, quint64> key(text, meta);
  const auto cached = glyphCache_.constFind(key);
  if (cached != glyphCache_.constEnd()) {
    return cached.value();
  }

  const qreal scale = devicePixelRatio >= 1.0 ? devicePixelRatio : 1.0;
  const int pixelWidth = qMax(1, int(std::ceil(cells * cellWidth_ * scale)));
  const int pixelHeight = qMax(1, int(std::ceil(cellHeight_ * scale)));

  QPixmap pixmap(pixelWidth, pixelHeight);
  pixmap.setDevicePixelRatio(scale);
  pixmap.fill(Qt::transparent);
  {
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    painter.setPen(color);
    if (cells > 1) {
      painter.setFont(cjkFont_);
      painter.drawText(QRectF(0, 0, cells * cellWidth_, cellHeight_),
                       Qt::AlignHCenter | Qt::AlignVCenter, text);
    } else {
      painter.setFont(bold ? boldFont_ : font_);
      painter.drawText(QPointF(0, fontAscent_), text);
    }
  }

  if (glyphCache_.size() >= 4096) {
    glyphCache_.clear();  // crude but keeps the cache bounded
  }
  glyphCache_.insert(key, pixmap);
  return pixmap;
}

void TerminalWidget::drawPreedit(QPainter *painter) {
  if (preeditString_.isEmpty() || scrollOffset_ != 0 || !vt_) {
    return;
  }

  VTermPos pos;
  vterm_state_get_cursorpos(state_, &pos);
  if (pos.row < 0 || pos.row >= rows_ || pos.col < 0 || pos.col >= cols_) {
    return;
  }

  const QVector<uint> codePoints = preeditString_.toUcs4();
  int totalCells = 0;
  for (uint codePoint : codePoints) {
    totalCells += codePointWidth(codePoint);
  }
  const int cells = qMin(totalCells, cols_ - pos.col);
  if (cells <= 0) {
    return;
  }

  const QRectF background(pos.col * cellWidth_, pos.row * cellHeight_,
                          cells * cellWidth_, cellHeight_);
  painter->fillRect(background, defaultBg_);
  painter->setFont(font_);
  painter->setPen(defaultFg_);

  qreal x = background.left();
  int drawnCells = 0;
  for (uint codePoint : codePoints) {
    const int width = codePointWidth(codePoint);
    if (drawnCells + width > cells) {
      break;
    }
    if (width > 0) {
      uint unit = codePoint;
      const QString glyph = QString::fromUcs4(&unit, 1);
      if (width == 2) {
        painter->setFont(cjkFont_);
        painter->drawText(QRectF(x, background.top(), width * cellWidth_,
                                 cellHeight_),
                          Qt::AlignHCenter | Qt::AlignVCenter, glyph);
        painter->setFont(font_);
      } else {
        painter->drawText(QPointF(x, background.top() + fontAscent_), glyph);
      }
      const qreal underlineY = background.bottom() - 1;
      painter->drawLine(QPointF(x, underlineY),
                        QPointF(x + width * cellWidth_ - 1, underlineY));
    }
    x += width * cellWidth_;
    drawnCells += width;
  }

  if (preeditCursorVisible_) {
    int caretCells = 0;
    int utf16Position = 0;
    for (uint codePoint : codePoints) {
      if (utf16Position >= preeditCursorPosition_) {
        break;
      }
      caretCells += codePointWidth(codePoint);
      utf16Position += (codePoint >= 0x10000) ? 2 : 1;
    }
    painter->fillRect(QRectF(background.left() + caretCells * cellWidth_,
                             background.top(),
                             qMax<qreal>(1.0, cellWidth_ / 8), cellHeight_),
                      defaultFg_);
  }
}

void TerminalWidget::clearPreedit() {
  if (preeditString_.isEmpty() && preeditAttributes_.isEmpty()) {
    return;
  }
  preeditString_.clear();
  preeditAttributes_.clear();
  preeditCursorVisible_ = false;
  preeditCursorPosition_ = 0;
  update();
}

// ---------------------------------------------------------------------------
// damage tracking
// ---------------------------------------------------------------------------

void TerminalWidget::addDamage(const VTermRect &rect) {
  if (rect.end_row <= rect.start_row || rect.end_col <= rect.start_col) {
    return;
  }
  const QRect cells(rect.start_col, rect.start_row, rect.end_col - rect.start_col,
                    rect.end_row - rect.start_row);
  dirtyCells_ = dirtyCells_.isNull() ? cells : dirtyCells_.united(cells);
  scheduleRepaint();
}

void TerminalWidget::addCellDamage(int row, int column) {
  VTermRect rect;
  rect.start_row = row;
  rect.end_row = row + 1;
  rect.start_col = column;
  rect.end_col = column + 1;
  addDamage(rect);
}

void TerminalWidget::scheduleRepaint() {
  if (!repaintTimer_.isActive()) {
    repaintTimer_.start();
  }
}

void TerminalWidget::flushRepaint() {
  if (!preeditString_.isEmpty()) {
    dirtyCells_ = QRect();
    update();
    return;
  }
  if (dirtyCells_.isNull()) {
    update();
    return;
  }

  const QRectF pixelRect(
      dirtyCells_.left() * cellWidth_,
      (dirtyCells_.top() + scrollOffset_) * cellHeight_,
      dirtyCells_.width() * cellWidth_, dirtyCells_.height() * cellHeight_);
  const QRect aligned = pixelRect.toAlignedRect().intersected(rect());
  dirtyCells_ = QRect();
  if (aligned.isEmpty()) {
    update();
  } else {
    update(aligned);
  }
}

void TerminalWidget::onCursorMoved(const VTermPos &oldPos, const VTermPos &pos) {
  if (oldPos.row >= 0 && oldPos.row < rows_ && oldPos.col >= 0 && oldPos.col < cols_) {
    addCellDamage(oldPos.row, oldPos.col);
  }
  if (pos.row >= 0 && pos.row < rows_ && pos.col >= 0 && pos.col < cols_) {
    addCellDamage(pos.row, pos.col);
  }
  cursorOn_ = true;
  scheduleRepaint();
}

// ---------------------------------------------------------------------------
// scrolling
// ---------------------------------------------------------------------------

void TerminalWidget::updateScrollBar() {
  if (!scrollBar_) {
    return;
  }
  const int maximum = qMax(0, int(scrollback_.size()));
  QSignalBlocker blocker(scrollBar_);
  scrollBar_->setRange(0, maximum);
  scrollBar_->setPageStep(qMax(1, rows_));
  if (scrollOffset_ > maximum) {
    scrollOffset_ = maximum;
  }
  scrollBar_->setValue(maximum - scrollOffset_);
}

void TerminalWidget::scrollBy(int lines) {
  const int maximum = int(scrollback_.size());
  const int target = qBound(0, scrollOffset_ + lines, maximum);
  if (target == scrollOffset_) {
    return;
  }
  scrollOffset_ = target;
  updateScrollBar();
  update();
}

void TerminalWidget::scrollToBottom() {
  if (scrollOffset_ == 0) {
    return;
  }
  scrollOffset_ = 0;
  updateScrollBar();
  update();
}

void TerminalWidget::clearScrollback() {
  scrollback_.clear();
  scrollOffset_ = 0;
  clearSelection();
  updateScrollBar();
  update();
}

// ---------------------------------------------------------------------------
// input
// ---------------------------------------------------------------------------

VTermModifier TerminalWidget::toVTermModifier(Qt::KeyboardModifiers modifiers) {
  int result = VTERM_MOD_NONE;
  if (modifiers & Qt::ShiftModifier) {
    result |= VTERM_MOD_SHIFT;
  }
  if (modifiers & Qt::AltModifier) {
    result |= VTERM_MOD_ALT;
  }
  if (modifiers & Qt::ControlModifier) {
    result |= VTERM_MOD_CTRL;
  }
  return VTermModifier(result);
}

void TerminalWidget::sendKey(VTermKey key, Qt::KeyboardModifiers modifiers) {
  scrollToBottom();  // typing always brings the live prompt back into view
  vterm_keyboard_key(vt_, key, toVTermModifier(modifiers));
}

void TerminalWidget::sendText(const QString &text,
                              Qt::KeyboardModifiers modifiers) {
  if (text.isEmpty()) {
    return;
  }
  scrollToBottom();
  const QVector<uint> codePoints = text.toUcs4();
  const VTermModifier modifier = toVTermModifier(modifiers);
  for (int i = 0; i < codePoints.size(); ++i) {
    vterm_keyboard_unichar(vt_, codePoints.at(i), modifier);
  }
}

void TerminalWidget::keyPressEvent(QKeyEvent *event) {
  const Qt::KeyboardModifiers modifiers = event->modifiers();
  const bool control = modifiers.testFlag(Qt::ControlModifier);
  const bool shift = modifiers.testFlag(Qt::ShiftModifier);

  // Clipboard / selection shortcuts take precedence over terminal input.
  if (control && shift) {
    switch (event->key()) {
      case Qt::Key_C:
        copySelection();
        return;
      case Qt::Key_V:
        paste();
        return;
      case Qt::Key_A:
        selectAll();
        return;
      case Qt::Key_Home:
        scrollBy(int(scrollback_.size()));  // newest page of history
        return;
      case Qt::Key_End:
        scrollToBottom();
        return;
      default:
        break;
    }
  }

  // Shift+PageUp/PageDown browse the scrollback instead of being sent to the
  // application (same convention as xterm).
  if (shift && !control && !modifiers.testFlag(Qt::AltModifier)) {
    if (event->key() == Qt::Key_PageUp) {
      scrollBy(qMax(1, rows_ - 1));
      return;
    }
    if (event->key() == Qt::Key_PageDown) {
      scrollBy(-qMax(1, rows_ - 1));
      return;
    }
  }

  switch (event->key()) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
      sendKey(VTERM_KEY_ENTER, modifiers);
      return;
    case Qt::Key_Tab:
      sendKey(VTERM_KEY_TAB, modifiers);
      return;
    case Qt::Key_Backtab:
      sendText(QStringLiteral("\x1b[Z"), Qt::NoModifier);
      return;
    case Qt::Key_Backspace:
      sendKey(VTERM_KEY_BACKSPACE, modifiers);
      return;
    case Qt::Key_Escape:
      sendKey(VTERM_KEY_ESCAPE, modifiers);
      return;
    case Qt::Key_Insert:
      sendKey(VTERM_KEY_INS, modifiers);
      return;
    case Qt::Key_Delete:
      sendKey(VTERM_KEY_DEL, modifiers);
      return;
    case Qt::Key_Home:
      sendKey(VTERM_KEY_HOME, modifiers);
      return;
    case Qt::Key_End:
      sendKey(VTERM_KEY_END, modifiers);
      return;
    case Qt::Key_PageUp:
      sendKey(VTERM_KEY_PAGEUP, modifiers);
      return;
    case Qt::Key_PageDown:
      sendKey(VTERM_KEY_PAGEDOWN, modifiers);
      return;
    case Qt::Key_Up:
      sendKey(VTERM_KEY_UP, modifiers);
      return;
    case Qt::Key_Down:
      sendKey(VTERM_KEY_DOWN, modifiers);
      return;
    case Qt::Key_Left:
      sendKey(VTERM_KEY_LEFT, modifiers);
      return;
    case Qt::Key_Right:
      sendKey(VTERM_KEY_RIGHT, modifiers);
      return;
    default:
      break;
  }

  if (event->key() >= Qt::Key_F1 && event->key() <= Qt::Key_F35) {
    const int index = event->key() - Qt::Key_F1 + 1;
    sendKey(VTermKey(VTERM_KEY_FUNCTION_0 + index), modifiers);
    return;
  }

  // Ctrl+letter must become a control byte, not the letter itself.
  if (control && !modifiers.testFlag(Qt::AltModifier) && event->key() >= Qt::Key_A &&
      event->key() <= Qt::Key_Z) {
    const uint32_t codePoint = uint32_t(event->key() - Qt::Key_A + 1);
    vterm_keyboard_unichar(vt_, codePoint, VTERM_MOD_NONE);
    return;
  }

  const QString text = event->text();
  if (!text.isEmpty()) {
    sendText(text, modifiers);
    return;
  }

  QWidget::keyPressEvent(event);
}

void TerminalWidget::inputMethodEvent(QInputMethodEvent *event) {
  if (!event->commitString().isEmpty()) {
    clearPreedit();
    sendText(event->commitString(), Qt::NoModifier);
  }

  const QString preedit = event->preeditString();
  if (preedit != preeditString_) {
    if (!preedit.isEmpty() && scrollOffset_ != 0) {
      scrollToBottom();  // the overlay is anchored to the live cursor
    }
    preeditString_ = preedit;
    preeditAttributes_ = event->attributes();
    preeditCursorVisible_ = false;
    preeditCursorPosition_ = 0;
    for (const QInputMethodEvent::Attribute &attribute : preeditAttributes_) {
      if (attribute.type == QInputMethodEvent::Cursor) {
        preeditCursorVisible_ = attribute.length > 0;
        preeditCursorPosition_ = attribute.start;
        break;
      }
    }
    update();
  }
  event->accept();
}

QVariant TerminalWidget::inputMethodQuery(Qt::InputMethodQuery query) const {
  switch (query) {
    case Qt::ImCursorRectangle:
      return cursorRect();
    case Qt::ImFont:
      return font_;
    case Qt::ImCursorPosition:
    case Qt::ImAnchorPosition:
      return 0;
    case Qt::ImSurroundingText:
    case Qt::ImCurrentSelection:
      return QString();
    case Qt::ImEnabled:
      return true;
    case Qt::ImHints:
      return int(Qt::ImhNoPredictiveText);
    default:
      return QVariant();
  }
}

// ---------------------------------------------------------------------------
// focus / mouse
// ---------------------------------------------------------------------------

void TerminalWidget::focusInEvent(QFocusEvent *event) {
  QWidget::focusInEvent(event);
  if (state_) {
    vterm_state_focus_in(state_);
  }
  cursorOn_ = true;
  const QRect cursor = cursorRect();
  if (!cursor.isEmpty()) {
    update(cursor);
  }
}

void TerminalWidget::focusOutEvent(QFocusEvent *event) {
  QWidget::focusOutEvent(event);
  if (state_) {
    vterm_state_focus_out(state_);
  }
  clearPreedit();
  update();
}

bool TerminalWidget::focusNextPrevChild(bool next) {
  Q_UNUSED(next);
  return false;
}

void TerminalWidget::mousePressEvent(QMouseEvent *event) {
  setFocus(Qt::MouseFocusReason);

  // Holding Shift selects text even when the application enabled mouse
  // reporting (xterm convention); useful inside vim / tmux / htop.
  const bool shiftSelect = event->button() == Qt::LeftButton &&
                           event->modifiers().testFlag(Qt::ShiftModifier);
  if (mouseMode_ != VTERM_PROP_MOUSE_NONE && !shiftSelect) {
    mouseReportActive_ = true;
    reportMouseButton(event, true);
    return;
  }

  if (event->button() == Qt::LeftButton) {
    startSelection(event->pos());
    return;
  }
  if (event->button() == Qt::MiddleButton) {
    paste();
    return;
  }
  QWidget::mousePressEvent(event);
}

void TerminalWidget::mouseMoveEvent(QMouseEvent *event) {
  if (mouseMode_ != VTERM_PROP_MOUSE_NONE &&
      !event->modifiers().testFlag(Qt::ShiftModifier)) {
    if (mouseMode_ == VTERM_PROP_MOUSE_MOVE ||
        (mouseMode_ == VTERM_PROP_MOUSE_DRAG && mouseReportActive_)) {
      reportMouseMove(event->pos(), event->modifiers());
    }
    return;
  }
  if (selecting_ && event->buttons().testFlag(Qt::LeftButton)) {
    extendSelection(event->pos());
    return;
  }
  QWidget::mouseMoveEvent(event);
}

void TerminalWidget::mouseReleaseEvent(QMouseEvent *event) {
  if (mouseReportActive_) {
    mouseReportActive_ = false;
    reportMouseButton(event, false);
    return;
  }
  if (event->button() == Qt::LeftButton && selecting_) {
    selecting_ = false;
    // A plain click (no drag) must not leave a one-cell selection behind.
    if (selectionIsEmpty()) {
      hasSelection_ = false;
    } else {
      normalizeSelection();
    }
    update();
    return;
  }
  QWidget::mouseReleaseEvent(event);
}

void TerminalWidget::mouseDoubleClickEvent(QMouseEvent *event) {
  if (mouseMode_ != VTERM_PROP_MOUSE_NONE &&
      !event->modifiers().testFlag(Qt::ShiftModifier)) {
    mouseReportActive_ = true;
    reportMouseButton(event, true);
    mouseReportActive_ = false;
    reportMouseButton(event, false);
    return;
  }
  if (event->button() == Qt::LeftButton) {
    selectWordAt(event->pos());
    return;
  }
  QWidget::mouseDoubleClickEvent(event);
}

void TerminalWidget::wheelEvent(QWheelEvent *event) {
  const int delta = event->angleDelta().y();
  if (delta == 0) {
    return;
  }
  if (mouseMode_ != VTERM_PROP_MOUSE_NONE &&
      !event->modifiers().testFlag(Qt::ShiftModifier)) {
    reportWheel(event->pos(), delta, event->modifiers());
    return;
  }
  scrollBy(delta > 0 ? kScrollStep : -kScrollStep);
  event->accept();
}

void TerminalWidget::reportMouseMove(const QPoint &position,
                                     Qt::KeyboardModifiers modifiers) {
  const QPoint cell = cellAtPosition(position);
  vterm_mouse_move(vt_, cell.y(), cell.x(), toVTermModifier(modifiers));
}

void TerminalWidget::reportMouseButton(QMouseEvent *event, bool pressed) {
  int button = 0;
  switch (event->button()) {
    case Qt::LeftButton:
      button = 1;
      break;
    case Qt::MiddleButton:
      button = 2;
      break;
    case Qt::RightButton:
      button = 3;
      break;
    default:
      return;
  }
  scrollToBottom();
  const QPoint cell = cellAtPosition(event->pos());
  vterm_mouse_move(vt_, cell.y(), cell.x(), toVTermModifier(event->modifiers()));
  vterm_mouse_button(vt_, button, pressed, toVTermModifier(event->modifiers()));
}

void TerminalWidget::reportWheel(const QPoint &position, int delta,
                                 Qt::KeyboardModifiers modifiers) {
  scrollToBottom();
  const QPoint cell = cellAtPosition(position);
  const int button = delta > 0 ? 4 : 5;
  vterm_mouse_move(vt_, cell.y(), cell.x(), toVTermModifier(modifiers));
  vterm_mouse_button(vt_, button, true, toVTermModifier(modifiers));
  vterm_mouse_button(vt_, button, false, toVTermModifier(modifiers));
}

// ---------------------------------------------------------------------------
// selection / clipboard
// ---------------------------------------------------------------------------

void TerminalWidget::startSelection(const QPoint &position) {
  const QPoint cell = cellAtPosition(position);
  selectionAnchorLine_ = globalLineForViewportRow(cell.y());
  selectionAnchorColumn_ = cell.x();
  selectionCurrentLine_ = selectionAnchorLine_;
  selectionCurrentColumn_ = selectionAnchorColumn_;
  selectionStartLine_ = selectionAnchorLine_;
  selectionStartColumn_ = selectionAnchorColumn_;
  selectionEndLine_ = selectionAnchorLine_;
  selectionEndColumn_ = selectionAnchorColumn_;
  selecting_ = true;
  hasSelection_ = false;
  update();
}

void TerminalWidget::extendSelection(const QPoint &position) {
  const QPoint cell = cellAtPosition(position);
  selectionCurrentLine_ = globalLineForViewportRow(cell.y());
  selectionCurrentColumn_ = cell.x();
  if (selectionIsEmpty()) {
    hasSelection_ = false;
  } else {
    normalizeSelection();
  }
  update();
}

bool TerminalWidget::selectionIsEmpty() const {
  return selectionAnchorLine_ == selectionCurrentLine_ &&
         selectionAnchorColumn_ == selectionCurrentColumn_;
}

void TerminalWidget::selectWordAt(const QPoint &position) {
  const QPoint cell = cellAtPosition(position);
  const int line = globalLineForViewportRow(cell.y());

  int startColumn = cell.x();
  int endColumn = cell.x();
  VTermScreenCell current;

  while (startColumn > 0 &&
         cellAtGlobal(line, startColumn - 1, &current) && !isWideContinuation(current) &&
         current.chars[0] != ' ' && current.chars[0] != '\t' && current.chars[0] != 0) {
    --startColumn;
  }
  while (endColumn + 1 < cols_ && cellAtGlobal(line, endColumn + 1, &current) &&
         !isWideContinuation(current) && current.chars[0] != ' ' &&
         current.chars[0] != '\t' && current.chars[0] != 0) {
    ++endColumn;
  }

  selectionAnchorLine_ = line;
  selectionAnchorColumn_ = startColumn;
  selectionCurrentLine_ = line;
  selectionCurrentColumn_ = endColumn;
  hasSelection_ = true;
  normalizeSelection();
  update();
}

void TerminalWidget::normalizeSelection() {
  const bool forward = selectionAnchorLine_ < selectionCurrentLine_ ||
                       (selectionAnchorLine_ == selectionCurrentLine_ &&
                        selectionAnchorColumn_ <= selectionCurrentColumn_);
  if (forward) {
    selectionStartLine_ = selectionAnchorLine_;
    selectionStartColumn_ = selectionAnchorColumn_;
    selectionEndLine_ = selectionCurrentLine_;
    selectionEndColumn_ = selectionCurrentColumn_;
  } else {
    selectionStartLine_ = selectionCurrentLine_;
    selectionStartColumn_ = selectionCurrentColumn_;
    selectionEndLine_ = selectionAnchorLine_;
    selectionEndColumn_ = selectionAnchorColumn_;
  }
  hasSelection_ = true;
}

void TerminalWidget::selectAll() {
  const int totalLines = int(scrollback_.size()) + rows_;
  selectionAnchorLine_ = 0;
  selectionAnchorColumn_ = 0;
  selectionCurrentLine_ = totalLines - 1;
  selectionCurrentColumn_ = cols_ - 1;
  hasSelection_ = true;
  normalizeSelection();
  update();
}

void TerminalWidget::clearSelection() {
  selecting_ = false;
  hasSelection_ = false;
  update();
}

QString TerminalWidget::screenText() const {
  QString result;
  const int scrollbackCount = int(scrollback_.size());
  for (int row = 0; row < rows_; ++row) {
    QString line;
    const int globalLine = scrollbackCount + row - scrollOffset_;
    for (int column = 0; column < cols_; ++column) {
      VTermScreenCell cell;
      if (!cellAtGlobal(globalLine, column, &cell) || isWideContinuation(cell)) {
        continue;
      }
      line.append(cellText(cell));
    }
    while (line.endsWith(QLatin1Char(' '))) {
      line.chop(1);
    }
    result.append(line);
    if (row + 1 < rows_) {
      result.append(QLatin1Char('\n'));
    }
  }
  return result;
}

QString TerminalWidget::selectedText() const {
  if (!hasSelection_) {
    return QString();
  }

  QString result;
  for (int line = selectionStartLine_; line <= selectionEndLine_; ++line) {
    const int startColumn = (line == selectionStartLine_) ? selectionStartColumn_ : 0;
    const int endColumn = (line == selectionEndLine_) ? selectionEndColumn_ : cols_ - 1;
    QString lineText;
    for (int column = startColumn; column <= endColumn; ++column) {
      VTermScreenCell cell;
      if (!cellAtGlobal(line, column, &cell) || isWideContinuation(cell)) {
        continue;
      }
      lineText.append(cellText(cell));
    }
    while (lineText.endsWith(QLatin1Char(' '))) {
      lineText.chop(1);
    }
    result.append(lineText);
    if (line < selectionEndLine_) {
      result.append(QLatin1Char('\n'));
    }
  }
  return result;
}

void TerminalWidget::copySelection() {
  if (!hasSelection_) {
    return;
  }
  const QString text = selectedText();
  if (!text.isEmpty()) {
    QGuiApplication::clipboard()->setText(text);
  }
}

void TerminalWidget::paste() {
  if (!vt_) {
    return;
  }
  const QString text = QGuiApplication::clipboard()->text();
  if (text.isEmpty()) {
    return;
  }

  scrollToBottom();
  QString normalized = text;
  normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\r"));
  normalized.replace(QLatin1Char('\n'), QLatin1Char('\r'));

  vterm_keyboard_start_paste(vt_);
  const QVector<uint> codePoints = normalized.toUcs4();
  for (int i = 0; i < codePoints.size(); ++i) {
    vterm_keyboard_unichar(vt_, codePoints.at(i), VTERM_MOD_NONE);
  }
  vterm_keyboard_end_paste(vt_);
}

void TerminalWidget::contextMenuEvent(QContextMenuEvent *event) {
  QMenu menu(this);
  QAction *copyAction = menu.addAction(tr("复制"));
  copyAction->setEnabled(hasSelection_);
  QAction *pasteAction = menu.addAction(tr("粘贴"));
  menu.addSeparator();
  QAction *selectAllAction = menu.addAction(tr("全选"));
  QAction *clearAction = menu.addAction(tr("清空回滚"));
  clearAction->setEnabled(!scrollback_.empty());

  QAction *chosen = menu.exec(event->globalPos());
  if (chosen == copyAction) {
    copySelection();
  } else if (chosen == pasteAction) {
    paste();
  } else if (chosen == selectAllAction) {
    selectAll();
  } else if (chosen == clearAction) {
    clearScrollback();
  }
  event->accept();
}

// ---------------------------------------------------------------------------
// libvterm callbacks
// ---------------------------------------------------------------------------

int TerminalWidget::cbDamage(VTermRect rect, void *user) {
  static_cast<TerminalWidget *>(user)->addDamage(rect);
  return 1;
}

int TerminalWidget::cbMoveRect(VTermRect dest, VTermRect src, void *user) {
  Q_UNUSED(dest);
  Q_UNUSED(src);
  TerminalWidget *self = static_cast<TerminalWidget *>(user);
  VTermRect everything;
  everything.start_row = 0;
  everything.end_row = self->rows_;
  everything.start_col = 0;
  everything.end_col = self->cols_;
  self->addDamage(everything);
  return 1;
}

int TerminalWidget::cbMoveCursor(VTermPos pos, VTermPos oldpos, int visible,
                                 void *user) {
  Q_UNUSED(visible);
  static_cast<TerminalWidget *>(user)->onCursorMoved(oldpos, pos);
  return 1;
}

int TerminalWidget::cbSetTermProp(VTermProp prop, VTermValue *value, void *user) {
  TerminalWidget *self = static_cast<TerminalWidget *>(user);
  switch (prop) {
    case VTERM_PROP_TITLE: {
      const VTermStringFragment &fragment = value->string;
      if (fragment.initial) {
        self->pendingTitle_.clear();
      }
      if (fragment.str && fragment.len) {
        self->pendingTitle_ += QString::fromUtf8(fragment.str, int(fragment.len));
      }
      if (fragment.final) {
        self->title_ = self->pendingTitle_;
        emit self->titleChanged(self->title_);
      }
      break;
    }
    case VTERM_PROP_CURSORVISIBLE:
      self->cursorVisible_ = value->boolean != 0;
      self->update();
      break;
    case VTERM_PROP_CURSORBLINK:
      self->cursorBlink_ = value->boolean != 0;
      self->cursorOn_ = true;
      break;
    case VTERM_PROP_ALTSCREEN:
      self->altScreen_ = value->boolean != 0;
      if (self->altScreen_) {
        // vim/less/tmux take over the screen: show it, and drop any selection
        // that was made in the primary screen's scrollback.
        self->mouseReportActive_ = false;
        self->clearSelection();
        self->scrollToBottom();
      }
      self->updateScrollBar();
      self->update();
      break;
    case VTERM_PROP_CURSORSHAPE:
      self->cursorShape_ = value->number;
      self->update();
      break;
    case VTERM_PROP_MOUSE:
      self->mouseMode_ = value->number;
      break;
    case VTERM_PROP_REVERSE:
      self->update();
      break;
    default:
      break;
  }
  return 1;
}

int TerminalWidget::cbBell(void *user) {
  emit static_cast<TerminalWidget *>(user)->bell();
  return 1;
}

int TerminalWidget::cbResize(int rows, int cols, void *user) {
  Q_UNUSED(rows);
  Q_UNUSED(cols);
  TerminalWidget *self = static_cast<TerminalWidget *>(user);
  self->updateScrollBar();
  self->update();
  return 1;
}

int TerminalWidget::cbPushLine(int cols, const VTermScreenCell *cells, void *user) {
  if (cols <= 0) {
    return 1;
  }
  TerminalWidget *self = static_cast<TerminalWidget *>(user);
  QVector<VTermScreenCell> line(cols);
  std::memcpy(line.data(), cells, size_t(cols) * sizeof(VTermScreenCell));
  self->scrollback_.push_back(line);

  // Trim from the front one line at a time (std::deque keeps this O(1)) so the
  // buffer never exceeds the configured size.
  int trimmed = 0;
  while (int(self->scrollback_.size()) > self->scrollbackLimit_) {
    self->scrollback_.pop_front();
    ++trimmed;
  }
  if (trimmed > 0) {
    // Global line numbers shifted; keep any selection on the same text.
    self->selectionAnchorLine_ -= trimmed;
    self->selectionCurrentLine_ -= trimmed;
    self->selectionStartLine_ -= trimmed;
    self->selectionEndLine_ -= trimmed;
    if (self->hasSelection_ && self->selectionEndLine_ < 0) {
      self->clearSelection();
    } else if (self->hasSelection_) {
      self->selectionStartLine_ = qMax(0, self->selectionStartLine_);
    }
  }

  if (self->scrollOffset_ > 0) {
    ++self->scrollOffset_;  // keep the visible lines stable
  }
  self->updateScrollBar();
  return 1;
}

int TerminalWidget::cbPopLine(int cols, VTermScreenCell *cells, void *user) {
  TerminalWidget *self = static_cast<TerminalWidget *>(user);
  if (self->scrollback_.empty() || cols <= 0) {
    return 0;
  }

  const QVector<VTermScreenCell> line = self->scrollback_.back();
  self->scrollback_.pop_back();
  const int count = qMin(cols, line.size());
  std::memcpy(cells, line.constData(), size_t(count) * sizeof(VTermScreenCell));
  for (int i = count; i < cols; ++i) {
    std::memset(&cells[i], 0, sizeof(VTermScreenCell));
  }
  self->updateScrollBar();
  self->update();
  return 1;
}

int TerminalWidget::cbClearScrollback(void *user) {
  TerminalWidget *self = static_cast<TerminalWidget *>(user);
  self->scrollback_.clear();
  self->scrollOffset_ = 0;
  self->clearSelection();
  self->updateScrollBar();
  return 1;
}

void TerminalWidget::cbOutput(const char *bytes, size_t len, void *user) {
  if (!len) {
    return;
  }
  TerminalWidget *self = static_cast<TerminalWidget *>(user);
  emit self->input(QByteArray(bytes, int(len)));
}

int TerminalWidget::cbSelectionSet(VTermSelectionMask mask,
                                   VTermStringFragment fragment, void *user) {
  TerminalWidget *self = static_cast<TerminalWidget *>(user);
  if (fragment.initial) {
    self->oscSelectionBuffer_.clear();
  }
  if (fragment.str && fragment.len) {
    self->oscSelectionBuffer_.append(fragment.str, int(fragment.len));
  }
  if (fragment.final && (mask & VTERM_SELECTION_CLIPBOARD)) {
    QGuiApplication::clipboard()->setText(
        QString::fromUtf8(self->oscSelectionBuffer_));
    self->oscSelectionBuffer_.clear();
  }
  return 1;
}

int TerminalWidget::cbSelectionQuery(VTermSelectionMask mask, void *user) {
  Q_UNUSED(mask);
  Q_UNUSED(user);
  return 0;  // querying the clipboard is not supported
}
