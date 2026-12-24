#include "key_approvals.hpp"

#include <QCoreApplication>
#include <algorithm>
#include <chrono>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

QString choice(const QJsonObject& settings, QLatin1StringView name, std::initializer_list<QLatin1StringView> choices)
{
    const QString value = settings[name].toString();
    return std::ranges::find(choices, value) == choices.end() ? QString(*choices.begin()) : value;
}

} // namespace

bool KeyApprovals::follow(const QJsonObject& settings)
{
    const QString ask = choice(settings, askSetting, {forApplication, forKey, always, never});
    const QString duration = choice(settings, durationSetting, {untilLock, hours8, hours24, untilLogout});
    if (ask == ask_ && duration == duration_)
        return false;
    ask_ = ask;
    duration_ = duration;
    until_.clear();
    return true;
}

QString KeyApprovals::nameOf(const Use& use) const
{
    const QString key = use.key.toString();
    if (!remembers())
        return {};
    // Which server that is, is not known, so it is this connection only.
    if (!use.server.isEmpty())
        return key + u"server"_s + QString::fromLatin1(use.server.toHex());
    if (ask_ == forKey)
        return key;
    return use.application.isEmpty() ? QString() : key + use.application;
}

bool KeyApprovals::allows(const Use& use, const QDateTime& now) const
{
    if (!asks())
        return true;
    const auto allowed = [&](const QString& name) {
        const auto found = until_.constFind(name);
        return found != until_.cend() && (!found->isValid() || now < *found);
    };
    return allowed(nameOf(use)) || (offersAllPrograms(use) && allowed(use.key.toString()));
}

void KeyApprovals::allow(const Use& use, const QDateTime& now, bool allPrograms)
{
    using namespace std::chrono_literals;
    if (const QString name = allPrograms ? use.key.toString() : nameOf(use); !name.isEmpty())
        until_[name] = duration_ == hours8 ? now.addDuration(8h) : duration_ == hours24 ? now.addDuration(24h) : QDateTime();
}

void KeyApprovals::locked()
{
    if (duration_ == untilLock)
        until_.clear();
}

QString KeyApprovals::duration() const
{
    return duration_ == hours8 ? QCoreApplication::translate("Muxora", "for 8 hours")
        : duration_ == hours24   ? QCoreApplication::translate("Muxora", "for 24 hours")
        : duration_ == untilLock ? QCoreApplication::translate("Muxora", "until the screen is locked")
                                 : QCoreApplication::translate("Muxora", "until you log out or shut down");
}

QString KeyApprovals::meaning(const Use& use) const
{
    if (nameOf(use).isEmpty())
        return {};
    const QString text = !use.server.isEmpty() ? QCoreApplication::translate("Muxora", "If you allow it, you are not asked again about this server and this key %1, or until it disconnects.")
        : ask_ == forKey                           ? QCoreApplication::translate("Muxora", "If you allow it, you are not asked again about this key %1, whatever program uses it.")
                                                   : QCoreApplication::translate("Muxora", "If you allow it, you are not asked again about this program and this key %1.");
    return text.arg(duration());
}

QString KeyApprovals::offer(const Use& use) const
{
    return offersAllPrograms(use) ? QCoreApplication::translate("Muxora", "Allow all programs to use this key %1").arg(duration()) : QString();
}

} // namespace muxora
