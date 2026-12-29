// SPDX-License-Identifier: MIT
#pragma once

#include "opening_motion.hpp"
#include "spring.hpp"

#include <QRectF>

namespace glass_ui {

// How a submenu of iPadOS comes out of its row and goes back: beside the menu
// it grows from a point at the edge, over the menu the row itself opens
// downwards. Lengths are points of iOS, places those of the submenu at rest.
//
// The course over the menu follows UiUi, Copyright (c) 2025-2026 ktiays, MIT
// license (third_party/licenses/uiui.txt); all numbers were read from the
// layers of iOS and iPadOS 27.3.
class SubmenuMotion final : public OpeningMotion {
public:
    // At rest, and where the row is that opens it.
    void setPlaces(const QRectF& menu, const QRectF& row);
    void setOver(bool over) { over_ = over; }
    void setStill(bool still) override;
    void setOpen(bool open) override;
    void advance(double seconds) override;
    bool settled() const override { return settled_; }

    // The part of it that is seen, from its top left.
    QRectF rect() const;
    double scale() const;
    double shown() const { return shown_.value; }
    // How much of its row is a title by now, over the menu.
    double titled() const { return over_ ? shown_.value : 0; }
    // How far it has come from its row, a little more than 1 as it swings.
    double grown() const { return still_ ? shown_.value : grown_.value; }

private:
    void finishImmediate();

    QRectF menu_;
    QRectF row_;
    bool over_ = false;
    bool still_ = false;
    bool open_ = false;
    bool settled_ = true;
    SpringState grown_;
    SpringState height_; // beside, which does not get lower again as it goes
    SpringState shown_;
    SpringState lead_; // over, by which its top is ahead as it opens
};

} // namespace glass_ui
