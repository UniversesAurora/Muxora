// SPDX-License-Identifier: MIT
#pragma once

#include "../motion/menu_motion.hpp"
#include "morph.hpp"

namespace glass_ui {

// The shapes of a menu that comes out of a round button; see MenuMotion.
class MenuMorph : public Morph {
    Q_OBJECT
    QML_ELEMENT
    // Where both are at rest.
    Q_PROPERTY(QRectF buttonPlace MEMBER buttonPlace_ WRITE setButtonPlace NOTIFY placesChanged FINAL)
    Q_PROPERTY(QRectF menuPlace MEMBER menuPlace_ WRITE setMenuPlace NOTIFY placesChanged FINAL)
    Q_PROPERTY(double corner MEMBER corner_ WRITE setCorner NOTIFY placesChanged FINAL)
    // How much larger the button is when the menu opens.
    Q_PROPERTY(double pressedScale MEMBER pressedScale_ WRITE setPressedScale NOTIFY pressedScaleChanged FINAL)
    // True when replacing a hidden glass control; false to fade out completely on close.
    Q_PROPERTY(bool replacesButton MEMBER replacesButton_ WRITE setReplacesButton NOTIFY replacesButtonChanged FINAL)
    // Where they are now.
    Q_PROPERTY(QRectF menuRect READ menuRect NOTIFY moved FINAL)
    Q_PROPERTY(double menuRadius READ menuRadius NOTIFY moved FINAL)
    Q_PROPERTY(double menuScale READ menuScale NOTIFY moved FINAL)
    Q_PROPERTY(double menuShown READ menuShown NOTIFY moved FINAL)
    Q_PROPERTY(QRectF buttonRect READ buttonRect NOTIFY moved FINAL)
    Q_PROPERTY(double buttonRadius READ buttonRadius NOTIFY moved FINAL)
    Q_PROPERTY(double buttonScale READ buttonScale NOTIFY moved FINAL)
    Q_PROPERTY(double buttonShown READ buttonShown NOTIFY moved FINAL)
    // How opaque the glass of either is, which has the outline of both.
    Q_PROPERTY(double menuGlass READ menuGlass NOTIFY moved FINAL)
    Q_PROPERTY(double buttonGlass READ buttonGlass NOTIFY moved FINAL)
    // For drops.frag.
    Q_PROPERTY(double menuBlur READ menuBlur NOTIFY moved FINAL)
    Q_PROPERTY(double buttonBlur READ buttonBlur NOTIFY moved FINAL)
    Q_PROPERTY(double softness READ softness NOTIFY moved FINAL)
    Q_PROPERTY(double lensScale READ lensScale NOTIFY moved FINAL)
    Q_PROPERTY(double lensHeight READ lensHeight NOTIFY moved FINAL)
    Q_PROPERTY(double lensAmount READ lensAmount NOTIFY moved FINAL)
public:
    explicit MenuMorph(QObject* parent = nullptr);

    void setButtonPlace(const QRectF& place);
    void setMenuPlace(const QRectF& place);
    void setCorner(double corner);
    void setPressedScale(double scale);
    void setReplacesButton(bool replaces);

    QRectF menuRect() const { return fromPoints(motion_.menu().rect); }
    double menuRadius() const { return motion_.menu().radius * unit(); }
    double menuScale() const { return motion_.menu().scale; }
    double menuShown() const { return motion_.menu().shown; }
    QRectF buttonRect() const { return fromPoints(motion_.button().rect); }
    double buttonRadius() const { return motion_.button().radius * unit(); }
    double buttonScale() const { return motion_.button().scale; }
    double buttonShown() const { return motion_.button().shown; }
    double menuGlass() const { return motion_.menu().glass; }
    double buttonGlass() const { return motion_.button().glass; }
    double menuBlur() const { return motion_.menu().blur * unit(); }
    double buttonBlur() const { return motion_.button().blur * unit(); }
    double softness() const { return motion_.softness() * unit(); }
    double lensScale() const { return motion_.lens().scale; }
    double lensHeight() const { return motion_.lens().height * unit(); }
    double lensAmount() const { return motion_.lens().amount * unit(); }

signals:
    void placesChanged();
    void pressedScaleChanged();
    void replacesButtonChanged();

private:
    void place() override;

    QRectF buttonPlace_;
    QRectF menuPlace_;
    double corner_ = 0;
    double pressedScale_ = 1;
    bool replacesButton_ = true;
    MenuMotion motion_;
};

} // namespace glass_ui
