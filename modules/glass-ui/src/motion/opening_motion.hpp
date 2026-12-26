// SPDX-License-Identifier: MIT
#pragma once

namespace glass_ui {

// The course of something that comes out of another and goes back into it.
class OpeningMotion {
public:
    virtual ~OpeningMotion() = default;

    // Without movement, it only fades.
    virtual void setStill(bool still) = 0;
    virtual void setOpen(bool open) = 0;
    virtual void advance(double seconds) = 0;
    virtual bool settled() const = 0;
};

} // namespace glass_ui
