#pragma once

class QWindow;

namespace muxora {

// What a window that comes down from the edge of the screen needs of the system.

void setAlwaysOnTop(QWindow& window, bool onTop);
// Cuts off what is below this share of its height; with 1 nothing.
void showUpperPart(QWindow& window, double share);
// The program that was in front before gets the keyboard back.
void hideAndReturnFocus(QWindow& window);
// Also when one of its menus or dialogs has it. Qt knows this only later, and
// nothing of the dialogs of the system.
[[nodiscard]] bool hasFocus(const QWindow& window);

} // namespace muxora
