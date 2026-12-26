// SPDX-License-Identifier: MIT
#include "glass_material.hpp"

#include <QSGMaterialShader>
#include <cmath>
#include <cstring>

namespace glass_ui {
namespace {

constexpr int matrixSize = 64;
static_assert(sizeof(GlassUniforms) == (36 + 2 * mostGlassShapes) * 16);

class GlassShader final : public QSGMaterialShader {
public:
    GlassShader()
    {
        setShaderFileName(VertexStage, QStringLiteral(":/glass-ui/shaders/glass.vert.qsb"));
        setShaderFileName(FragmentStage, QStringLiteral(":/glass-ui/shaders/glass.frag.qsb"));
    }

    bool updateUniformData(RenderState& state, QSGMaterial* material, QSGMaterial*) override
    {
        auto& uniforms = static_cast<GlassSurfaceMaterial*>(material)->uniforms;
        uniforms.detail.setZ(state.opacity());
        char* data = state.uniformData()->data();
        std::memcpy(data, state.combinedMatrix().constData(), matrixSize);
        std::memcpy(data + matrixSize, &uniforms, sizeof(uniforms));
        return true;
    }

    void updateSampledImage(RenderState&, int binding, QSGTexture** texture, QSGMaterial* material, QSGMaterial*) override
    {
        const auto* glass = static_cast<GlassSurfaceMaterial*>(material);
        // Without a field the shader does not read it, but something has to be there.
        *texture = binding == 1 ? glass->source : binding == 3 && glass->field ? glass->field : glass->levels;
    }
};

// The backdrop may be transparent, as the one of a knob that only has its
// track in it. What shows through there cannot be bent, but it still gets the
// tone of the face: this color over it does about the same.
QVector4D blankGlass(const GlassRecipe& glass, const QColor& tint)
{
    const double keep = 1 - glass.faceFill.alphaF();
    const double slope = std::lerp(1.0, keep * (glass.faceWhite - glass.faceBlack), glass.faceOpacity);
    std::array<double, 3> color;
    const std::array fills{glass.faceFill.redF(), glass.faceFill.greenF(), glass.faceFill.blueF()};
    double opacity = 1 - slope;
    for (size_t channel = 0; channel < 3; ++channel) {
        color[channel] = glass.faceOpacity * (keep * glass.faceBlack + (1 - keep) * fills[channel]);
        opacity = std::max(opacity, color[channel]);
    }
    const double share = tint.alphaF();
    const auto tinted = [&](size_t channel, double value) { return float(std::lerp(color[channel], value, share)); };
    return {tinted(0, tint.redF()), tinted(1, tint.greenF()), tinted(2, tint.blueF()), float(std::lerp(opacity, 1.0, share))};
}

float cosine(double angle) { return float(std::cos(angle)); }

} // namespace

GlassSurfaceMaterial::GlassSurfaceMaterial()
{
    setFlag(Blending);
    setFlag(NoBatching); // the shader works in the coordinates of the item
}

QSGMaterialType* GlassSurfaceMaterial::type() const
{
    static QSGMaterialType type;
    return &type;
}

QSGMaterialShader* GlassSurfaceMaterial::createShader(QSGRendererInterface::RenderMode) const
{
    return new GlassShader;
}

int GlassSurfaceMaterial::compare(const QSGMaterial* other) const
{
    return this == other ? 0 : this < other ? -1 : 1;
}

void GlassSurfaceMaterial::setLook(const GlassLook& look, double pixelRatio)
{
    dark_ = look.dark;
    const GlassRecipe& glass = look.recipe;
    const auto vector = [](double x, double y, double z, double w) { return QVector4D(float(x), float(y), float(z), float(w)); };
    const double sourcePixel = std::max(glass.sourcePixel, 1 / pixelRatio);
    uniforms.detail = vector(1 / sourcePixel, std::log2(sourcePixel), 1, glass.highlightOpacity);
    uniforms.refraction = vector(glass.innerAmount, glass.innerHeight, glass.outerAmount, glass.outerHeight);
    uniforms.outer = vector(glass.outerOpacity, glass.outerDistance, glass.blurRadius, glass.fillRadius);
    uniforms.blurDistances = vector(glass.blurDistances[0], glass.blurDistances[1], glass.blurDistances[2], glass.blurDistances[3]);
    uniforms.blurOpacities = vector(glass.blurOpacities[0], glass.blurOpacities[1], glass.blurOpacities[2], glass.blurOpacities[3]);
    uniforms.fill = vector(glass.fillDarken, glass.fillLighten, glass.fillNormal, glass.bleedOpacity > 0 ? 0.5 : 0);
    uniforms.face = toneMatrix(glass.faceWhite, glass.faceBlack, glass.faceSaturation, glass.faceFill);
    uniforms.faceStyle = vector(glass.faceOpacity, glass.faceMaxLuminance, std::cos(glass.aberrationAngle), std::sin(glass.aberrationAngle));
    uniforms.bleed = toneMatrix(glass.bleedWhite, glass.bleedBlack, glass.bleedSaturation);
    uniforms.bleedStyle = vector(glass.bleed, glass.bleedRadius / 2, glass.bleedOpacity, glass.bleedDarkens);
    uniforms.ring = vector(glass.ringWidth, glass.ringRadius, glass.ringOffset, glass.ringOpacity);
    uniforms.shadow = vector(glass.shadowOffset.x(), glass.shadowOffset.y(), glass.shadowRadius, glass.shadowOpacity);
    uniforms.rim = vector(glass.rimAmount, cosine(glass.rimSpread), glass.rimBias, glass.rimHeight);
    uniforms.rimStyle = vector(glass.rimOffset, glass.ringMask, glass.lensAmount, glass.lensHeight);
    uniforms.highlight = vector(glass.highlightHeight, cosine(glass.highlightSpread),
                                glass.highlightHeight * glass.highlightDiffusion, cosine(glass.highlightSpread * 0.65 * glass.highlightOpacity));
    // The highlight of macOS has 1.2 times the light of white. Without HDR too,
    // where it only ends at white.
    static const float gain = float(std::pow(1.2, 1 / 2.2));
    for (size_t row = 0; row < glass.highlightMatrix.size(); ++row) {
        for (size_t column = 0; column < glass.highlightMatrix[row].size(); ++column)
            uniforms.highlightMatrix[row][column] = glass.highlightMatrix[row][column] * gain;
    }
    const bool tinted = look.tint.alpha() > 0;
    uniforms.tint = tinted ? tintMatrix(look.tint, look.dark) : ColorMatrix{};
    uniforms.blank = blankGlass(glass, look.tint);
    const auto premultiplied = [&](const QColor& color) {
        const double alpha = color.alphaF();
        return vector(color.redF() * alpha, color.greenF() * alpha, color.blueF() * alpha, alpha);
    };
    uniforms.veil = premultiplied(look.veil);
    uniforms.ground = premultiplied(look.ground);
    uniforms.effects = vector(tinted ? look.tint.alphaF() : 0, glass.aberrationAmount, glass.aberrationHeight, 1);
}

void GlassSurfaceMaterial::setLight(const PressMotion::Light& light, const QMatrix4x4& toItem, int shape)
{
    for (size_t index = 0; index < light.glares.size(); ++index) {
        const PressMotion::Glare& glare = light.glares[index];
        const QPointF position = toItem.map(glare.position);
        uniforms.glares[index] = {float(position.x()), float(position.y()), float(glare.radius), float(glare.opacity)};
    }
    const float detail = uniforms.lightStyle.w();
    uniforms.lightStyle = {float(light.wide), float(shape), dark_ ? 4.0f : 5.0f / 3, detail};
}

} // namespace glass_ui
