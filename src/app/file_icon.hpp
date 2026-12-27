#pragma once

#include <QImage>
#include <QString>

namespace muxora {

// The system's icon for a file with this extension (without the dot; empty for
// the unknown-file icon) at the requested physical pixel size. Safe to call on
// a worker thread.
[[nodiscard]] QImage fileIconForExtension(const QString& extension, int pixels);

// The system's icon for a real local file at the requested physical pixel size
// (for types that embed or dynamically provide their own icon). Falls back to
// the extension icon when the file cannot be inspected. Safe on a worker thread.
[[nodiscard]] QImage fileIconForLocalFile(const QString& localPath, int pixels);

} // namespace muxora
