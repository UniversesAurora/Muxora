#pragma once

#include <QString>

namespace muxora::windows {

QString finalPath(int descriptor);
enum class Replaced { Yes, No, Changed };

// Puts `bytes` in the place of `expected`. A file that holds something else by
// now stays as it is: Changed.
Replaced replaceFile(const QString& path, const QByteArray& bytes, const QByteArray& expected);

} // namespace muxora::windows
