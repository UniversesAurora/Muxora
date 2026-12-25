#include "device_targets.hpp"

#include <QRegularExpression>
#include <QUrl>
#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

bool hasSpaces(const QString& text)
{
    return std::ranges::any_of(text, [](QChar c) { return c.isSpace() || c.category() == QChar::Other_Control; });
}

std::optional<std::pair<QString, int>> parseTcpUrl(const QString& text, QLatin1StringView scheme, int defaultPort = -1)
{
    const QUrl url(text.trimmed(), QUrl::StrictMode);
    if (url.scheme() != scheme || !url.isValid() || !url.userInfo().isEmpty()
        || (!url.path().isEmpty() && url.path() != "/"_L1) || url.hasQuery() || url.hasFragment())
        return {};
    return std::pair{url.host(), url.port(defaultPort)};
}

QString tcpUrlText(const QString& scheme, const QString& host, int port, int omittedPort = -1)
{
    const QString address = scheme + u"://"_s + (host.contains(u':') ? u'[' + host + u']' : host);
    return port == omittedPort ? address : address + u':' + QString::number(port);
}

bool validTcpTarget(const QString& host, int port)
{
    QUrl url;
    url.setHost(host, QUrl::StrictMode);
    return !url.host().isEmpty() && port > 0 && port <= 65535;
}

} // namespace

std::optional<TelnetTarget> TelnetTarget::parse(const QString& text)
{
    const auto parsed = parseTcpUrl(text, "telnet"_L1, usualPort);
    if (!parsed)
        return {};
    const TelnetTarget target{parsed->first, parsed->second};
    return target.valid() ? std::optional(target) : std::nullopt;
}

QString TelnetTarget::text() const
{
    return tcpUrlText(u"telnet"_s, host, port, usualPort);
}

bool TelnetTarget::valid() const
{
    return validTcpTarget(host, port);
}

std::optional<RawTarget> RawTarget::parse(const QString& text)
{
    const auto parsed = parseTcpUrl(text, "raw"_L1);
    if (!parsed)
        return {};
    const RawTarget target{parsed->first, parsed->second};
    return target.valid() ? std::optional(target) : std::nullopt;
}

QString RawTarget::text() const
{
    return tcpUrlText(u"raw"_s, host, port);
}

bool RawTarget::valid() const
{
    return validTcpTarget(host, port);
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
