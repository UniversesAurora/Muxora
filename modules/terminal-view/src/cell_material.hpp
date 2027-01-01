#pragma once

#include "glyph_atlas.hpp"

#include <QSGGeometry>
#include <QSGMaterial>

namespace terminal_view::detail {

struct CellVertex {
    float x, y;
    float u, v; // Atlas pixels.
    quint32 color; // Red in the lowest byte. The highest is zero for a coloured glyph.
};
[[nodiscard]] const QSGGeometry::AttributeSet& cellAttributes();

// Everything a terminal shows, in one material: areas of plain colour and
// characters all come from the atlas, so rows can be drawn in one go.
class CellMaterial final : public QSGMaterial {
public:
    enum class Use : quint8 {
        Draw,
        Fade, // Takes away what is below, as much as its opacity says. The colour does not matter.
    };
    explicit CellMaterial(std::shared_ptr<GlyphAtlas> atlas, Use use = Use::Draw);

    [[nodiscard]] QSGMaterialType* type() const override;
    [[nodiscard]] QSGMaterialShader* createShader(QSGRendererInterface::RenderMode mode) const override;
    [[nodiscard]] int compare(const QSGMaterial* other) const override;

    [[nodiscard]] GlyphAtlas* atlas() const { return atlas_.get(); }

private:
    std::shared_ptr<GlyphAtlas> atlas_;
    Use use_;
};

} // namespace terminal_view::detail
