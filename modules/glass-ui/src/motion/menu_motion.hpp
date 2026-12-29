// SPDX-License-Identifier: MIT
#pragma once

#include "opening_motion.hpp"
#include "spring.hpp"

#include <QRectF>

namespace glass_ui {

// How a menu of iOS comes out of a round glass button and goes back into it:
// as two drops of one glass whose outline is blurred. The menu grows from the
// middle of the button, while what is left of the button shrinks into it. The
// rows and the symbol of the button are bent at that outline as by the rim of
// a lens. Lengths are points of iOS.
//
// The course and its numbers follow UiUi, Copyright (c) 2025-2026 ktiays, MIT
// license (third_party/licenses/uiui.txt), and the layers of iOS 27.3 during
// such an animation.
class MenuMotion final : public OpeningMotion {
public:
    // Where the two are at rest, and the corners of the menu.
    void setPlaces(const QRectF& button, const QRectF& menu, double corner);
    // How much larger the button is when the menu opens, as while it is pressed.
    void setPressedScale(double scale) { pressedScale_ = scale; }
    // True when the popup hides and morphs back into a real glass control;
    // false when the origin stays visible, has no glass, or disappeared.
    void setReplacesButton(bool replaces);
    [[nodiscard]] bool replacesButton() const { return replacesButton_; }
    void setStill(bool still) override;
    void setOpen(bool open) override;
    void advance(double seconds) override;
    bool settled() const override { return settled_; }

    struct Drop {
        QRectF rect;
        double radius = 0;
        double scale = 1; // of what is on it
        double blur = 0;  // of what is on it, in its own points
        double shown = 0; // how opaque that is
        double glass = 0; // and the glass of its thickness, which both have
    };
    Drop menu() const;
    Drop button() const;

    // How far the outline of both together is blurred.
    double softness() const { return softness_.state.value; }

    // What the lens does with what is on them.
    struct Lens {
        double scale = 1; // about the middle of the menu
        double height = 0; // how far inwards the rim reaches
        double amount = 0; // by how much it bends at the edge, negative inwards
    };
    Lens lens() const { return {lensScale_.state.value, lensHeight_.state.value, lensAmount_.state.value}; }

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
        Moving x, y, width, height, scale, radius, kick;

        void to(const Shape& shape, const Spring& way);
        void jump(const Shape& shape);
        void advance(double seconds);
        bool settled(double lengthTolerance = 0.1, double scaleTolerance = 0.001) const;
        Drop drop() const;
    };

    Shape collapsedMenu() const;
    Shape openMenu() const;
    Shape restingButton() const;
    Shape swallowedButton() const;
    double kick() const;
    void rest(bool open);
    void finishImmediate();
    void aim();
    void begin();
    void move(double seconds);
    void takeSteps(double from, double to);
    bool isFinished() const;
    double contentBlur(double part, double scale) const;

    QRectF buttonPlace_;
    QRectF menuPlace_;
    double corner_ = 0;
    double pressedScale_ = 1;
    bool replacesButton_ = true;
    bool still_ = false;
    bool open_ = false;
    bool settled_ = true;
    bool fromRest_ = true; // or turned back on the way
    double time_ = 0; // since it was opened or closed
    Blob menu_;
    Blob button_;
    Moving menuShown_;
    // Both are drawn twice, as the button and over it as the menu.
    Moving menuLayer_;
    Moving menuStays_; // the menu fades away sooner than the button comes
    Moving presence_{{1, 0, 1}, {}}; // fades out completely when not returning to a glass button
    Moving softness_;
    Moving lensBlur_;
    Moving lensScale_{{1, 0, 1}, {}};
    Moving lensHeight_;
    Moving lensAmount_;
};

} // namespace glass_ui
