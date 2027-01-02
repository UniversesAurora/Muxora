// SPDX-License-Identifier: MIT
#include "../display_state.hpp"

#include "../../motion/animation_pace.hpp"

#include <QGuiApplication>
#include <windows.h>
#include <powrprof.h>

namespace glass_ui {

void keepAnimationsGoingWithoutDisplay()
{
    static bool watches = false;
    // With this variable, and without real windows, Qt draws by a timer.
    if (watches || qEnvironmentVariableIntValue("QT_D3D_NO_VBLANK_THREAD") || QGuiApplication::platformName() != QLatin1String("windows"))
        return;
    watches = true;
    DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS subscription{};
    // Called on a thread of the system, and at once with what is now.
    subscription.Callback = [](void*, ULONG type, void* setting) -> ULONG {
        if (type != PBT_POWERSETTINGCHANGE)
            return ERROR_SUCCESS;
        const auto* changed = static_cast<const POWERBROADCAST_SETTING*>(setting);
        const bool off = *reinterpret_cast<const DWORD*>(changed->Data) == PowerMonitorOff;
        QMetaObject::invokeMethod(qApp, [off] { paceAnimationsByTimer(off); }, Qt::QueuedConnection);
        return ERROR_SUCCESS;
    };
    static HPOWERNOTIFY notification = nullptr;
    PowerSettingRegisterNotification(&GUID_CONSOLE_DISPLAY_STATE, DEVICE_NOTIFY_CALLBACK, &subscription, &notification);
    qAddPostRoutine([] { PowerSettingUnregisterNotification(notification); });
}

} // namespace glass_ui
