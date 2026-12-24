// SPDX-License-Identifier: MIT
#pragma once

#include "spring.hpp"

#include <QPointF>
#include <QSizeF>

namespace glass_ui {

// How a glass knob gives way as it slides: speeding up draws it out along its
// way and makes it thinner, slowing down does the opposite.
class SlideMotion {
public:
    void setSize(const QSizeF& size) { size_ = size; }
    // Where the middle of the knob is after these seconds, and whether it is
    // still held.
    void advance(double seconds, const QPointF& position, bool held);
    // Nothing changes any more as long as the knob stays where it is.
    bool settled() const { return settled_; }

    // Around the middle of the knob.
    QPointF scale() const { return {scaleX_.value, scaleY_.value}; }
    QPointF translation() const { return {translationX_.value, translationY_.value}; }

private:
    void rest(const QPointF& position);

    struct Filtered {
        QPointF position;
        QPointF velocity;
        QPointF acceleration;
    };

    QSizeF size_;
    Filtered movement_;
    bool tracking_ = false;
    bool settled_ = true;
    SpringState scaleX_{1, 0, 1};
    SpringState scaleY_{1, 0, 1};
    SpringState translationX_;
    SpringState translationY_;
};

} // namespace glass_ui
