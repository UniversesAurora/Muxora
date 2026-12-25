// SPDX-License-Identifier: MIT
#pragma once

#include <QtGlobal>

QT_FORWARD_DECLARE_CLASS(QWindow)

namespace glass_ui {

// Whether a window that is there is kept off the screen. Windows brings a
// window back with what was in it when it was hidden, until it has drawn anew.
#ifdef Q_OS_WIN
void setCloaked(QWindow* window, bool cloaked);
#else
inline void setCloaked(QWindow*, bool) {}
#endif

} // namespace glass_ui
