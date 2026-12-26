// SPDX-License-Identifier: MIT
#pragma once

#include "../motion/submenu_motion.hpp"
#include "morph.hpp"

namespace glass_ui {

// The shape of a submenu that comes out of its row; see SubmenuMotion.
class SubmenuMorph : public Morph {
    Q_OBJECT
    QML_ELEMENT
    // At rest, and where the row is that opens it.
    Q_PROPERTY(QRectF menuPlace MEMBER menuPlace_ WRITE setMenuPlace NOTIFY placesChanged FINAL)
    Q_PROPERTY(QRectF rowPlace MEMBER rowPlace_ WRITE setRowPlace NOTIFY placesChanged FINAL)
    // Over the menu instead of beside it. Not to change while it is open.
    Q_PROPERTY(bool over MEMBER over_ WRITE setOver NOTIFY overChanged FINAL)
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
    void setOver(bool over);

    QRectF rect() const { return fromPoints(motion_.rect()); }
    double scale() const { return motion_.scale(); }
    double shown() const { return motion_.shown(); }
    double titled() const { return motion_.titled(); }
    double grown() const { return motion_.grown(); }

signals:
    void placesChanged();
    void overChanged();

private:
    void place() override;

    QRectF menuPlace_;
    QRectF rowPlace_;
    bool over_ = false;
    SubmenuMotion motion_;
};

} // namespace glass_ui
