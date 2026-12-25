/**
 * SIXEL band decoder adapted from jerch/node-sixel (wasm/decoder.cpp).
 *
 * Copyright (c) 2019-2021 Joerg Breitbart.
 * Licensed under the MIT license (see ../licenses/node-sixel.txt).
 */
#include "decoder.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace node_sixel {
namespace {

constexpr int stData = 0;
constexpr int stCompression = 33;
constexpr int stAttr = 34;
constexpr int stColor = 35;

float h2c(float t1, float t2, float c) noexcept
{
    if (c < 0.0f)
        c += 1.0f;
    else if (c > 1.0f)
        c -= 1.0f;
    return c < 0.1666666716f
        ? t2 + (t1 - t2) * 6.0f * c
        : c < 0.5f
            ? t1
            : c < 0.6666666865f
                ? t2 + (t1 - t2) * (4.0f - c * 6.0f)
                : t2;
}

using ColorConverter = uint32_t (*)(int, int, int) noexcept;
constexpr ColorConverter colorConverters[2] = {&Decoder::normalizeHls, &Decoder::normalizeRgb};

unsigned int fastmod(unsigned int value, unsigned int ceil) noexcept
{
    return value < ceil ? value : value % ceil;
}

int addDigit(int current, int digit) noexcept
{
    return static_cast<int>(static_cast<unsigned int>(current) * 10u + static_cast<unsigned int>(digit));
}

} // namespace

Decoder::Decoder(BandCallback handleBand, std::span<const uint32_t> palette, uint32_t sixelColor, uint32_t fillColor)
    : handleBand_(std::move(handleBand))
    , fillColor_(fillColor)
    , color_(sixelColor)
{
    palette_.fill(0xFF000000u);
    std::copy(palette.begin(), palette.end(), palette_.begin());
}

uint32_t Decoder::normalizeRgb(int r, int g, int b) noexcept
{
    const auto rb = static_cast<uint32_t>((r * 256 - r + 50) / 100);
    const auto gb = static_cast<uint32_t>((g * 256 - g + 50) / 100);
    const auto bb = static_cast<uint32_t>((b * 256 - b + 50) / 100);
    return 0xFF000000u | (bb << 16) | (gb << 8) | rb;
}

uint32_t Decoder::normalizeHls(int hi, int li, int si) noexcept
{
    if (!si)
        return normalizeRgb(li, li, li);
    const float h = static_cast<float>(hi + 240 % 360) / 360.0f;
    const float l = static_cast<float>(li) / 100.0f;
    const float s = static_cast<float>(si) / 100.0f;
    const float t1 = l < 0.5f ? l * (1.0f + s) : l * (1.0f - s) + s;
    const float t2 = l * 2.0f - t1;
    const auto r = static_cast<uint32_t>(static_cast<unsigned char>(255.0f * h2c(t1, t2, h + 0.3333333433f) + 0.5f));
    const auto g = static_cast<uint32_t>(static_cast<unsigned char>(255.0f * h2c(t1, t2, h) + 0.5f));
    const auto b = static_cast<uint32_t>(static_cast<unsigned char>(255.0f * h2c(t1, t2, h - 0.3333333433f) + 0.5f));
    return 0xFF000000u | (b << 16) | (g << 8) | r;
}

void Decoder::putSingle(unsigned int code, uint32_t color, unsigned int cursor, unsigned int limit) noexcept
{
    if (cursor < limit) {
        p_[0][(code >> 0 & 1u) * cursor] = color;
        p_[1][(code >> 1 & 1u) * cursor] = color;
        p_[2][(code >> 2 & 1u) * cursor] = color;
        p_[3][(code >> 3 & 1u) * cursor] = color;
        p_[4][(code >> 4 & 1u) * cursor] = color;
        p_[5][(code >> 5 & 1u) * cursor] = color;
    }
}

void Decoder::put(unsigned int code, uint32_t color, unsigned int n, unsigned int cursor, unsigned int limit) noexcept
{
    if (code && cursor < limit) {
        if (n > limit - cursor)
            n = limit - cursor;
        if (code >> 0 & 1u) { uint32_t* pp = p_[0].data() + cursor; unsigned int r = n; while (r--) *pp++ = color; }
        if (code >> 1 & 1u) { uint32_t* pp = p_[1].data() + cursor; unsigned int r = n; while (r--) *pp++ = color; }
        if (code >> 2 & 1u) { uint32_t* pp = p_[2].data() + cursor; unsigned int r = n; while (r--) *pp++ = color; }
        if (code >> 3 & 1u) { uint32_t* pp = p_[3].data() + cursor; unsigned int r = n; while (r--) *pp++ = color; }
        if (code >> 4 & 1u) { uint32_t* pp = p_[4].data() + cursor; unsigned int r = n; while (r--) *pp++ = color; }
        if (code >> 5 & 1u) { uint32_t* pp = p_[5].data() + cursor; unsigned int r = n; while (r--) *pp++ = color; }
    }
}

uint32_t Decoder::applyColor(uint32_t color) noexcept
{
    const auto ceil = static_cast<unsigned int>(paletteSize);
    if (pLength_ == 1 && params_[0] >= 0) {
        color = palette_[fastmod(static_cast<unsigned int>(params_[0]), ceil)];
    } else if (pLength_ == 5
               && params_[0] >= 0
               && params_[2] >= 0 && (params_[1] == 1 ? params_[2] <= 360 : params_[2] <= 100)
               && params_[3] >= 0 && params_[3] <= 100
               && params_[4] >= 0 && params_[4] <= 100) {
        const unsigned int slot = fastmod(static_cast<unsigned int>(params_[0]), ceil);
        if (params_[1] > 0 && params_[1] < 3)
            palette_[slot] = colorConverters[params_[1] - 1](params_[2], params_[3], params_[4]);
        color = palette_[slot];
    }
    return color;
}

