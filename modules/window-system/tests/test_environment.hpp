// SPDX-License-Identifier: MIT
#pragma once

#include <QtClassHelperMacros>

// Whether the system wants animations, for tests of an animation. Every test
// program starts without them.
void setSystemAnimations(bool enabled);

// For one test function.
struct SystemAnimations {
    SystemAnimations() { setSystemAnimations(true); }
    ~SystemAnimations() { setSystemAnimations(false); }
    Q_DISABLE_COPY_MOVE(SystemAnimations)
};
