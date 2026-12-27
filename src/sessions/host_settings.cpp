#include "host_settings.hpp"

#include "ssh_hosts.hpp"

#include <QDir>

using namespace Qt::StringLiterals;

namespace muxora {

HostSettings::HostSettings(const QString& userDirectory, const SshHosts& hosts, QObject* parent)
    : QObject(parent)
    , hosts_(hosts)
    , file_(userDirectory + u"/ssh-alias-overrides.json"_s)
{
    connect(&watched_, &WatchedFiles::changed, this, &HostSettings::read);
    connect(&hosts_, &SshHosts::changed, this, &HostSettings::forgetMissing);
    read();
    forgetMissing();
}

QJsonObject HostSettings::of(const QString& host) const
{
    return file_.of(host)["settings"_L1].toObject();
}

QString HostSettings::icon(const QString& host) const
{
    return file_.of(host)["icon"_L1].toString();
}

bool HostSettings::setIcon(const QString& host, const QString& icon, QString* error)
{
    read(); // Another program may have just changed it.
    if (!problem_.isEmpty()) {
        *error = problem_;
        return false;
    }
    const QJsonValue value = icon.isEmpty() ? QJsonValue(QJsonValue::Undefined) : QJsonValue(icon);
    if (!file_.set(host, u"icon"_s, value, error))
        return false;
    emit changed();
    return true;
}

bool HostSettings::rename(const QString& from, const QString& to, QString* error)
{
    read(); // Another program may have just changed it.
    *error = problem_;
    return problem_.isEmpty() && file_.rename(from, to, error);
}

void HostSettings::read()
{
    const OverridesFile before = file_;
    const QString problemBefore = problem_;
    QString error;
    watched_.watch({file_.path()});
    problem_ = file_.read(&error) ? QString() : QDir::toNativeSeparators(file_.path()) + u": "_s + error;
    if (file_ != before || problem_ != problemBefore)
        emit changed();
}

// Never on a guess: a configuration without any hosts may be one that another
// program is just putting in place.
void HostSettings::forgetMissing()
{
    read(); // Another program may have just changed it.
    if (!problem_.isEmpty() || !hosts_.unreadable().isEmpty() || hosts_.names().isEmpty())
        return;
    QString error;
    if (!file_.forget([this](const QString& host) { return !hosts_.names().contains(host); }, &error))
        problem_ = QDir::toNativeSeparators(file_.path()) + u": "_s + error;
    emit changed();
}

} // namespace muxora
