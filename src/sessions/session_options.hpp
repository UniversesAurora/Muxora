#pragma once

#include "app_session_store.hpp"

namespace muxora {

class SshConfig;
namespace ssh {
struct Documents;
}

// The OpenSSH directives that a session keeps besides its address: an array
// for each keyword, with the values as they are written in a configuration.
namespace session_options {

// Those that a session can have.
[[nodiscard]] const QStringList& keywords();
// A value as it has to be written to be read as one word.
[[nodiscard]] QString quoted(const QString& word);

// Whether ssh takes such a value. With one that it does not it refuses the
// whole configuration, for all hosts.
[[nodiscard]] bool isValid(const QString& keyword, const QString& value);
// Whether a yes/no/true/false SSH option value (handling quotes and case) is enabled;
// empty when missing or not a recognized boolean flag.
[[nodiscard]] std::optional<bool> parseFlag(const QString& value);
// Whether ForwardX11 is enabled for `host` in `docs`, or in `session` (falling back to `docs`).
[[nodiscard]] bool inheritedX11(const ssh::Documents& docs, const QString& host);
[[nodiscard]] bool effectiveX11(const AppSessionStore::Session& session, const ssh::Documents& docs);
void applyX11(QJsonObject& options, const QJsonObject& before, bool wanted, bool effectiveBefore,
              const ssh::Documents& docs, const QString& host);

// As in a configuration, one line each.
[[nodiscard]] QStringList lines(const QJsonObject& options);
// Of what the user wrote so; nothing with an error when a session cannot have it.
[[nodiscard]] std::optional<QJsonObject> read(const QString& text, QString* error);

// What connects like the configuration does now, on its own from then on.
[[nodiscard]] AppSessionStore::Session copyOf(const SshConfig& config);

} // namespace session_options
} // namespace muxora
