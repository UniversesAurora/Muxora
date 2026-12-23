#pragma once

#include <QString>

namespace muxora::windows {

QString finalPath(int descriptor);
bool replaceFile(const QString& path, const QByteArray& bytes, bool exists);

} // namespace muxora::windows
