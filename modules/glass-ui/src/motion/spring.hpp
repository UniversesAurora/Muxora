// SPDX-License-Identifier: MIT
#pragma once

namespace glass_ui {

// A spring as macOS describes it: `response` is the time of one swing without
// damping in seconds, `damping` is 1 when it just does not overshoot.
struct Spring {
    double response = 0.5;
    double damping = 1;

    bool operator==(const Spring&) const = default;
};

// A value on its way to a target. The way does not depend on how often it is
// advanced, and a new target keeps the speed.
struct SpringState {
    double value = 0;
    double velocity = 0; // per second
    double target = 0;

    void advance(const Spring& spring, double seconds);
    // Changes the target. With an `impulse` the spring takes over some of the
    // speed that the change stands for, as those of the system may.
    void aim(double newTarget, const Spring& spring, double impulse = 0);
    // Whether the rest of the way, forth and back, stays within `tolerance`.
    bool settled(const Spring& spring, double tolerance) const;
    void finish();
};

} // namespace glass_ui
