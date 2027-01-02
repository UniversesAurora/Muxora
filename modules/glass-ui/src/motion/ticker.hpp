// SPDX-License-Identifier: MIT
#pragma once

#include <QAbstractAnimation>
#include <functional>

namespace glass_ui {

// Calls `advance` with the seconds that have passed for every frame Qt Quick
// draws, in step with its own animations. Costs nothing while stopped.
// Between frames as well: while only Timers wait, Qt brings all animations up to
// date as soon as a binding starts another one. So `advance` may come in the
// middle of whatever emits a signal to QML, and must not take away what that
// goes through.
class Ticker final : public QAbstractAnimation {
public:
    template <typename Advance>
    Ticker(QObject* parent, Advance advance)
        : QAbstractAnimation(parent)
        , advance_(std::move(advance))
    {
    }

    int duration() const override { return -1; }

protected:
    void updateCurrentTime(int time) override
    {
        const int passed = time - last_;
        last_ = time;
        if (passed > 0)
            advance_(passed / 1000.0);
    }
    void updateState(State, State) override { last_ = 0; }

private:
    std::function<void(double)> advance_;
    int last_ = 0;
};

} // namespace glass_ui
