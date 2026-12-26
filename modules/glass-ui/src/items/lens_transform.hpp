// SPDX-License-Identifier: MIT
#pragma once

#include "../motion/lens_motion.hpp"
#include "../motion/ticker.hpp"

#include <QQuickItem>

namespace glass_ui {

// Turns the knob it is a `transform` of into a lens while it is held, and
// deforms it as it slides. The knob takes its size from `growth` itself.
class LensTransform : public QQuickTransform {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool held READ held WRITE setHeld NOTIFY heldChanged FINAL)
    // The middle of the knob in the control.
    Q_PROPERTY(QPointF position READ position WRITE setPosition NOTIFY positionChanged FINAL)
    Q_PROPERTY(QSizeF restSize READ restSize WRITE setRestSize NOTIFY sizesChanged FINAL)
    Q_PROPERTY(QSizeF heldSize READ heldSize WRITE setHeldSize NOTIFY sizesChanged FINAL)
    // Whether it gives way as it slides.
    Q_PROPERTY(bool stretches READ stretches WRITE setStretches NOTIFY stretchesChanged FINAL)
    // From `restSize` at 0 to `heldSize` at 1; it swings past them.
    Q_PROPERTY(double growth READ growth NOTIFY moved FINAL)
    // From the white knob at 0 to the glass at 1; it swings past them too.
    Q_PROPERTY(double glass READ glass NOTIFY moved FINAL)
public:
    explicit LensTransform(QObject* parent = nullptr);

    bool held() const { return held_; }
    void setHeld(bool held);
    QPointF position() const { return position_; }
    void setPosition(const QPointF& position);
    QSizeF restSize() const { return restSize_; }
    void setRestSize(const QSizeF& size);
    QSizeF heldSize() const { return heldSize_; }
    void setHeldSize(const QSizeF& size);
    bool stretches() const { return stretches_; }
    void setStretches(bool stretches);
    double growth() const { return motion_.growth(); }
    double glass() const { return motion_.glass(); }

    void applyTo(QMatrix4x4* matrix) const override;

signals:
    void heldChanged();
    void positionChanged();
    void sizesChanged();
    void stretchesChanged();
    void moved();

private:
    QSizeF size() const { return restSize_ + (heldSize_ - restSize_) * motion_.growth(); }

    bool held_ = false;
    bool stretches_ = true;
    QPointF position_;
    QSizeF restSize_;
    QSizeF heldSize_;
    LensMotion motion_;
    Ticker ticker_;
};

} // namespace glass_ui
