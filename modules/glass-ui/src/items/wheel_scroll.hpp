// SPDX-License-Identifier: MIT
#pragma once

#include "glass_ui/wheel_motion.hpp"

#include <QPointer>
#include <QQuickItem>
#include <qqmlintegration.h>

class QQuickFlickable;
class QWheelEvent;

namespace glass_ui {

// Lets the wheel scroll a Flickable one way. That itself takes a wheel for the
// flick of a finger, whose speed has a limit.
class WheelScroll : public QObject {
    Q_OBJECT
    QML_ELEMENT
    // Anything but a Flickable is left alone.
    Q_PROPERTY(QQuickItem* view READ view WRITE setView NOTIFY viewChanged FINAL)
    Q_PROPERTY(Qt::Orientation orientation MEMBER orientation_ FINAL)
    // Maps vertical wheel turns onto a horizontal-only view when there is no horizontal turn.
    Q_PROPERTY(bool takesVertical MEMBER takesVertical_ FINAL)
    Q_PROPERTY(bool still WRITE setStill FINAL) // jumps instead of moving
public:
    explicit WheelScroll(QObject* parent = nullptr);

    QQuickItem* view() const;
    void setView(QQuickItem* view);
    void setStill(bool still) { motion_.setStill(still); }
    Q_INVOKABLE void step(int pages);

signals:
    void viewChanged();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Range {
        double least;
        double most;
    };
    Range range() const;
    double at() const;
    void moveTo(double place);
    bool turn(const QWheelEvent& event);

    QPointer<QQuickFlickable> view_;
    Qt::Orientation orientation_ = Qt::Vertical;
    bool takesVertical_ = false;
    WheelMotion motion_;
    double left_ = 0; // where the last frame left the view
};

} // namespace glass_ui
