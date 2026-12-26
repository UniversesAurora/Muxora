// SPDX-License-Identifier: MIT
//
// The recipes of the regular and clear glass and of the lenses at every size
// and tint follow GlassMaterialProvider of UiUi, Copyright (c) 2026 ktiays,
// MIT license (third_party/licenses/uiui.txt). The other materials are the
// values that macOS 27 passes to its own renderer.
#include "glass_recipe.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace glass_ui {
namespace {

using namespace GlassMaterial;

constexpr double degrees = std::numbers::pi / 180;

// 0 up to `from`, 1 from `to` on.
double ramp(double value, double from, double to)
{
    return std::clamp((value - from) / (to - from), 0.0, 1.0);
}

// Follows the tint in two straight lines.
double tinted(double clear, double standard, double opaque, double tint)
{
    return tint < 0.5 ? std::lerp(clear, standard, 2 * tint) : std::lerp(standard, opaque, 2 * tint - 1);
}

QColor gray(double level, double opacity)
{
    return QColor::fromRgbF(float(level), float(level), float(level), float(opacity));
}

const ColorMatrix standardHighlight = vibrancyMatrix(0.912, 1.1765, 0.147);

void setRefraction(GlassRecipe& glass, double amount, double height)
{
    // No glass bends further or deeper than this.
    glass.innerAmount = std::max(amount, -60.0);
    glass.innerHeight = std::min(height, 20.0);
}

GlassRecipe regular(double m, bool dark, double tint)
{
    const double large = ramp(m, 64, 160);
    GlassRecipe glass;
    setRefraction(glass, -m / 2, m / 4);
    glass.outerAmount = std::max(16.0, m / 4);
    glass.outerHeight = std::max(16.0, m / 5);
    glass.outerOpacity = 0.6;
    glass.blurRadius = 5;
    glass.blurDistances = {-m / 2, -1, 0, 0};
    glass.blurOpacities = {0.8 * large, 0.4 * large, 0.5, 1};
    glass.fillRadius = 8;
    (dark ? glass.fillDarken : glass.fillLighten) = tinted(0.675, 0.9, 0.9, tint);
    glass.fillNormal = tint;
    glass.faceWhite = dark ? 1.125 : 1.03;
    glass.faceBlack = dark ? 0.125 : 0.4;
    glass.faceSaturation = dark ? 1.3 : 1.2;
    glass.faceFill = dark ? gray(0.125, tinted(0, 0, 0.5, tint)) : gray(1, tinted(0, 0.2, 0.5, tint));
    glass.faceMaxLuminance = dark ? std::lerp(0.6, tinted(0.45, 0.35, 0.35, tint), ramp(m, 64, 104)) : 0.94;
    glass.bleed = 0.35 * m;
    glass.bleedRadius = 0.35 * m;
    glass.bleedOpacity = (dark ? 0.8 : 0.5) * large;
    glass.bleedWhite = dark ? 0.5 : 1;
    glass.bleedBlack = dark ? 0.125 : 0.9;
    glass.bleedSaturation = dark ? 1 : 1.2;
    glass.bleedDarkens = !dark;
    glass.ringWidth = 4;
    glass.ringRadius = 5;
    glass.ringOffset = 8;
    glass.ringOpacity = 0.06;
    glass.shadowOpacity = 0.3 * std::lerp(0.04, dark ? 0.6 : 0.4, large);
    glass.shadowRadius = std::lerp(4, 24, large);
    glass.shadowOffset = {0, 8};
    glass.rimAmount = 0.4;
    glass.rimSpread = (dark ? 75 : 106) * degrees;
    glass.highlightSpread = std::lerp(80, 90, ramp(m, 96, 192)) * degrees;
    glass.highlightMatrix = standardHighlight;
    glass.sourcePixel = large > 0.7 && tint >= 0.5 ? 2 : 1;
    return glass;
}

void setShadow(GlassRecipe& glass, double opacity, double radius, double offset)
{
    glass.shadowOpacity = 0.3 * opacity;
    glass.shadowRadius = radius;
    glass.shadowOffset = {0, offset};
}

void removeFill(GlassRecipe& glass)
{
    glass.fillRadius = glass.fillDarken = glass.fillLighten = glass.fillNormal = 0;
}

void removeRing(GlassRecipe& glass)
{
    glass.ringWidth = glass.ringOffset = glass.ringOpacity = 0;
}

void removeBleed(GlassRecipe& glass)
{
    glass.bleed = glass.bleedRadius = glass.bleedOpacity = 0;
}

void setFace(GlassRecipe& glass, double white, double black, double saturation, const QColor& fill = Qt::transparent)
{
    glass.faceWhite = white;
    glass.faceBlack = black;
    glass.faceSaturation = saturation;
    glass.faceFill = fill;
    glass.faceMaxLuminance = 1;
}

// What a material without fill, bleed, ring and shadow starts from.
GlassRecipe bare(double m)
{
    GlassRecipe glass;
    glass.blurOpacities = {1, 0.5, 0.5, 1};
    glass.blurDistances = {-m / 2, -1, 0, 0};
    glass.rimAmount = 0.4;
    glass.rimSpread = 75 * degrees;
    glass.highlightSpread = std::lerp(80, 90, ramp(m, 96, 192)) * degrees;
    glass.highlightMatrix = standardHighlight;
    return glass;
}

GlassRecipe clear(double m, double tint)
{
    GlassRecipe glass = bare(m);
    setRefraction(glass, -0.65 * m, 0.36 * m);
    glass.outerAmount = 0.2 * m;
    glass.outerHeight = 0.125 * m;
    glass.blurRadius = tinted(0, 0.75, 0.75, tint);
    if (tint > 0.5) {
        glass.fillRadius = 8;
        glass.fillNormal = tinted(0, 0, 1, tint);
    }
    setFace(glass, 1.08, 0.125, 1.06);
    glass.highlightMatrix = vibrancyMatrix(1.267, 1.333, 0.2);
    return glass;
}

GlassRecipe lens(double m, bool ofSwitch, bool dark)
{
    GlassRecipe glass;
    setRefraction(glass, (ofSwitch ? -0.15 : -0.3) * m, (ofSwitch ? 0.1 : 0.18) * m);
    setFace(glass, 1, ofSwitch ? 0 : 0.1, 1);
    glass.ringWidth = 4;
    glass.ringRadius = 3;
    glass.ringOffset = 8;
    glass.ringOpacity = ofSwitch ? 0.1 : dark ? 0.4 : 0.15;
    glass.ringMask = 0;
    glass.rimAmount = 0.5;
    glass.rimSpread = 120 * degrees;
    glass.highlightSpread = 80 * degrees;
    glass.highlightMatrix = standardHighlight;
    glass.sourcePixel = 0;
    glass.lensHeight = m;
    if (ofSwitch) {
        glass.lensAmount = 0.25 * m;
        glass.aberrationAmount = m / 19;
        glass.aberrationHeight = m / 1.8;
        glass.aberrationAngle = -15 * degrees;
    }
    return glass;
}

GlassRecipe activeRecipe(const GlassTraits& traits)
{
    const double m = traits.shortSide;
    const bool dark = traits.dark;
    GlassRecipe glass = regular(m, dark, traits.tint);
    switch (traits.material) {
    case Regular:
    case Sidebar:
        break;
    case Clear:
        return clear(m, traits.tint);
    case Menu:
    case Window:
        setShadow(glass, dark ? 0.8 : 0.7, 24, 10);
        break;
    case Dialog:
        setShadow(glass, dark ? 0.7 : 0.6, 24, 10);
        break;
    case Sheet:
        removeBleed(glass);
        glass.blurRadius = std::lerp(0.0, 4.0, ramp(m, 64, 160));
        {
            const double blurred = ramp(m, 64, 96);
            glass.blurOpacities = {blurred, blurred / 2, blurred / 2, blurred};
        }
        glass.outerAmount = glass.outerHeight = 0;
        break;
    case TextField:
        removeFill(glass);
        glass.blurRadius = 0;
        setFace(glass, 1, 0, 1);
        glass.sourcePixel = 0;
        break;
    case PointerAccessory:
        removeFill(glass);
        removeRing(glass);
        break;
    case Snippet:
        glass.blurRadius = std::lerp(5.0, 7.0, ramp(m, 124, 160));
        glass.blurOpacities = {std::lerp(0.2667, 1.0, ramp(m, 64, 126)), std::lerp(0.1333, 0.5, ramp(m, 64, 126)),
                               2.5 / glass.blurRadius, 5 / glass.blurRadius};
        glass.faceFill = dark ? gray(0.125, 0.4) : gray(1, 0.5);
        break;
    case Loupe:
        glass.innerHeight = 5;
        break;
    case AttachedSidebar:
    case AttachedInspector:
        glass.outerOpacity = 0;
        removeRing(glass);
        glass.shadowOpacity = 0;
        glass.rimAmount = 0;
        glass.highlightDiffusion = 0;
        glass.faceMaxLuminance = dark ? 1 : 0.85;
        if (dark) {
            glass.faceWhite = 0.5;
            glass.faceBlack = 0.1;
            glass.faceSaturation = 0.6;
        }
        glass.bleedWhite = dark ? 0.5 : 0.9;
        glass.bleedBlack = dark ? 0.1 : 0.75;
        glass.bleedSaturation = dark ? 1 : 1.5;
        break;
    case ControlCenter:
        glass = bare(m);
        glass.innerAmount = -std::min(2 * m, 80.0);
        glass.innerHeight = std::min(0.225 * m, 25.0);
        glass.outerAmount = 0.0714 * m;
        glass.outerHeight = 0.0357 * m;
        glass.outerOpacity = 0.1525;
        glass.blurRadius = 4;
        glass.blurDistances[0] = -100;
        glass.blurOpacities[1] = 0.1;
        setFace(glass, 0.8, 0.125, 1.2);
        glass.rimBias = -0.3;
        glass.highlightMatrix = vibrancyMatrix(1.267, 1.333, 0.2);
        break;
    case Dock:
        glass = bare(m);
        setRefraction(glass, -0.18 * m, 0.08 * m);
        glass.outerOpacity = 0.2;
        glass.blurRadius = 1.5;
        setFace(glass, dark ? 0.92 : 0.9, dark ? 0.05 : 0.15, 1.25, gray(1, dark ? 0.02 : 0));
        glass.faceMaxLuminance = dark ? 0.75 : 1;
        glass.highlightMatrix = dark ? vibrancyMatrix(0.7, 1.2, 0.25) : vibrancyMatrix(1, 1.333, 0.2);
        break;
    case Widget:
        glass = bare(m);
        setRefraction(glass, -60, 20);
        glass.blurRadius = 1;
        glass.blurDistances[0] = -82;
        setFace(glass, dark ? 0.3 : 0.8, dark ? 0.05 : 0.12, dark ? 0.8 : 1.2);
        glass.highlightMatrix = vibrancyMatrix(0.933, 1.333, 0.2);
        glass.sourcePixel = 2;
        break;
    case AppIcon:
        glass = bare(m);
        setRefraction(glass, -41.6, 9.6);
        glass.blurRadius = 1;
        glass.blurDistances[0] = -32;
        setFace(glass, dark ? 0.3 : 0.8, dark ? 0.05 : 0.25, dark ? 0.8 : 1.2);
        glass.faceMaxLuminance = dark ? 1 : 0.85;
        glass.rimSpread = 106 * degrees;
        glass.rimBias = -0.5;
        glass.highlightHeight = 0;
        glass.sourcePixel = 2;
        break;
    case Keyboard:
        glass = bare(m);
        setRefraction(glass, -0.3 * m, 0.66 * m);
        glass.blurRadius = 2.5;
        glass.blurDistances = {std::min(-m / 2, -66.67), -66.67, -1, 0};
        glass.blurOpacities = {1, 1, 0.32, 1};
        if (dark)
            setFace(glass, 0.5, 0.1, 1.4, gray(0.15, 0.75));
        else
            setFace(glass, 0.88, 0.4, 0.8, QColor::fromRgbF(0.87f, 0.88f, 0.91f, 0.7f));
        glass.rimSpread = (dark ? 75 : 106) * degrees;
        break;
    case Monogram:
        glass = bare(m);
        setRefraction(glass, -50, 20);
        glass.faceOpacity = 0;
        glass.rimAmount = 0;
        glass.highlightHeight = 3.5;
        glass.highlightMatrix = vibrancyMatrix(0.892, 1, -0.05);
        break;
    case Text:
        glass = bare(m);
        glass.innerAmount = -57.7333;
        glass.innerHeight = 6;
        glass.blurRadius = 3;
        glass.blurDistances = {-m / 2, 0, 0, 0};
        glass.blurOpacities = {0.5, 1, 1, 1};
        glass.faceOpacity = 0;
        glass.rimAmount = 0.5;
        glass.rimSpread = 120 * degrees;
        glass.rimBias = -0.2;
        glass.highlightHeight = 0.75;
        glass.highlightMatrix = dark ? vibrancyMatrix(0.8, 1.467, 0.533) : vibrancyMatrix(0.5, 3.75, 1);
        glass.sourcePixel = 2;
        break;
    case SliderLens:
        return lens(m, false, dark);
    case SwitchLens:
        return lens(m, true, dark);
    case Border:
        glass = bare(m);
        setFace(glass, 1, 0, 1);
        glass.rimAmount = 0;
        glass.highlightDiffusion = 0;
        glass.sourcePixel = 0;
        break;
    }
    return glass;
}

// Glass of a window that is not in use: no light from around or on it, flatter
// and more even.
void deactivate(GlassRecipe& glass, const GlassTraits& traits)
{
    const double large = ramp(traits.shortSide, 64, 160);
    glass.bleedRadius = glass.bleedOpacity = 0;
    glass.outerAmount = glass.outerHeight = glass.outerOpacity = 0;
    glass.blurDistances = {0, 0, 0, 0};
    glass.rimAmount = 0.5;
    glass.rimBias = -0.1875;
    glass.rimSpread = 120 * degrees;
    glass.highlightHeight = 0;
    if (traits.material == Menu) {
        glass.blurRadius = std::lerp(6.0, 12.0, large);
        glass.blurOpacities = {1, 1, 5 / glass.blurRadius, 5 / glass.blurRadius};
        if (traits.dark)
            setFace(glass, 0.3, 0.15, glass.faceSaturation);
        else
            setFace(glass, 0.96, 0.8, glass.faceSaturation, gray(0.96, 0.04));
    } else {
        const double inside = std::lerp(0.4, 0.8, large);
        glass.blurOpacities = {inside, inside, 1, 1};
        glass.faceWhite = traits.dark ? glass.faceWhite : 0.96;
        glass.faceBlack = traits.dark ? 0.08 : glass.faceBlack;
        removeRing(glass);
    }
    if (traits.material == Menu || traits.material == Window)
        setShadow(glass, traits.dark ? 0.65 : 0.55, 16, 4);
    else if (traits.material != Dialog)
        glass.shadowOpacity = 0;
}

GlassRecipe scrim(const GlassTraits& traits)
{
    GlassRecipe glass;
    glass.blurRadius = std::clamp(traits.shortSide / 24, 4.0, 6.0);
    glass.blurOpacities = {1, 1, 1, 1};
    if (traits.dark)
        setFace(glass, 0.6, 0.15, 1, gray(0, 0.4));
    else
        setFace(glass, 0.95, 0.2, 1, gray(1, 0.1));
    glass.highlightHeight = 0;
    glass.sourcePixel = 2;
    return glass;
}

} // namespace

