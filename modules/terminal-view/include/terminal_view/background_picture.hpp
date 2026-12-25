#pragma once

#include <QImage>
#include <memory>

namespace terminal_view {

// Behind the text, over the background colour.
struct BackgroundPicture {
    enum class Fit : quint8 {
        Fill,  // As large as it takes to cover everything.
        Whole, // As large as all of it can be seen.
        Stretch,
        Actual, // A pixel for each of its pixels.
        Tile,
    };
    std::shared_ptr<const QImage> image; // None when empty.
    Fit fit = Fit::Fill;
    Qt::Alignment position = Qt::AlignCenter; // Of what is larger or smaller than the terminal.
    qreal opacity = 1;

    bool operator==(const BackgroundPicture&) const = default;
};

} // namespace terminal_view
