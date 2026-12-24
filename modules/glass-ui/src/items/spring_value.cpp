// SPDX-License-Identifier: MIT
#include "spring_value.hpp"

namespace glass_ui {

SpringValue::SpringValue(QObject* parent)
    : QObject(parent)
    , ticker_(this, [this](double seconds) {
        state_.advance(spring_, seconds);
        if (state_.settled(spring_, tolerance_)) {
            state_.finish();
            ticker_.stop();
        }
        emit valueChanged();
    })
{
}

void SpringValue::setTarget(double target)
{
    if (!started_ || !enabled_) {
        jump(target);
        return;
    }
    if (target == state_.target)
        return;
    state_.target = target;
    ticker_.start();
    emit targetChanged();
}

void SpringValue::setResponse(double response)
{
    if (response == spring_.response)
        return;
    spring_.response = response;
    emit springChanged();
}

void SpringValue::setDamping(double damping)
{
    if (damping == spring_.damping)
        return;
    spring_.damping = damping;
    emit springChanged();
}

void SpringValue::jump(double value)
{
    started_ = true;
    ticker_.stop();
    state_ = {value, 0, value};
    emit targetChanged();
    emit valueChanged();
}

} // namespace glass_ui