void Decoder::clearNext()
{
    const auto offset = static_cast<size_t>(clearedWidth_);
    const size_t needed = offset + 128;
    if (p_[0].size() < needed) {
        for (auto& row : p_)
            row.resize(needed);
    }
    std::fill_n(&p_[0][offset], 128, fillColor_);
    for (size_t i = 1; i < 6; ++i)
        std::memcpy(&p_[i][offset], &p_[0][offset], 128 * sizeof(uint32_t));
    clearedWidth_ += 128;
}

void Decoder::resetLine()
{
    realWidth_ = 4;
    bandHeight_ = 0;

    clearedWidth_ = 4;
    clearNext();
}

void Decoder::decodeBands(const char* data, size_t length)
{
    const int limit = maxWidth + 4;
    const auto ulimit = static_cast<unsigned int>(limit);
    int cur = cursor_;
    int state = state_;
    uint32_t color = color_;
    const char* c = data;
    const char* const cEnd = data + length;
    const auto next = [&]() noexcept -> int {
        return c < cEnd ? (static_cast<unsigned char>(*c++) & 0x7F) : 0x7F;
    };

    while (c < cEnd) {
        int code = static_cast<unsigned char>(*c++) & 0x7F;

        if (unsigned(code - 48) < 10) {
            int* p = &params_[static_cast<size_t>(pLength_ - 1)];
            do {
                *p = addDigit(*p, code - 48);
                code = next();
            } while (unsigned(code - 48) < 10);
        }

        if (unsigned(code - 63) < 64) {
            if (state != stData) {
                if (state == stCompression) {
                    const int raw = params_[0] > 0 ? params_[0] : (params_[0] == 0 ? 1 : limit);
                    const int k = std::min(raw, limit);
                    while (cur + k > clearedWidth_ && clearedWidth_ < limit)
                        clearNext();
                    put(static_cast<unsigned int>(code - 63), color, static_cast<unsigned int>(k),
                        static_cast<unsigned int>(cur), ulimit);
                    bandHeight_ |= code - 63;
                    cur = std::min(cur + k, limit);
                    code = next();
                } else {
                    color = applyColor(color);
                }
                state = stData;
            }
            while (unsigned(code - 63) < 64) {
                if (cur >= clearedWidth_ && clearedWidth_ < limit)
                    clearNext();
                putSingle(static_cast<unsigned int>(code - 63), color, static_cast<unsigned int>(cur), ulimit);
                if (cur < limit)
                    ++cur;
                bandHeight_ |= code - 63;
                code = next();
            }
        }

        if (code == stCompression || code == stColor) {
            if (state == stColor)
                color = applyColor(color);
            params_[0] = 0;
            pLength_ = 1;
            state = code;
        } else if (code == '$') {
            realWidth_ = cur > realWidth_ ? cur : realWidth_;
            realWidth_ = realWidth_ < limit ? realWidth_ : limit;
            cur = 4;
        } else if (code == '-') {
            realWidth_ = cur > realWidth_ ? cur : realWidth_;
            realWidth_ = realWidth_ < limit ? realWidth_ : limit;
            cursor_ = realWidth_;
            if (!handleBand_(realWidth_ - 4)) {
                aborted_ = true;
                return;
            }
            resetLine();
            cur = 4;
        } else if (code == ';') {
            if (pLength_ < paramSize)
                params_[static_cast<size_t>(pLength_++)] = 0;
        }
    }
    cursor_ = cur;
    state_ = state;
    color_ = color;
}

void Decoder::decodeRaster(const char* data, size_t length)
{
    const char* c = data;
    const char* const cEnd = data + length;
    while (c < cEnd) {
        const int code = static_cast<unsigned char>(*c++) & 0x7F;
        if (state_ == stData) {
            if (code == stAttr) {
                params_[0] = 0;
                pLength_ = 1;
                state_ = stAttr;
            } else if (unsigned(code - 63) < 64 || code == 33 || code == 35 || code == 36 || code == 45) {
                started_ = true;
                break;
            }
        } else if (state_ == stAttr) {
            if (unsigned(code - 48) < 10) {
                int& p = params_[static_cast<size_t>(pLength_ - 1)];
                p = addDigit(p, code - 48);
            } else if (code == ';') {
                if (pLength_ < paramSize)
                    params_[static_cast<size_t>(pLength_++)] = 0;
            } else if (pLength_ == 4) {
                started_ = true;
                rWidth_ = params_[2];
                rHeight_ = params_[3];
                state_ = stData;
                break;
            }
            if (unsigned(code - 63) < 64 || code == 33 || code == 35 || code == 36 || code == 45) {
                started_ = true;
                state_ = stData;
                break;
            }
        }
    }
    if (started_) {
        resetLine();
        const char* rest = c - 1;
        decodeBands(rest, static_cast<size_t>(cEnd - rest));
    }
}

void Decoder::decode(const char* data, size_t length)
{
    if (aborted_)
        return;
    if (started_)
        decodeBands(data, length);
    else
        decodeRaster(data, length);
}

int Decoder::currentWidth() const noexcept
{
    return std::min(std::max(cursor_, realWidth_), maxWidth + 4) - 4;
}

int Decoder::currentHeight() const noexcept
{
    const int x = bandHeight_;
    return x & 32 ? 6 : x & 16 ? 5 : x & 8 ? 4 : x & 4 ? 3 : x & 2 ? 2 : x & 1 ? 1 : 0;
}

} // namespace node_sixel
