#ifndef TERMPALETTE_H
#define TERMPALETTE_H

#include <QColor>

#include <vterm.h>

// The classic xterm 256 color palette (16 base + 6x6x6 cube + 24 greys).
// Returned array has static storage; do not free.
inline const QColor *terminalPalette() {
  static QColor palette[256];
  static bool built = false;
  if (!built) {
    static const char *base16[16] = {
        "#000000", "#cd0000", "#00cd00", "#cdcd00", "#0000ee", "#cd00cd",
        "#00cdcd", "#e5e5e5", "#7f7f7f", "#ff0000", "#00ff00", "#ffff00",
        "#5c5cff", "#ff00ff", "#00ffff", "#ffffff"};
    for (int i = 0; i < 16; ++i) palette[i] = QColor(QString::fromLatin1(base16[i]));

    static const int levels[6] = {0, 95, 135, 175, 215, 255};
    for (int r = 0; r < 6; ++r) {
      for (int g = 0; g < 6; ++g) {
        for (int b = 0; b < 6; ++b) {
          palette[16 + 36 * r + 6 * g + b] = QColor(levels[r], levels[g], levels[b]);
        }
      }
    }
    for (int i = 0; i < 24; ++i) {
      const int v = 8 + i * 10;
      palette[232 + i] = QColor(v, v, v);
    }
    built = true;
  }
  return palette;
}

// Resolve a libvterm colour into a QColor, using the widget's defaults for
// "unset" foreground/background.
inline QColor terminalColor(const VTermColor &color, const QColor &defaultFg,
                            const QColor &defaultBg) {
  if (VTERM_COLOR_IS_DEFAULT_FG(&color)) {
    return defaultFg;
  }
  if (VTERM_COLOR_IS_DEFAULT_BG(&color)) {
    return defaultBg;
  }
  if (VTERM_COLOR_IS_RGB(&color)) {
    return QColor(color.rgb.red, color.rgb.green, color.rgb.blue);
  }
  return terminalPalette()[color.indexed.idx & 0xff];
}

#endif  // TERMPALETTE_H
