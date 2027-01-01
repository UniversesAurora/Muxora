#include "cell_material.hpp"

#include <QSGMaterialShader>
#include <cstring>

namespace terminal_view::detail {
namespace {

class CellShader final : public QSGMaterialShader {
public:
    explicit CellShader(CellMaterial::Use use)
        : use_(use)
    {
        setFlag(UpdatesGraphicsPipelineState);
        setShaderFileName(VertexStage, QStringLiteral(":/terminal-view/shaders/cell.vert.qsb"));
        setShaderFileName(FragmentStage, QStringLiteral(":/terminal-view/shaders/cell.frag.qsb"));
    }

    bool updateUniformData(RenderState& state, QSGMaterial* material, QSGMaterial*) override
    {
        // Layout of Uniforms in cell.vert.
        char* data = state.uniformData()->data();
        if (state.isMatrixDirty())
            std::memcpy(data, state.combinedMatrix().constData(), 64);
        const QSize size = static_cast<CellMaterial*>(material)->atlas()->textureSize();
        const float atlasSize[2] = {float(size.width()), float(size.height())};
        std::memcpy(data + 64, atlasSize, sizeof(atlasSize));
        const float opacity = state.opacity();
        std::memcpy(data + 72, &opacity, sizeof(opacity));
        return true;
    }

    bool updateGraphicsPipelineState(RenderState&, GraphicsPipelineState* state, QSGMaterial*, QSGMaterial*) override
    {
        const bool draws = use_ == CellMaterial::Use::Draw;
        state->srcColor = draws ? GraphicsPipelineState::One : GraphicsPipelineState::Zero;
        state->dstColor = draws ? GraphicsPipelineState::OneMinusSrc1Color : GraphicsPipelineState::OneMinusSrcAlpha;
        return true;
    }

    void updateSampledImage(RenderState& state, int binding, QSGTexture** texture, QSGMaterial* material,
                            QSGMaterial*) override
    {
        if (binding != 1)
            return;
        GlyphAtlas* atlas = static_cast<CellMaterial*>(material)->atlas();
        atlas->commitTextureOperations(state.rhi(), state.resourceUpdateBatch());
        *texture = atlas;
    }

private:
    CellMaterial::Use use_;
};

} // namespace

const QSGGeometry::AttributeSet& cellAttributes()
{
    static const QSGGeometry::Attribute attributes[] = {
        QSGGeometry::Attribute::createWithAttributeType(0, 2, QSGGeometry::FloatType, QSGGeometry::PositionAttribute),
        QSGGeometry::Attribute::createWithAttributeType(1, 2, QSGGeometry::FloatType, QSGGeometry::TexCoordAttribute),
        QSGGeometry::Attribute::createWithAttributeType(2, 4, QSGGeometry::UnsignedByteType,
                                                        QSGGeometry::ColorAttribute),
    };
    static const QSGGeometry::AttributeSet set = {3, sizeof(CellVertex), attributes};
    return set;
}

CellMaterial::CellMaterial(std::shared_ptr<GlyphAtlas> atlas, Use use)
    : atlas_(std::move(atlas))
    , use_(use)
{
    setFlag(Blending);
}

QSGMaterialType* CellMaterial::type() const
{
    static QSGMaterialType types[2];
    return &types[int(use_)];
}

QSGMaterialShader* CellMaterial::createShader(QSGRendererInterface::RenderMode) const
{
    return new CellShader(use_);
}

int CellMaterial::compare(const QSGMaterial* other) const
{
    const auto* that = static_cast<const CellMaterial*>(other);
    return atlas_ == that->atlas_ ? 0 : atlas_ < that->atlas_ ? -1 : 1;
}

} // namespace terminal_view::detail
