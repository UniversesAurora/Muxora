// SPDX-License-Identifier: MIT
#pragma once

#include "../motion/menu_motion.hpp"
#include "../motion/ticker.hpp"

#include <QObject>
#include <qqmlintegration.h>

namespace glass_ui {

// The shapes of a menu that comes out of a round button; see MenuMotion.
class MenuMorph : public QObject {
    Q_OBJECT
    QML_ELEMENT
    // Where both are at rest.
    Q_PROPERTY(QRectF buttonPlace MEMBER buttonPlace_ WRITE setButtonPlace NOTIFY placesChanged FINAL)
    Q_PROPERTY(QRectF menuPlace MEMBER menuPlace_ WRITE setMenuPlace NOTIFY placesChanged FINAL)
    Q_PROPERTY(double corner MEMBER corner_ WRITE setCorner NOTIFY placesChanged FINAL)
    // How long a point of iOS is here.
    Q_PROPERTY(double unit MEMBER unit_ WRITE setUnit NOTIFY placesChanged FINAL)
    // How much larger the button is when the menu opens.
    Q_PROPERTY(double pressedScale MEMBER pressedScale_ WRITE setPressedScale NOTIFY pressedScaleChanged FINAL)
    Q_PROPERTY(bool still MEMBER still_ WRITE setStill NOTIFY stillChanged FINAL)
    Q_PROPERTY(bool open READ open WRITE setOpen NOTIFY openChanged FINAL)
    Q_PROPERTY(bool moving READ moving NOTIFY movingChanged FINAL)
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
    void setUnit(double unit);
    void setPressedScale(double scale);
    void setStill(bool still);
    bool open() const { return open_; }
    void setOpen(bool open);
    bool moving() const { return moving_; }

    QRectF menuRect() const { return shown(motion_.menu().rect); }
    double menuRadius() const { return motion_.menu().radius * unit_; }
    double menuScale() const { return motion_.menu().scale; }
    double menuShown() const { return motion_.menu().shown; }
    QRectF buttonRect() const { return shown(motion_.button().rect); }
    double buttonRadius() const { return motion_.button().radius * unit_; }
    double buttonScale() const { return motion_.button().scale; }
    double buttonShown() const { return motion_.button().shown; }
    double menuGlass() const { return motion_.menu().glass; }
    double buttonGlass() const { return motion_.button().glass; }
    double menuBlur() const { return motion_.menu().blur * unit_; }
    double buttonBlur() const { return motion_.button().blur * unit_; }
    double softness() const { return motion_.softness() * unit_; }
    double lensScale() const { return motion_.lens().scale; }
    double lensHeight() const { return motion_.lens().height * unit_; }
    double lensAmount() const { return motion_.lens().amount * unit_; }

signals:
    void placesChanged();
    void pressedScaleChanged();
    void stillChanged();
    void openChanged();
    void movingChanged();
    void moved();

private:
    QRectF shown(const QRectF& rect) const { return {rect.topLeft() * unit_, rect.size() * unit_}; }
    void place();
    void setMoving(bool moving);

    QRectF buttonPlace_;
    QRectF menuPlace_;
    double corner_ = 0;
    double unit_ = 1;
    double pressedScale_ = 1;
    bool still_ = false;
    bool open_ = false;
    bool moving_ = false;
    MenuMotion motion_;
    Ticker ticker_;
};

} // namespace glass_ui
