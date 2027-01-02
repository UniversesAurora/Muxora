#pragma once

#include <terminal_view/cursor_options.hpp>

#include <QPointF>
#include <QRectF>
#include <array>
#include <optional>

namespace terminal_view::detail {

// Top left, top right, bottom left, bottom right.
using Corners = std::array<QPointF, 4>;

// What moving and blinking make of the cursor at this moment.
struct CursorLook {
    double opacity = 1;
    double height = 1; // A share of its own, towards the middle of the cell.
    QPointF offset;    // From its place.
    std::optional<Corners> trail;
};

// Blinking and moving that take many frames. Knows no clock: advance() says how
// much time has passed.
class CursorAnimation {
public:
    // `half` is from fully there to gone, in seconds. Ends by itself after a
    // while, with the cursor there. CursorBlink::Blink is none of its kinds.
    void blink(CursorBlink kind, double half);
    void stopBlinking() { blinking_ = false; }

    // The area it covers now, and the size of a cell, in item units.
    void moveTo(const QRectF& area, const QSizeF& cell, CursorMotion motion);

    void advance(double seconds);
    [[nodiscard]] bool active() const { return blinking_ || sliding_ || trail_; }
    [[nodiscard]] CursorLook look() const;

private:
    [[nodiscard]] QPointF slideOffset() const;

    CursorBlink blink_ = CursorBlink::Blink;
    double half_ = 0;
    double blinkTime_ = 0;
    bool blinking_ = false;

    QRectF area_;
    QPointF slideFrom_; // Its offset when it set off.
    double slideTime_ = 0;
    bool sliding_ = false;
    std::optional<Corners> trail_;
};

} // namespace terminal_view::detail