GlassRecipe glassRecipe(const GlassTraits& traits)
{
    Q_ASSERT(traits.pixelRatio > 0);
    if (traits.state == Scrim)
        return scrim(traits);
    GlassRecipe glass = activeRecipe(traits);
    const bool isLens = traits.material == SliderLens || traits.material == SwitchLens;
    const bool followsWindow = traits.material < ControlCenter && traits.material != Clear && traits.material != TextField
        && traits.material != PointerAccessory && traits.material != AttachedSidebar
        && traits.material != AttachedInspector;
    if (traits.state == Inactive && followsWindow)
        deactivate(glass, traits);
    if (glass.rimAmount > 0) {
        // One pixel wide, just outside the glass; two on the lenses.
        const double pixel = 1 / traits.pixelRatio;
        glass.rimHeight = (isLens ? 2 : pixel < 0.5 ? 1.6 : 1) * pixel;
        glass.rimOffset = -glass.rimHeight;
        if (glass.rimBias == 0)
            glass.rimBias = isLens || pixel < 0.5 ? -0.3 : -0.25;
    }
    return glass;
}

GlassRecipe GlassRecipe::formed(double progress) const
{
    // What the glass of Apple begins from. Everything goes from there to the
    // finished glass at once, some of it twice: as strong as the tone of the
    // face is, so far is the tone itself on its way.
    GlassRecipe none;
    none.outerDistance = 0;
    none.faceOpacity = 0;
    none.shadowOffset = {0, 8};
    none.rimAmount = 0.4;
    none.rimSpread = 75 * degrees;
    none.rimBias = -0.25;
    none.highlightHeight = highlightHeight;
    none.highlightSpread = highlightSpread;
    none.highlightDiffusion = 0;
    none.highlightOpacity = 0;
    none.aberrationAngle = 90 * degrees;
    none.sourcePixel = 0;

    GlassRecipe result = *this;
    for (const auto member : {
             &GlassRecipe::innerAmount, &GlassRecipe::innerHeight, &GlassRecipe::outerAmount, &GlassRecipe::outerHeight,
             &GlassRecipe::outerOpacity, &GlassRecipe::outerDistance, &GlassRecipe::blurRadius, &GlassRecipe::fillRadius,
             &GlassRecipe::fillDarken, &GlassRecipe::fillLighten, &GlassRecipe::fillNormal, &GlassRecipe::faceWhite,
             &GlassRecipe::faceBlack, &GlassRecipe::faceSaturation, &GlassRecipe::faceOpacity,
             &GlassRecipe::faceMaxLuminance, &GlassRecipe::bleed, &GlassRecipe::bleedRadius, &GlassRecipe::bleedOpacity,
             &GlassRecipe::bleedWhite, &GlassRecipe::bleedBlack, &GlassRecipe::bleedSaturation, &GlassRecipe::ringWidth,
             &GlassRecipe::ringRadius, &GlassRecipe::ringOffset, &GlassRecipe::ringOpacity, &GlassRecipe::ringMask,
             &GlassRecipe::shadowRadius, &GlassRecipe::shadowOpacity, &GlassRecipe::rimAmount, &GlassRecipe::rimSpread,
             &GlassRecipe::rimBias, &GlassRecipe::rimHeight, &GlassRecipe::rimOffset, &GlassRecipe::highlightDiffusion,
             &GlassRecipe::highlightOpacity, &GlassRecipe::aberrationAmount, &GlassRecipe::aberrationHeight,
             &GlassRecipe::aberrationAngle, &GlassRecipe::sourcePixel})
        result.*member = std::lerp(none.*member, this->*member, progress);
    for (size_t index = 0; index < blurDistances.size(); ++index) {
        result.blurDistances[index] *= progress;
        result.blurOpacities[index] *= progress;
    }
    result.shadowOffset = none.shadowOffset + (shadowOffset - none.shadowOffset) * progress;
    result.faceFill.setAlphaF(float(std::clamp(faceFill.alphaF() * progress, 0.0, 1.0)));

    if (lensHeight > 0) {
        // The other way round: a lens begins soft and strongly bent. On an iPad
        // it blurs by 6 and bends by 50, up to 36 inwards, when it is 24 high;
        // by the end it has become 1.6 times as high.
        const double left = (1 - progress) / (1 + 0.6 * progress);
        result.lensAmount = std::lerp(lensAmount, 50.0 / 24 * lensHeight, left);
        result.lensHeight = std::lerp(lensHeight, 36.0 / 24 * lensHeight, left);
        result.blurRadius = std::max(0.0, 6.0 / 24 * lensHeight * left);
        result.blurDistances = {};
        result.blurOpacities = {1, 1, 1, 1};
    }
    return result;
}

