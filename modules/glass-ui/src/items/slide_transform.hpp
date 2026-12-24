// SPDX-License-Identifier: MIT
#pragma once

#include "../motion/slide_motion.hpp"
#include "../motion/ticker.hpp"

#include <QQuickItem>

namespace glass_ui {

// Deforms the glass knob it is a `transform` of while the knob is held and
// slides. `position` is the middle of the knob in the control.
class SlideTransform : public QQuickTransform {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool held READ held WRITE setHeld NOTIFY heldChanged FINAL)
    Q_PROPERTY(QPointF position READ position WRITE setPosition NOTIFY positionChanged FINAL)
    Q_PROPERTY(QSizeF size READ size WRITE setSize NOTIFY sizeChanged FINAL)
public:
    explicit SlideTransform(QObject* parent = nullptr);

    bool held() const { return held_; }
    void setHeld(bool held);
    QPointF position() const { return position_; }
    void setPosition(const QPointF& position);
    QSizeF size() const { return size_; }
    void setSize(const QSizeF& size);

    void applyTo(QMatrix4x4* matrix) const override;

signals:
    void heldChanged();
    void positionChanged();
    void sizeChanged();

private:
    bool held_ = false;
    QPointF position_;
    QSizeF size_;
    SlideMotion motion_;
    Ticker ticker_;
};

} // namespace glass_ui
