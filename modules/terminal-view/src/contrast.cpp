#include "contrast.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace terminal_view::detail {

using terminal_core::Rgb;

namespace {

double luminance(Rgb color)
{
    static const std::array<float, 256> linear = [] {
        std::array<float, 256> values{};
        for (size_t i = 0; i < values.size(); ++i) {
            const double part = double(i) / 255;
            values[i] = float(part <= 0.04045 ? part / 12.92 : std::pow((part + 0.055) / 1.055, 2.4));
        }
        return values;
    }();
    return 0.2126 * linear[(color >> 16) & 0xff] + 0.7152 * linear[(color >> 8) & 0xff] + 0.0722 * linear[color & 0xff];
}

double contrastOf(double a, double b)
{
    return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05);
}

// `share` of 256 parts of the other.
Rgb blended(Rgb color, Rgb other, int share)
{
    const auto part = [&](int shift) {
        const int from = int(color >> shift & 0xff);
        const int to = int(other >> shift & 0xff);
        return Rgb(from + (to - from) * share / 256) << shift;
    };
    return 0xff000000u | part(16) | part(8) | part(0);
}

Rgb adjusted(Rgb text, Rgb ground, double minimum)
{
    const double behind = luminance(ground);
    const double own = luminance(text);
    if (contrastOf(own, behind) >= minimum)
        return text;
    // Light text stays lighter than the ground and dark text darker, unless
    // only the other way leads far enough.
    Rgb end = own < behind ? 0xff000000 : 0xffffffff;
    const Rgb otherEnd = end ^ 0x00ffffff;
    const double most = contrastOf(luminance(end), behind);
    if (most < minimum && contrastOf(luminance(otherEnd), behind) > most)
        end = otherEnd;
    int tooLittle = 0;
    int enough = 256;
    while (enough - tooLittle > 1) {
        const int share = (tooLittle + enough) / 2;
        (contrastOf(luminance(blended(text, end, share)), behind) >= minimum ? enough : tooLittle) = share;
    }
    return blended(text, end, enough);
}

} // namespace

double contrast(Rgb a, Rgb b)
{
    return contrastOf(luminance(a), luminance(b));
}

Rgb readable(Rgb text, Rgb ground, double minimum)
{
    // Characters next to each other mostly have the same colours.
    struct Last {
        Rgb text = 0, ground = 0;
        double minimum = 0;
        Rgb result = 0;
    };
    thread_local Last last;
    if (last.text != text || last.ground != ground || last.minimum != minimum)
        last = {text, ground, minimum, adjusted(text, ground, minimum)};
    return last.result;
}

} // namespace terminal_view::detail
