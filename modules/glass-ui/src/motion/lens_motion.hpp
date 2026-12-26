// SPDX-License-Identifier: MIT
#pragma once

#include "spring.hpp"

#include <QPointF>
#include <QSizeF>

namespace glass_ui {

// How the knob of a switch or a slider becomes a glass lens while it is held,
// and gives way as it slides: speeding up draws it out along its way and makes
// it thinner, slowing down does the opposite.
class LensMotion {
public:
    // Of the white knob and of the lens.
    void setSizes(const QSizeF& atRest, const QSizeF& held);
    // Without it the lens keeps its shape on the way.
    void setStretches(bool stretches) { stretches_ = stretches; }
    void hold();
    void release();

    // Where the middle of the knob is after these seconds.
    void advance(double seconds, const QPointF& position);
    // Nothing changes any more as long as the knob stays where it is.
    bool settled() const { return settled_; }

    // From the size at rest at 0 to that of the lens at 1; it swings past them.
    double growth() const { return growth_.value; }
    // How much of the white has turned into glass.
    double glass() const { return glass_.value; }
    // Around the middle of the knob.
    QPointF scale() const { return {scaleX_.value, scaleY_.value}; }
    QPointF translation() const { return {translationX_.value * scaleX_.value, translationY_.value * scaleY_.value}; }

private:
    void lower();
    void measure(double seconds, const QPointF& position);
    bool stretch(double seconds);

    struct Filtered {
        QPointF position;
        QPointF velocity;
        QPointF acceleration;
    };

    QSizeF atRest_;
    QSizeF held_;
    bool stretches_ = true;
    bool lifted_ = false;
    bool released_ = false; // but still up, for the least time a lens is seen
    double up_ = 0;         // seconds since it was lifted
    Filtered movement_;
    bool tracking_ = false;
    double unmeasured_ = 0; // seconds since the last measured position
    bool settled_ = true;
    SpringState growth_;
    SpringState glass_;
    SpringState scaleX_{1, 0, 1};
    SpringState scaleY_{1, 0, 1};
    SpringState translationX_;
    SpringState translationY_;
};

} // namespace glass_ui
