#pragma once

#include "devices/device_targets.hpp"
#include "ssh/ssh_target.hpp"

#include <QJsonObject>
#include <variant>

namespace muxora {

// What a session connects to.
using SessionTarget = std::variant<SshTarget, TelnetTarget, RawTarget, SerialTarget>;

namespace session_target {

// What one types to connect to it, though it may leave out some of it.
[[nodiscard]] QString text(const SessionTarget& target);
// From "telnet://…", "raw://…", "serial://…" or an address for SSH.
[[nodiscard]] std::optional<SessionTarget> parse(const QString& text);
// The rules for what the user types to connect also keep passwords out.
[[nodiscard]] bool valid(const SessionTarget& target);
// How the file of a session has it, beside other values.
[[nodiscard]] QJsonObject toJson(const SessionTarget& target);
// Empty when it is not valid.
[[nodiscard]] std::optional<SessionTarget> fromJson(const QJsonValue& value);

} // namespace session_target
} // namespace muxora
