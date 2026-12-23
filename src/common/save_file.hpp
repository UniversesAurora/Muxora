#pragma once

#include <QByteArray>
#include <QString>

namespace muxora {

// Replaces a file as a whole, so that it is never there by half, and makes its
// directory. Returns why that failed, empty when it did not.
[[nodiscard]] QString saveFile(const QString& path, const QByteArray& bytes);

} // namespace muxora
