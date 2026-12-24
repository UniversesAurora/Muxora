#pragma once

#include <QString>

namespace muxora {

// The lines that differ between two texts, with three around them for the
// reader, as `diff -u` shows them. Compares each line with each other one, so
// it is for texts that people write.
[[nodiscard]] QString lineDiff(const QString& before, const QString& after);

} // namespace muxora
