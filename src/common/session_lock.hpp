#pragma once

#include <functional>

namespace muxora {

// From now on, each time the user locks the screen. Once in a program.
bool callWhenLocked(std::function<void()> function);

} // namespace muxora
