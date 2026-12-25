#include "session_target.hpp"

#include "ssh/ssh_proxy.hpp"

#include <QJsonArray>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora::session_target {
namespace {

// Of those that are not for SSH.
constexpr auto kindKey = "kind"_L1;
const auto telnetKind = u"telnet"_s;
const auto rawKind = u"raw"_s;
const auto serialKind = u"serial"_s;

bool valid(const SshTarget& target)
{
    const auto parsed = SshTarget::parse(SshTarget{.host = target.host, .user = target.user}.text());
    return parsed && parsed->host == target.host && parsed->user == target.user && target.port >= 0 && target.port <= 65535
        && (target.proxy.isEmpty() || SshProxy::parse(target.proxy))
        && std::ranges::all_of(target.jumps.value_or(QStringList()),
                               [](const QString& jump) { return SshTarget::parse(jump).has_value(); });
}
bool valid(const TelnetTarget& target) { return target.valid(); }
bool valid(const RawTarget& target) { return target.valid(); }
bool valid(const SerialTarget& target) { return target.valid(); }

QJsonObject toJson(const SshTarget& target)
{
    QJsonObject object{{"host"_L1, target.host}};
    if (!target.user.isEmpty())
        object["user"_L1] = target.user;
    if (target.port)
        object["port"_L1] = target.port;
    if (target.jumps)
        object["jumps"_L1] = QJsonArray::fromStringList(*target.jumps);
    if (!target.proxy.isEmpty())
        object["proxy"_L1] = target.proxy;
    return object;
}

QJsonObject toJson(const TelnetTarget& target)
{
    return {{kindKey, telnetKind}, {"host"_L1, target.host}, {"port"_L1, target.port}};
}

QJsonObject toJson(const RawTarget& target)
{
    return {{kindKey, rawKind}, {"host"_L1, target.host}, {"port"_L1, target.port}};
}

QJsonObject toJson(const SerialTarget& target)
{
    return {{kindKey, serialKind},
            {"port"_L1, target.port},
            {"baudRate"_L1, target.baudRate},
            {"dataBits"_L1, target.dataBits},
            {"parity"_L1, SerialTarget::parities()[int(target.parity)]},
            {"stopBits"_L1, SerialTarget::stopBitCounts()[int(target.stopBits)]},
            {"flowControl"_L1, SerialTarget::flowControls()[int(target.flowControl)]}};
}

// What is not there is as usual, what is something else is not valid.
int number(const QJsonValue& value, int usual) { return value.toInt(value.isUndefined() ? usual : -1); }

std::optional<SessionTarget> read(const QJsonValue& value)
{
    const QString kind = value[kindKey].toString();
    if (kind == telnetKind)
        return TelnetTarget{.host = value["host"_L1].toString(), .port = number(value["port"_L1], TelnetTarget::usualPort)};
    if (kind == rawKind)
        return RawTarget{.host = value["host"_L1].toString(), .port = number(value["port"_L1], 0)};
    if (kind == serialKind) {
        SerialTarget target{.port = value["port"_L1].toString()};
        target.baudRate = number(value["baudRate"_L1], target.baudRate);
        target.dataBits = number(value["dataBits"_L1], target.dataBits);
        const auto choice = [&](QLatin1StringView key, const QStringList& names) {
            return value[key].isUndefined() ? 0 : names.indexOf(value[key].toString());
        };
        const auto parity = choice("parity"_L1, SerialTarget::parities());
        const auto stopBits = choice("stopBits"_L1, SerialTarget::stopBitCounts());
        const auto flowControl = choice("flowControl"_L1, SerialTarget::flowControls());
        if (parity < 0 || stopBits < 0 || flowControl < 0)
            return {};
        target.parity = SerialTarget::Parity(parity);
        target.stopBits = SerialTarget::StopBits(stopBits);
        target.flowControl = SerialTarget::FlowControl(flowControl);
        return target;
    }
    if (!value[kindKey].isUndefined())
        return {};
    SshTarget target{.host = value["host"_L1].toString(),
                     .user = value["user"_L1].toString(),
                     .port = number(value["port"_L1], 0),
                     .proxy = value["proxy"_L1].toString()};
    if (const QJsonValue jumps = value["jumps"_L1]; !jumps.isUndefined())
        target.jumps = jumps.toVariant().toStringList();
    return target;
}

} // namespace

QString text(const SessionTarget& target)
{
    return std::visit([](const auto& kind) { return kind.text(); }, target);
}

std::optional<SessionTarget> parse(const QString& text)
{
    if (auto target = TelnetTarget::parse(text))
        return target;
    if (auto target = RawTarget::parse(text))
        return target;
    if (auto target = SerialTarget::parse(text))
        return target;
    return SshTarget::parse(text);
}

bool valid(const SessionTarget& target)
{
    return std::visit([](const auto& kind) { return valid(kind); }, target);
}

QJsonObject toJson(const SessionTarget& target)
{
    return std::visit([](const auto& kind) { return toJson(kind); }, target);
}

std::optional<SessionTarget> fromJson(const QJsonValue& value)
{
    auto target = read(value);
    return target && valid(*target) ? target : std::nullopt;
}

} // namespace muxora::session_target
