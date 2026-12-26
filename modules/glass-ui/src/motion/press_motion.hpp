// SPDX-License-Identifier: MIT
#pragma once

#include "spring.hpp"

#include <QPointF>
#include <QSizeF>
#include <array>

namespace glass_ui {

// How a piece of glass gives way under the pointer, as on iPadOS: a button
// grows and swings, any is drawn a little towards a pointer that pulls away,
// and a light spreads under the pointer.
//
// How a menu is pulled follows UiUi, Copyright (c) 2025-2026 ktiays, MIT
// license (third_party/licenses/uiui.txt), checked against the layers of
// iPadOS 27.3.
class PressMotion {
public:
    enum class Kind {
        Button,
        Menu, // does not grow, and swings along when the pointer goes up or down quickly
    };

    struct Light {
        QPointF position;   // in the glass
        double size = 0;    // of the glare
        double wide = 0;    // opacity of the light over all of the glass
        double narrow = 0;  // opacity of the glare
        double spread = 1;  // scale of the glare
    };

    void setKind(Kind kind) { kind_ = kind; }
    void setSize(const QSizeF& size);
    void press(const QPointF& position);
    void move(const QPointF& position);
    void release();
    // Ends every movement at once.
    void finish();

    void advance(double seconds);
    bool moving() const { return moving_; }

    // Around the middle of the glass.
    QPointF scale() const { return {scaleX_.value, scaleY_.value}; }
    QPointF translation() const { return {translationX_.value * scaleX_.value, translationY_.value * scaleY_.value}; }
    Light light() const;

private:
    void aim();
    void swing(double seconds);
    bool settled() const;

    Kind kind_ = Kind::Button;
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
    SpringState swing_; // goes up and down after the pointer in a menu
};

} // namespace glass_ui
