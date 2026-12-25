#include "device_targets.hpp"

#include <QRegularExpression>
#include <QUrl>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

bool hasSpaces(const QString& text)
{
    return std::ranges::any_of(text, [](QChar c) { return c.isSpace() || c.category() == QChar::Other_Control; });
}

} // namespace

std::optional<TelnetTarget> TelnetTarget::parse(const QString& text)
{
    const QUrl url(text.trimmed(), QUrl::StrictMode);
    if (url.scheme() != "telnet"_L1 || !url.isValid() || (!url.path().isEmpty() && url.path() != "/"_L1))
        return {};
    const TelnetTarget target{url.host(), url.port(usualPort)};
    return target.valid() ? std::optional(target) : std::nullopt;
}

QString TelnetTarget::text() const
{
    const QString address = u"telnet://"_s + (host.contains(u':') ? u'[' + host + u']' : host);
    return port == usualPort ? address : address + u':' + QString::number(port);
}

bool TelnetTarget::valid() const
{
    QUrl url;
    url.setHost(host, QUrl::StrictMode);
    return !url.host().isEmpty() && port > 0 && port <= 65535;
}

const QStringList& SerialTarget::parities()
{
    static const QStringList names{u"none"_s, u"even"_s, u"odd"_s, u"space"_s, u"mark"_s};
    return names;
}

const QStringList& SerialTarget::stopBitCounts()
{
    static const QStringList names{u"1"_s, u"1.5"_s, u"2"_s};
    return names;
}

const QStringList& SerialTarget::flowControls()
{
    static const QStringList names{u"none"_s, u"hardware"_s, u"software"_s};
    return names;
}

const QList<int>& SerialTarget::usualBaudRates()
{
    static const QList<int> rates{110, 300, 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600, 1500000};
    return rates;
}

std::optional<SerialTarget> SerialTarget::parse(const QString& text)
{
    static const QRegularExpression pattern(u"^serial://(.+?)(?::(\\d{1,9}))?$"_s, QRegularExpression::CaseInsensitiveOption);
    const auto match = pattern.match(text.trimmed());
    if (!match.hasMatch())
        return {};
    SerialTarget target{.port = match.captured(1)};
    if (match.hasCaptured(2))
        target.baudRate = match.captured(2).toInt();
    return target.valid() ? std::optional(target) : std::nullopt;
}

QString SerialTarget::text() const
{
    return u"serial://%1:%2"_s.arg(port).arg(baudRate);
}

bool SerialTarget::valid() const
{
    return !port.isEmpty() && !hasSpaces(port) && baudRate > 0 && dataBits >= 5 && dataBits <= 8;
}

} // namespace muxora
