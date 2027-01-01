#pragma once

#include <QKeySequence>

namespace window_system {

// Reads keys as people and configuration files write them: "ctrl+shift+p",
// "cmd+k", "pageup", and several after each other with blanks between them.
// Empty when it makes no sense.
[[nodiscard]] QKeySequence parseKeySequence(QString input);

} // namespace window_system
