// SPDX-License-Identifier: MIT
#pragma once

#include "spring.hpp"

#include <QRectF>

namespace glass_ui {

// All that belongs to a bar of tabs moves by this one spring, that of Safari
// in iPadOS 27: what starts together then stays together the whole way, and a
// new target in between adds to the way that is left.
inline constexpr Spring kTabSpring{0.344, 1};

struct RectMotion {
    SpringState x, y, width, height;

    QRectF now() const { return {x.value, y.value, width.value, height.value}; }
    QRectF end() const { return {x.target, y.target, width.target, height.target}; }
    void jump(const QRectF& rect);
    void aim(const QRectF& rect);
    // Goes on to another place, as far from it as from the one before.
    void shift(const QRectF& rect);
    void advance(double seconds);
    bool settled(double tolerance) const;
    void finish() { jump(end()); }
};

// How one tab gets to its places, or what tabs lie in.
class TabMotion {
public:
    // Appears at a place: at once, or fading in there.
    void appear(const QRectF& rect, bool fades);
    void aim(const QRectF& rect) { hopping_ ? later(rect) : rect_.aim(rect); }
    void shift(const QRectF& rect) { hopping_ ? later(rect) : rect_.shift(rect); }
    // To another line: fades out where it is and in at the new place, instead
    // of crossing the others. Only down or up it goes all the way, with the
    // lines.
    void hop(const QRectF& rect);
    void leave() { shown_.target = 0; }
    // Gone at once.
    void vanish() { shown_ = {0, 0, 0}; }

    QRectF rect() const { return rect_.now(); }
    QRectF end() const;
    double opacity() const;
    bool appearing() const { return shown_.target > 0 && shown_.value < 1; }
    bool leaves() const { return shown_.target == 0; }
    bool gone() const { return leaves() && shown_.value == 0; }

    RectMotion& way() { return rect_; }
    void advance(double seconds);
    bool settled() const;
    void finish();

private:
    void later(const QRectF& rect);

    RectMotion rect_;
    SpringState shown_{1, 0, 1};
    bool hopping_ = false; // still at the old place
    SpringState hop_{1, 0, 1};
    double nextX_ = 0;
    double nextWidth_ = 0;
};

} // namespace glass_ui
