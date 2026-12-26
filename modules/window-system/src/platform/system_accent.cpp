// SPDX-License-Identifier: MIT
#include "system_accent.hpp"

#include <QGuiApplication>
#include <QPalette>

namespace window_system {

QColor systemAccentColor()
{
#ifdef Q_OS_WIN
    // Qt gives as Accent the darker or paler one that Fluent controls use.
    return QGuiApplication::palette().color(QPalette::Active, QPalette::Highlight);
#else
    return QGuiApplication::palette().color(QPalette::Active, QPalette::Accent);
#endif
}

} // namespace window_system
