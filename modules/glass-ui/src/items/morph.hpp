// SPDX-License-Identifier: MIT
#pragma once

#include "../motion/opening_motion.hpp"
#include "../motion/ticker.hpp"

#include <QObject>
#include <QRectF>
#include <qqmlintegration.h>

namespace glass_ui {

// Runs an OpeningMotion for QML. That has its lengths in points of iOS.
class Morph : public QObject {
    Q_OBJECT
    QML_ANONYMOUS
    // How long a point of iOS is here.
    Q_PROPERTY(double unit MEMBER unit_ WRITE setUnit NOTIFY unitChanged FINAL)
    Q_PROPERTY(bool still MEMBER still_ WRITE setStill NOTIFY stillChanged FINAL)
    Q_PROPERTY(bool open READ open WRITE setOpen NOTIFY openChanged FINAL)
    Q_PROPERTY(bool moving READ moving NOTIFY movingChanged FINAL)
public:
    void setUnit(double unit);
    void setStill(bool still);
    bool open() const { return open_; }
    void setOpen(bool open);
    bool moving() const { return moving_; }

    // Skips the rest of the way, which nobody sees.
    Q_INVOKABLE void finish();

signals:
    void unitChanged();
    void stillChanged();
    void openChanged();
    void movingChanged();
    void moved();

protected:
    Morph(OpeningMotion& motion, QObject* parent);

    // Hands the places on to the motion.
    virtual void place() = 0;
    QRectF toPoints(const QRectF& rect) const { return {rect.topLeft() / unit_, rect.size() / unit_}; }
    QRectF fromPoints(const QRectF& rect) const { return {rect.topLeft() * unit_, rect.size() * unit_}; }
    double unit() const { return unit_; }

private:
    void advance(double seconds);
    void setMoving(bool moving);

    OpeningMotion& motion_;
    double unit_ = 1;
    bool still_ = false;
    bool open_ = false;
    bool moving_ = false;
    Ticker ticker_;
};

} // namespace glass_ui
