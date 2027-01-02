// SPDX-License-Identifier: MIT
#pragma once

#include <QtTypes>

namespace glass_ui {

// While the screen is off Qt on Windows draws no frames by itself, as it waits
// for the screen before each. Animations have to go on without them: a program
// that works meanwhile would find menus half open.
#ifdef Q_OS_WIN
void keepAnimationsGoingWithoutDisplay();
#else
inline void keepAnimationsGoingWithoutDisplay() {}
#endif

} // namespace glass_ui
