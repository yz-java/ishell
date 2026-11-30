#ifndef APPTHEME_H
#define APPTHEME_H

class QApplication;
class QPushButton;

// Applies the global ishell theme: Fusion style, UI font, palette and the
// stylesheet in :/theme.qss.  Called once from main() before the main window
// is created.
void applyAppTheme(QApplication &app);

// Marks a button as the accent/primary action (blue in the stylesheet) and
// re-polishes it so a property set after widget construction takes effect.
void markPrimaryButton(QPushButton *button);

#endif  // APPTHEME_H
