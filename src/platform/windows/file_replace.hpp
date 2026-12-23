#pragma once

#include <QString>
#include <optional>

namespace muxora::windows {

QString finalPath(int descriptor);
enum class Replaced { Yes, No, Changed };

// Puts `bytes` in the place of `expected`, or makes the file when that is
// missing. A file that holds something else by now stays as it is: Changed.
Replaced replaceFile(const QString& path, const QByteArray& bytes, const std::optional<QByteArray>& expected);

} // namespace muxora::windows
