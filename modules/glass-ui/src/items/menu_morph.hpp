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
    // How long a point of macOS is here.
    Q_PROPERTY(double unit MEMBER unit_ WRITE setUnit NOTIFY placesChanged FINAL)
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
    // The rows are this much larger still, about the middle of the menu.
    Q_PROPERTY(double zoom READ zoom NOTIFY moved FINAL)
    Q_PROPERTY(double blur READ blur NOTIFY moved FINAL)
    Q_PROPERTY(double merge READ merge NOTIFY moved FINAL)
public:
    explicit MenuMorph(QObject* parent = nullptr);

    void setButtonPlace(const QRectF& place);
    void setMenuPlace(const QRectF& place);
    void setCorner(double corner);
    void setUnit(double unit);
    void setStill(bool still);
    bool open() const { return open_; }
    void setOpen(bool open);
    bool moving() const { return moving_; }

    QRectF menuRect() const { return shown(motion_.menu().rect); }
    double menuRadius() const { return motion_.menu().radius * unit_; }
    double menuScale() const { return motion_.menu().scale; }
    double menuShown() const { return motion_.menuShown(); }
    QRectF buttonRect() const { return shown(motion_.button().rect); }
    double buttonRadius() const { return motion_.button().radius * unit_; }
    double buttonScale() const { return motion_.button().scale; }
    double buttonShown() const { return motion_.buttonShown(); }
    double zoom() const { return motion_.zoom(); }
    double blur() const { return motion_.blur() * unit_; }
    double merge() const { return motion_.merge() * unit_; }

signals:
    void placesChanged();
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
    bool still_ = false;
    bool open_ = false;
    bool moving_ = false;
    MenuMotion motion_;
    Ticker ticker_;
};

} // namespace glass_ui
