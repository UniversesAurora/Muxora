// SPDX-License-Identifier: MIT
#include "glass_ui/wheel_motion.hpp"

#include "scroll_motion.hpp"
#include "ticker.hpp"

namespace glass_ui {

struct WheelMotion::Private {
    ScrollMotion motion;
    bool still = false;
    Ticker ticker;
};

WheelMotion::WheelMotion(QObject* parent)
    : QObject(parent)
    , d_(new Private{{}, false, {nullptr, [this](double seconds) {
        const double to = d_->motion.advance(seconds);
        if (!d_->motion.running())
            d_->ticker.stop();
        emit moved(to);
    }}})
{
}

WheelMotion::~WheelMotion() = default;

bool WheelMotion::running() const { return d_->motion.running(); }

void WheelMotion::setStill(bool still) { d_->still = still; }

bool WheelMotion::turn(double distance, double from, double least, double most, double grid)
{
    d_->motion.scrollBy(distance, from, least, most, grid);
    if (!running())
        return false;
    if (!d_->still) {
        d_->ticker.start();
        return true;
    }
    const double to = d_->motion.target();
    stop();
    emit moved(to);
    return true;
}

void WheelMotion::stop()
{
    d_->motion.stop();
    d_->ticker.stop();
}

} // namespace glass_ui
