// SPDX-License-Identifier: MIT
#pragma once

#include "spring.hpp"

#include <QPointF>
#include <QSizeF>
#include <array>

namespace glass_ui {

// How a piece of glass gives way under the pointer, with the numbers of the
// macOS pointer: it grows by a few pixels and swings, is drawn a little
// towards a pointer that pulls away, and a light spreads under the pointer.
class PressMotion {
public:
    struct Light {
        QPointF position;   // in the glass
        double size = 0;    // the side of the square that brightens evenly
        double wide = 0;    // opacity of that square
        double narrow = 0;  // opacity of the glare in its middle
        double spread = 1;  // scale of both
    };

    void setSize(const QSizeF& size) { size_ = size; }
    void press(const QPointF& position);
    void move(const QPointF& position);
    void release();
    // Ends every movement at once.
    void finish();

    void advance(double seconds);
    bool active() const { return pressed_ || moving_; }
    bool moving() const { return moving_; }

    // Around the middle of the glass.
    QPointF scale() const { return {scaleX_.value, scaleY_.value}; }
    QPointF translation() const { return {translationX_.value, translationY_.value}; }
    Light light() const;

private:
    void aim();
    bool settled() const;

    QSizeF size_;
    QPointF start_;
    QPointF position_;
    bool pressed_ = false;
    bool moving_ = false;
    Spring spring_;
    Spring spreadSpring_;
    SpringState scaleX_{1, 0, 1};
    SpringState scaleY_{1, 0, 1};
    SpringState translationX_;
    SpringState translationY_;
    SpringState lightX_;
    SpringState lightY_;
    SpringState wide_;
    SpringState narrow_;
    SpringState spread_{1, 0, 1};
};

} // namespace glass_ui
