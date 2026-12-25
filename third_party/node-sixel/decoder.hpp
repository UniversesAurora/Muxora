/**
 * SIXEL band decoder adapted from jerch/node-sixel (wasm/decoder.cpp).
 *
 * Copyright (c) 2019-2021 Joerg Breitbart.
 * Licensed under the MIT license (see ../licenses/node-sixel.txt).
 */
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace node_sixel {

class Decoder {
public:
    static constexpr int paletteSize = 4096;
    static constexpr int maxWidth = 16384;

    // Takes a band when it is complete, or returns false to stop.
    using BandCallback = std::function<bool(int width)>;

    Decoder(BandCallback handleBand, std::span<const uint32_t> palette, uint32_t sixelColor, uint32_t fillColor);

    void decode(const char* data, size_t length);

    // Of the band that is being drawn.
    [[nodiscard]] int currentWidth() const noexcept;
    [[nodiscard]] int currentHeight() const noexcept;
    [[nodiscard]] const uint32_t* bandRow(int row) const noexcept { return p_[static_cast<size_t>(row)].data() + 4; }

    // As the raster attributes say, or 0.
    [[nodiscard]] int rasterWidth() const noexcept { return rWidth_; }
    [[nodiscard]] int rasterHeight() const noexcept { return rHeight_; }
    [[nodiscard]] bool aborted() const noexcept { return aborted_; }

    [[nodiscard]] static uint32_t normalizeRgb(int r, int g, int b) noexcept;
    [[nodiscard]] static uint32_t normalizeHls(int hi, int li, int si) noexcept;

private:
    static constexpr int paramSize = 8;

    void putSingle(unsigned int code, uint32_t color, unsigned int cursor, unsigned int limit) noexcept;
    void put(unsigned int code, uint32_t color, unsigned int n, unsigned int cursor, unsigned int limit) noexcept;
    [[nodiscard]] uint32_t applyColor(uint32_t color) noexcept;
    void clearNext();
    void resetLine();

    void decodeRaster(const char* data, size_t length);
    void decodeBands(const char* data, size_t length);

    BandCallback handleBand_;

    uint32_t fillColor_;
    int rWidth_ = 0;
    int rHeight_ = 0;
    bool started_ = false; // Past the raster attributes.
    bool aborted_ = false;
    int clearedWidth_ = 4;
    int realWidth_ = 4;
    int bandHeight_ = 0;
    int state_ = 0;
    uint32_t color_;
    int cursor_ = 4;
    int pLength_ = 1;
    std::array<int, paramSize> params_{};
    std::array<uint32_t, paletteSize> palette_{};
    std::array<std::vector<uint32_t>, 6> p_;
};

} // namespace node_sixel
