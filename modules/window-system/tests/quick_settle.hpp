// SPDX-License-Identifier: MIT
#pragma once

#include <QEventLoop>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QTimer>

namespace quick_settle {
// The frames that a window shows. The render thread tells of them, and would go
// on calling a QSignalSpy that is being deleted; this hears of them in its own.
class Frames final : public QObject {
public:
    explicit Frames(QQuickWindow* window)
    {
        connect(window, &QQuickWindow::frameSwapped, this, [this] { ++count; loop_.quit(); }, Qt::QueuedConnection);
    }
    void wait(int milliseconds)
    {
        QTimer::singleShot(milliseconds, &loop_, &QEventLoop::quit);
        loop_.exec();
    }
    int count = 0;
private:
    QEventLoop loop_;
};

// Runs what is queued and lets every shown window draw it: the first frame
// polishes the items, the second has what that polishing changed.
inline void settle()
{
    for (int frame = 0; frame < 2; ++frame) {
        QCoreApplication::processEvents();
        for (auto* shown : QGuiApplication::topLevelWindows()) {
            auto* window = qobject_cast<QQuickWindow*>(shown);
            if (!window || !window->isExposed()) continue;
            Frames drawn(window);
            window->update();
            drawn.wait(1000);
        }
    }
    QCoreApplication::processEvents();
}
} // namespace quick_settle
