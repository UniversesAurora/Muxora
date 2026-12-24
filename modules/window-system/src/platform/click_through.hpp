// SPDX-License-Identifier: MIT
#pragma once

#include <QPointF>
#include <functional>

class QWindow;

namespace window_system {

// Where `solid` says no, in the window's coordinates, the mouse reaches what
// is below this partly transparent window. macOS does so by itself where
// nothing is drawn; Windows takes the whole rectangle for the window's.
void letClicksThrough(QWindow* window, std::function<bool(QPointF)> solid);

} // namespace window_system