GlassRecipe GlassRecipe::scaled(double unit) const
{
    GlassRecipe result = *this;
    for (const auto member : {
             &GlassRecipe::innerAmount, &GlassRecipe::innerHeight, &GlassRecipe::outerAmount, &GlassRecipe::outerHeight,
             &GlassRecipe::outerDistance, &GlassRecipe::blurRadius, &GlassRecipe::fillRadius, &GlassRecipe::bleed,
             &GlassRecipe::bleedRadius, &GlassRecipe::ringWidth, &GlassRecipe::ringRadius, &GlassRecipe::ringOffset,
             &GlassRecipe::shadowRadius, &GlassRecipe::rimHeight, &GlassRecipe::rimOffset, &GlassRecipe::highlightHeight,
             &GlassRecipe::lensAmount, &GlassRecipe::lensHeight, &GlassRecipe::aberrationAmount,
             &GlassRecipe::aberrationHeight, &GlassRecipe::sourcePixel})
        result.*member *= unit;
    for (double& distance : result.blurDistances)
        distance *= unit;
    result.shadowOffset *= unit;
    return result;
}

double GlassRecipe::margin() const
{
    double result = std::max(0.0, -rimOffset);
    if (shadowOpacity > 0)
        result = std::max(result, 2 * shadowRadius + std::max(std::abs(shadowOffset.x()), std::abs(shadowOffset.y())));
    if (ringOpacity > 0 && ringMask < 1)
        result = std::max(result, 2 * std::numbers::sqrt2 * ringRadius + std::abs(ringOffset));
    return result;
}

} // namespace glass_ui
