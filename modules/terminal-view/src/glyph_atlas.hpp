#pragma once

#include <QFont>
#include <QHash>
#include <QImage>
#include <QPoint>
#include <QRect>
#include <QSGTexture>
#include <array>
#include <memory>
#include <optional>
#include <vector>

class QQuickWindow;
class QRhiTexture;

namespace terminal_view::detail {

// Size and place of text in a cell, in device pixels.
struct CellMetrics {
    int width = 1;
    int height = 1;
    int baseline = 1; // From the top of the cell.
    int underline = 1;
    int strikeOut = 1;
    int lineWidth = 1;

    friend bool operator==(const CellMetrics&, const CellMetrics&) = default;
};
[[nodiscard]] CellMetrics cellMetrics(const QFont& font, qreal devicePixelRatio);

// One drawn character, cut to its visible pixels.
struct Glyph {
    QRect source;  // In the atlas; empty when there is nothing to see.
    QPoint offset; // From the top left corner of the cell.
    bool colored = false;
};

// The characters drawn so far for one window, in one texture. Used on the
// render thread, while Qt synchronizes the window's items.
class GlyphAtlas final : public QSGTexture {
    Q_OBJECT

public:
    enum Style : quint8 { Regular = 0, Bold = 1, Italic = 2 };

    // A font at a scale: everything that changes how characters look.
    struct Face {
        QFont font;
        qreal devicePixelRatio = 1;
        bool builtinGlyphs = true; // Lines, blocks and the like are not taken from the font.
        CellMetrics metrics;
        int id = 0;
    };

    // The atlas shared by all terminals in a window. Another one once it is
    // full, while what was built from the full one still draws with that.
    [[nodiscard]] static std::shared_ptr<GlyphAtlas> forWindow(QQuickWindow* window);
    ~GlyphAtlas() override;

    [[nodiscard]] Face face(const QFont& font, qreal devicePixelRatio, bool builtinGlyphs = true);
    // columns is how many cells the text covers.
    [[nodiscard]] Glyph glyph(const Face& face, char32_t character, int style, int columns);
    [[nodiscard]] Glyph glyph(const Face& face, const QString& text, int style, int columns);
    // A pixel that is fully set, for areas of plain colour.
    [[nodiscard]] QPoint solid() const { return {0, 0}; }

    // Further characters are left out; what needs them moves to a new atlas.
    [[nodiscard]] bool full() const { return full_; }

    [[nodiscard]] qint64 comparisonKey() const override;
    [[nodiscard]] QRhiTexture* rhiTexture() const override;
    [[nodiscard]] QSize textureSize() const override { return image_.size(); }
    [[nodiscard]] bool hasAlphaChannel() const override { return true; }
    [[nodiscard]] bool hasMipmaps() const override { return false; }
    void commitTextureOperations(QRhi* rhi, QRhiResourceUpdateBatch* updates) override;

private:
    GlyphAtlas();
    [[nodiscard]] Glyph draw(const Face& face, const QString& text, int style, int columns);
    // Nothing when it is full.
    [[nodiscard]] std::optional<QPoint> place(const QSize& size);

    struct Entry {
        Glyph glyph;
        bool known = false;
    };
    struct FaceCache {
        Face face;
        // ASCII in four styles, which is nearly everything a terminal shows.
        std::array<Entry, 128 * 4> common;
        QHash<quint64, Glyph> characters;
        QHash<std::pair<QString, int>, Glyph> clusters;
    };

    QImage image_;
    QRect changed_;
    std::unique_ptr<QRhiTexture> texture_;
    std::vector<std::unique_ptr<FaceCache>> faces_;
    // Glyphs are placed in shelves, left to right and top to bottom.
    int shelfTop_ = 0;
    int shelfHeight_ = 0;
    int shelfRight_ = 0;
    bool full_ = false;
};

} // namespace terminal_view::detail
