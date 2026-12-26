// SPDX-License-Identifier: MIT
#pragma once

#include "spring.hpp"

#include <QRectF>

namespace glass_ui {

// How a menu of iOS comes out of a round glass button and goes back into it:
// two drops of one glass, the menu growing from the button while what is left
// of the button shrinks into it. Lengths are in points. The course and its
// numbers are those of the morph of Glass HQ's liquid-glass, which follows iOS 27.
class MenuMotion {
public:
    // Where the two are at rest, and the corners of the menu.
    void setPlaces(const QRectF& button, const QRectF& menu, double corner);
    // Without movement, both only fade.
    void setStill(bool still) { still_ = still; }
    void setOpen(bool open);
    void advance(double seconds);
    bool settled() const { return settled_; }

    struct Drop {
        QRectF rect;
        double radius = 0;
        double scale = 1; // of what is on it
    };
    Drop menu() const { return menu_.drop(); }
    Drop button() const { return button_.drop(); }
    // How much of what is on them shows.
    double menuShown() const { return menuShown_.state.value; }
    double buttonShown() const { return buttonShown_.state.value; }
    // The rows come out of focus and a little larger.
    double blur() const;
    double zoom() const { return zoom_.state.value; }
    // How far the two reach for each other.
    double merge() const { return merge_.state.value; }

private:
    struct Moving {
        SpringState state;
        Spring spring;

        void to(double target, const Spring& way);
        void jump(double value) { state = {value, 0, value}; }
        bool settled(double tolerance) const { return state.settled(spring, tolerance); }
    };
    struct Shape {
        QPointF middle;
        QSizeF size;
        double scale = 1;
        double radius = 0;
    };
    struct Blob {
        Moving x, y, width, height, scale, radius, fall;

        void to(const Shape& shape, const Spring& way);
        void jump(const Shape& shape);
        void advance(double seconds);
        bool settled() const;
        Drop drop() const;
    };

    Shape collapsedMenu() const;
    Shape openMenu() const;
    Shape restingButton() const;
    Shape swallowedButton() const;
    double fall() const;
    void reach(double time);

    QRectF buttonPlace_;
    QRectF menuPlace_;
    double corner_ = 0;
    bool still_ = false;
    bool open_ = false;
    bool settled_ = true;
    double time_ = 0; // since it was opened or closed
    Blob menu_;
    Blob button_;
    Moving menuShown_;
    Moving buttonShown_{{1, 0, 1}, {}};
    Moving blur_;
    Moving zoom_{{1, 0, 1}, {}};
    Moving merge_;
};

} // namespace glass_ui
