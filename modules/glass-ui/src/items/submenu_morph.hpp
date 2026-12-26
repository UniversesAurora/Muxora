// SPDX-License-Identifier: MIT
#pragma once

#include "../motion/submenu_motion.hpp"
#include "../motion/ticker.hpp"

#include <QObject>
#include <qqmlintegration.h>

namespace glass_ui {

// The shape of a submenu that comes out of its row; see SubmenuMotion.
class SubmenuMorph : public QObject {
    Q_OBJECT
    QML_ELEMENT
    // At rest, and where the row is that opens it.
    Q_PROPERTY(QRectF menuPlace MEMBER menuPlace_ WRITE setMenuPlace NOTIFY placesChanged FINAL)
    Q_PROPERTY(QRectF rowPlace MEMBER rowPlace_ WRITE setRowPlace NOTIFY placesChanged FINAL)
    // How long a point of iOS is here.
    Q_PROPERTY(double unit MEMBER unit_ WRITE setUnit NOTIFY placesChanged FINAL)
    // Over the menu instead of beside it. Not to change while it is open.
    Q_PROPERTY(bool over MEMBER over_ WRITE setOver NOTIFY overChanged FINAL)
    Q_PROPERTY(bool still MEMBER still_ WRITE setStill NOTIFY stillChanged FINAL)
    Q_PROPERTY(bool open MEMBER open_ WRITE setOpen NOTIFY openChanged FINAL)
    Q_PROPERTY(bool moving READ moving NOTIFY movingChanged FINAL)
    // Where it is now.
    Q_PROPERTY(QRectF rect READ rect NOTIFY moved FINAL)
    Q_PROPERTY(double scale READ scale NOTIFY moved FINAL)
    Q_PROPERTY(double shown READ shown NOTIFY moved FINAL)
    Q_PROPERTY(double titled READ titled NOTIFY moved FINAL)
    Q_PROPERTY(double grown READ grown NOTIFY moved FINAL)
public:
    explicit SubmenuMorph(QObject* parent = nullptr);

    void setMenuPlace(const QRectF& place);
    void setRowPlace(const QRectF& place);
    void setUnit(double unit);
    void setOver(bool over);
    void setStill(bool still);
    void setOpen(bool open);
    bool moving() const { return moving_; }

    QRectF rect() const;
    double scale() const { return motion_.scale(); }
    double shown() const { return motion_.shown(); }
    double titled() const { return motion_.titled(); }
    double grown() const { return motion_.grown(); }

signals:
    void placesChanged();
    void overChanged();
    void stillChanged();
    void openChanged();
    void movingChanged();
    void moved();

private:
    void place();
    void setMoving(bool moving);

    QRectF menuPlace_;
    QRectF rowPlace_;
    double unit_ = 1;
    bool over_ = false;
    bool still_ = false;
    bool open_ = false;
    bool moving_ = false;
    SubmenuMotion motion_;
    Ticker ticker_;
};

} // namespace glass_ui
