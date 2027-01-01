// SPDX-License-Identifier: MIT
#include "../display_state.hpp"

#include <QGuiApplication>
#include <windows.h>
#include <powrprof.h>

namespace glass_ui {

DisplayState::DisplayState(QObject* parent)
    : QObject(parent)
{
    // With this variable, and without real windows, Qt draws by a timer.
    if (qEnvironmentVariableIntValue("QT_D3D_NO_VBLANK_THREAD") || QGuiApplication::platformName() != QLatin1String("windows"))
        return;
    DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS subscription{};
    subscription.Context = this;
    // Called on a thread of the system, and at once with what is now.
    subscription.Callback = [](void* context, ULONG type, void* setting) -> ULONG {
        if (type != PBT_POWERSETTINGCHANGE)
            return ERROR_SUCCESS;
        const auto* changed = static_cast<const POWERBROADCAST_SETTING*>(setting);
        const bool on = *reinterpret_cast<const DWORD*>(changed->Data) != PowerMonitorOff;
        auto* state = static_cast<DisplayState*>(context);
        QMetaObject::invokeMethod(state, [state, on] { state->set(on); }, Qt::QueuedConnection);
        return ERROR_SUCCESS;
    };
    PowerSettingRegisterNotification(&GUID_CONSOLE_DISPLAY_STATE, DEVICE_NOTIFY_CALLBACK, &subscription, &notification_);
}

DisplayState::~DisplayState()
{
    if (notification_)
        PowerSettingUnregisterNotification(notification_);
}

} // namespace glass_ui
