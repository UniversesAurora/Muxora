// SPDX-License-Identifier: MIT
#include "animation_pace.hpp"

#include <QAbstractAnimation>
#include <QPointer>
#include <private/qsgrenderloop_p.h>

namespace glass_ui {

void paceAnimationsByTimer(bool timer)
{
    // Of Qt Quick, while it is set aside. Without it Qt uses a timer.
    static QPointer<QAnimationDriver> byFrames;
    if (timer == !byFrames.isNull())
        return;
    if (!timer) {
        byFrames->install();
        byFrames.clear();
    } else if (QAnimationDriver* driver = QSGRenderLoop::instance()->animationDriver()) {
        driver->uninstall();
        byFrames = driver;
    }
}

} // namespace glass_ui
