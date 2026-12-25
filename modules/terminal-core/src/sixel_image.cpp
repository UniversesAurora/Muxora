#include "sixel_image.hpp"

#include <algorithm>
#include <array>

namespace terminal_core::detail {
namespace {

constexpr int bandHeight = 6;

constexpr auto percent = node_sixel::Decoder::normalizeRgb;
// The colors of a VT340, which hold until a picture sets its own.
const std::array<uint32_t, 16> palette{
    percent(0, 0, 0),    percent(20, 20, 80), percent(80, 13, 13), percent(20, 80, 20),
    percent(80, 20, 80), percent(20, 80, 80), percent(80, 80, 20), percent(53, 53, 53),
    percent(26, 26, 26), percent(33, 33, 60), percent(60, 26, 26), percent(33, 60, 33),
    percent(60, 33, 60), percent(33, 60, 60), percent(60, 60, 33), percent(80, 80, 80),
};

} // namespace

SixelImage::SixelImage(uint32_t pen, uint32_t paper, qsizetype maximumBytes)
    : paper_(paper)
    , maximumBytes_(maximumBytes)
    , decoder_([this](int width) { return addBand(width, bandHeight); }, palette, pen, paper)
{
}

void SixelImage::read(QByteArrayView data)
{
    decoder_.decode(data.data(), size_t(data.size()));
}

bool SixelImage::fits(qint64 width, qint64 height) const
{
    return width <= maximumSide && height <= maximumSide && width * height <= maximumBytes_ / qint64(sizeof(uint32_t));
}

bool SixelImage::addBand(int width, int height)
{
    if (!fits(std::max(width_, width), height_ + height))
        return false;
    bands_.push_back({pixels_.size(), width});
    for (int y = 0; y < height; ++y) {
        const uint32_t* row = decoder_.bandRow(y);
        pixels_.insert(pixels_.end(), row, row + width);
    }
    width_ = std::max(width_, width);
    height_ += height;
    return true;
}

std::optional<Image> SixelImage::finish()
{
    if (decoder_.aborted() || !addBand(decoder_.currentWidth(), decoder_.currentHeight()))
        return std::nullopt;
    // The size that was announced is painted, but what is drawn may go beyond.
    const int width = std::max(width_, decoder_.rasterWidth());
    const int height = std::max(height_, decoder_.rasterHeight());
    if (width == 0 || height == 0 || !fits(width, height))
        return std::nullopt;

    Image image{QSize(width, height), true, QByteArray(qsizetype(width) * height * 4, Qt::Uninitialized)};
    auto* out = reinterpret_cast<uint32_t*>(image.pixels.data());
    for (int y = 0; y < height; ++y) {
        int drawn = 0;
        if (y < height_) {
            const Band& band = bands_[size_t(y / bandHeight)];
            const uint32_t* row = pixels_.data() + band.start + size_t(y % bandHeight) * size_t(band.width);
            out = std::copy_n(row, band.width, out);
            drawn = band.width;
        }
        out = std::fill_n(out, width - drawn, paper_);
    }
    return image;
}

} // namespace terminal_core::detail
