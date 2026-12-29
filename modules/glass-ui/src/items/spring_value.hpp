// SPDX-License-Identifier: MIT
#pragma once

#include "../motion/spring.hpp"
#include "../motion/ticker.hpp"

#include <qqmlintegration.h>

namespace glass_ui {

// A number that follows `target` as a spring of macOS does, and keeps its
// speed when the target changes on the way.
class SpringValue : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(double target READ target WRITE setTarget NOTIFY targetChanged FINAL)
    Q_PROPERTY(double value READ value NOTIFY valueChanged FINAL)
    Q_PROPERTY(double response READ response WRITE setResponse NOTIFY springChanged FINAL)
    Q_PROPERTY(double damping READ damping WRITE setDamping NOTIFY springChanged FINAL)
    // Differences up to this do not show, so the movement may end there.
    Q_PROPERTY(double tolerance MEMBER tolerance_ FINAL)
    // While false, the value jumps to every new target.
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged FINAL)
    Q_PROPERTY(bool moving READ moving NOTIFY movingChanged FINAL)
public:
    explicit SpringValue(QObject* parent = nullptr);

    double target() const { return state_.target; }
    void setTarget(double target);
    double value() const { return state_.value; }
    double response() const { return spring_.response; }
    void setResponse(double response);
    double damping() const { return spring_.damping; }
    void setDamping(double damping);
    bool enabled() const { return enabled_; }
    void setEnabled(bool enabled);
    bool moving() const { return moving_; }

    // Goes to the value at once.
    Q_INVOKABLE void jump(double value);

signals:
    void targetChanged();
    void valueChanged();
    void springChanged();
    void enabledChanged();
    void movingChanged();

private:
    void setMoving(bool moving);

    Spring spring_;
    SpringState state_;
    double tolerance_ = 0.01;
    bool enabled_ = true;
    bool started_ = false; // the first target is where it begins
    bool moving_ = false;
    Ticker ticker_;
};

} // namespace glass_ui
