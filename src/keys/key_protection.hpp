#pragma once

#include <QByteArray>
#include <QString>

namespace muxora {

// Encrypts for the account of the user: other programs of the same user can
// read it, other users and other computers cannot. Empty when that failed.
[[nodiscard]] QByteArray protectForUser(const QByteArray& bytes, QString* error);
[[nodiscard]] QByteArray unprotectForUser(const QByteArray& bytes, QString* error);

// Makes an empty file that only the user can read, which ssh demands of
// private keys. Fails when there is one already.
[[nodiscard]] bool createPrivateFile(const QString& path, QString* error);

} // namespace muxora
