#pragma once

#include <terminal_core/frame.hpp>

#include <decoder.hpp>

#include <QByteArrayView>
#include <optional>
#include <vector>

namespace terminal_core::detail {

// One Sixel picture while it arrives. Colors are 0xAABBGGRR, as in memory.
class SixelImage {
public:
    static constexpr int colors = node_sixel::Decoder::paletteSize;
    static constexpr int maximumSide = node_sixel::Decoder::maxWidth;

    SixelImage(uint32_t pen, uint32_t paper, qsizetype maximumBytes);

    void read(QByteArrayView data);
    // Nothing if it is empty or takes too much.
    [[nodiscard]] std::optional<Image> finish();

private:
    struct Band {
        size_t start; // In pixels_.
        int width;
    };

    [[nodiscard]] bool fits(qint64 width, qint64 height) const;
    bool addBand(int width, int height);

    uint32_t paper_;
    qsizetype maximumBytes_;
    node_sixel::Decoder decoder_;
    std::vector<uint32_t> pixels_; // Of all bands, each as wide as it was drawn.
    std::vector<Band> bands_;
    int width_ = 0;
    int height_ = 0;
};

} // namespace terminal_core::detail
