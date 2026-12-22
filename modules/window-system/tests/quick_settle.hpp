// SPDX-License-Identifier: MIT
#pragma once

#include <QGuiApplication>
#include <QQuickWindow>
#include <QSignalSpy>

namespace quick_settle {
// Runs what is queued and lets every shown window draw it: the first frame
// polishes the items, the second has what that polishing changed.
inline void settle()
{
    for (int frame = 0; frame < 2; ++frame) {
        QCoreApplication::processEvents();
        for (auto* shown : QGuiApplication::topLevelWindows()) {
            auto* window = qobject_cast<QQuickWindow*>(shown);
            if (!window || !window->isExposed()) continue;
            QSignalSpy drawn(window, &QQuickWindow::frameSwapped);
            window->update();
            drawn.wait(1000);
        }
    }
    QCoreApplication::processEvents();
}
} // namespace quick_settle
