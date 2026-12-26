// SPDX-License-Identifier: MIT
#pragma once

#include <QEasingCurve>

namespace glass_ui {

// How far a wheel scrolls, over time: the "impulse" of Edge, as Chromium had it
// in cc/animation/scroll_offset_animation_curve.cc. Every turn adds to where it
// ends and goes on at the speed it has, so a wheel that spins freely is never
// held back.
class ScrollMotion final {
public:
    bool running() const { return running_; }
    double target() const { return to_; }
    // From where the view is now, never out of the range, and with a grid to a
    // multiple of it.
    void scrollBy(double distance, double from, double least, double most, double grid = 0);
    void stop() { running_ = false; }
    // Returns where the view is then.
    double advance(double seconds);

private:
    double speed() const;

    QEasingCurve curve_;
    double from_ = 0;
    double to_ = 0;
    double seconds_ = 0;
    double duration_ = 0;
    bool running_ = false;
};

} // namespace glass_ui
