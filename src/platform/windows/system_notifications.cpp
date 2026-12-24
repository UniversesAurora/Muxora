#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Notifications.h>

#include "common/system_notifications.hpp"

#include <QCoreApplication>
#include <QSettings>
#include <algorithm>
#include <deque>

using namespace Qt::StringLiterals;
using namespace winrt::Windows::UI::Notifications;

namespace muxora {
namespace {

constexpr wchar_t appId[] = L"Muxora.Muxora";
constexpr wchar_t group[] = L"Muxora"; // To name one to remove, which needs a group.
constexpr size_t most = 20; // As many as Windows keeps of one program.

struct Shown {
    QUuid pane;
    ToastNotification toast; // Tells of a click only while it exists.
};
std::deque<Shown> shown;
ToastNotifier notifier{nullptr};

void start()
{
    // Only for the notifications. As the ID of the process it would separate
    // the window from a shortcut that the user pinned to the taskbar.
    QSettings(u"HKEY_CURRENT_USER\\Software\\Classes\\AppUserModelId\\"_s + QString::fromWCharArray(appId), QSettings::NativeFormat)
        .setValue(u"DisplayName"_s, u"Muxora"_s);
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    qAddPostRoutine([] {
        shown.clear();
        notifier = nullptr;
        winrt::uninit_apartment();
    });
    notifier = ToastNotificationManager::CreateToastNotifier(appId);
}

winrt::hstring tagOf(QUuid id)
{
    return winrt::hstring(id.toString(QUuid::Id128).toStdWString());
}

} // namespace

bool showSystemNotification(const SystemNotification& notification, std::function<void()> activated)
try {
    if (!notifier)
        start();
    winrt::Windows::Data::Xml::Dom::XmlDocument xml;
    xml.LoadXml((u"<toast><visual><binding template=\"ToastGeneric\"><text>"_s + notification.title.toHtmlEscaped() + u"</text><text>"_s
                 + notification.text.toHtmlEscaped() + u"</text></binding></visual></toast>"_s).toStdWString());
    ToastNotification toast(xml);
    // One with the same name takes the place of the one before.
    toast.Tag(tagOf(notification.pane.isNull() ? QUuid::createUuid() : notification.pane));
    toast.Group(group);
    toast.Activated([activated = std::move(activated)](const auto&, const auto&) {
        QMetaObject::invokeMethod(qApp, activated, Qt::QueuedConnection); // This is a thread of Windows.
    });
    notifier.Show(toast);
    if (!notification.pane.isNull())
        std::erase_if(shown, [&](const Shown& before) { return before.pane == notification.pane; });
    if (shown.size() == most)
        shown.pop_front();
    shown.push_back({notification.pane, toast});
    return true;
} catch (const winrt::hresult_error& error) {
    qWarning("Could not show a notification: %ls", error.message().c_str());
    return false;
}

void removeSystemNotification(QUuid pane)
try {
    if (std::erase_if(shown, [&](const Shown& one) { return one.pane == pane; }) > 0)
        ToastNotificationManager::History().Remove(tagOf(pane), group, appId);
} catch (const winrt::hresult_error& error) {
    qWarning("Could not remove a notification: %ls", error.message().c_str()); // The user may have done so.
}

} // namespace muxora
