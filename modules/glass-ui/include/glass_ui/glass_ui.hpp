// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QFont>
#include <QString>

class QQmlEngine;

namespace glass_ui {

// Makes `import GlassUi` available to every QQmlEngine. Call it once, before
// the first component is loaded.
void registerModule();

// What a program chooses for all controls; the rest of `GlassTheme` can be
// set in QML.
struct Look {
    bool dark = false;
    QColor accent;
    QFont font;      // its size is not used
    double unit = 1; // how long a point of macOS is in logical pixels
};
void setLook(QQmlEngine& engine, const Look& look);

// Whether things are to be at their end at once, for what a program moves itself.
bool reducesMotion(QQmlEngine& engine);

// How long the next `ToolTip` waits, in milliseconds, for a program that opens
// some itself. It is shorter just after another.
int toolTipDelay(QQmlEngine& engine);

// Where the words of the controls are translated, for QTranslator: with
// "_en.qm" or "_zh_CN.qm" behind it.
QString translationCatalog();

} // namespace glass_ui
