// SPDX-License-Identifier: MIT
#pragma once

#include <QAccessibilityHints>
#include <QGuiApplication>
#include <QStyleHints>

namespace window_system::quick {

// The system's "reduce motion" setting, "show animations" on Windows. Qt keeps
// it up to date, so pointer and frame paths may ask freely.
[[nodiscard]] inline bool systemAnimationsEnabled()
{
    return QGuiApplication::styleHints()->accessibility()->motionPreference() != Qt::MotionPreference::ReducedMotion;
}

} // namespace window_system::quick
