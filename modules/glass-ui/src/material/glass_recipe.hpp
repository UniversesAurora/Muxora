// SPDX-License-Identifier: MIT
#pragma once

#include "color_matrix.hpp"

#include <QColor>
#include <QObject>
#include <QPointF>
#include <qqmlintegration.h>

namespace glass_ui {

// QML names of the materials, the ones of macOS 27.
namespace GlassMaterial {
Q_NAMESPACE
QML_NAMED_ELEMENT(GlassMaterial)

enum Material {
    Regular,          // buttons, toolbars, anything without one of its own
    Clear,            // most of the background shows; over pictures, not under much text
    Menu,             // menus and popovers
    Window,           // panels that are windows
    Dialog,           // dialogs that block their window
    Sheet,            // panels large enough to hide most of what is behind
    TextField,        // a glass text field: only its edge
    PointerAccessory, // small labels at the pointer
    Snippet,          // cards with much text
    Sidebar,          // a sidebar that floats in its window
    AttachedSidebar,  // one that fills its side of the window
    AttachedInspector,// the same at the other side
    ControlCenter,
    Dock,
    Widget,
    AppIcon,
    Keyboard,
    Monogram,
    Text,             // large glass letters, such as a clock
    Loupe,
    SliderLens,       // the knob of a slider while pressed
    SwitchLens,       // the knob of a switch while pressed
    Border,           // no glass, only the light at the edge
};
Q_ENUM_NS(Material)

// What the glass belongs to is doing.
enum State {
    Active,
    Inactive, // another window is in use
    Scrim,    // dims what is below a dialog
};
Q_ENUM_NS(State)

} // namespace GlassMaterial

// Everything the glass shader needs, in device independent pixels and
// distances from the edge, negative inside. Names of its parts:
//
// - refraction bends what is behind near the edge: an inner bend that pulls
//   from further inside, and at the very edge an outer one from outside.
// - blur has a radius per distance from the edge.
// - fill mixes in a strongly blurred copy of what is behind.
// - face changes its tones.
// - bleed lets the color of the surroundings flow in from the edge.
// - ring is a dark line inside, shadow the one outside.
// - rim darkens the outline at its sides; highlight is the light on its top
//   and bottom.
struct GlassRecipe {
    double innerAmount = 0;
    double innerHeight = 0;
    double outerAmount = 0;
    double outerHeight = 0;
    double outerOpacity = 0;
    double outerDistance = -1; // where the outer bend starts to show

    double blurRadius = 0;
    std::array<double, 4> blurDistances{};
    std::array<double, 4> blurOpacities{};

    double fillRadius = 0;
    double fillDarken = 0;
    double fillLighten = 0;
    double fillNormal = 0;

    double faceWhite = 1;
    double faceBlack = 0;
    double faceSaturation = 1;
    QColor faceFill = Qt::transparent;
    double faceOpacity = 1;
    double faceMaxLuminance = 1;

    double bleed = 0; // reach and depth
    double bleedRadius = 0;
    double bleedOpacity = 0;
    double bleedWhite = 1;
    double bleedBlack = 0;
    double bleedSaturation = 1;
    bool bleedDarkens = false;

    double ringWidth = 0;
    double ringRadius = 1;
    double ringOffset = 0;
    double ringOpacity = 0;
    double ringMask = 1; // 1 keeps it inside the glass

    double shadowRadius = 0;
    QPointF shadowOffset;
    double shadowOpacity = 0;

    double rimAmount = 0;
    double rimSpread = 0; // radians
    double rimBias = 0;
    double rimHeight = 0;
    double rimOffset = 0;

    double highlightHeight = 1;
    double highlightSpread = 0;    // radians
    double highlightDiffusion = 8; // how much deeper the soft light reaches; 0 for none
    double highlightOpacity = 1;
    ColorMatrix highlightMatrix{};

    // Lenses, which have a height here, bend what is behind once more,
    // outwards, and split its colors. That of a slider only does while it forms.
    double lensAmount = 0;
    double lensHeight = 0;
    double aberrationAmount = 0;
    double aberrationHeight = 0;
    double aberrationAngle = 0;

    // How large the pixels of what is behind are, at least, in device
    // independent pixels. macOS takes it in less detail than the display has,
    // which softens even glass without blur.
    double sourcePixel = 1;

    // The glass while it appears: its optics grow from none at 0, so that it
    // seems to form out of what is behind instead of fading in.
    GlassRecipe formed(double progress) const;
    // The same glass with every length times `unit`.
    GlassRecipe scaled(double unit) const;
    // How far outside the glass anything is drawn.
    double margin() const;
};

struct GlassTraits {
    GlassMaterial::Material material = GlassMaterial::Regular;
    GlassMaterial::State state = GlassMaterial::Active;
    double shortSide = 0; // of the glass
    bool dark = false;
    double tint = 0;       // how opaque, from clear at 0 to tinted at 1
    double pixelRatio = 1; // of the display
};

GlassRecipe glassRecipe(const GlassTraits& traits);

} // namespace glass_ui
