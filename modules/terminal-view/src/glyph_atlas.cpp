#include "glyph_atlas.hpp"

#include "box_glyphs.hpp"

#include <QFontMetricsF>
#include <QPainter>
#include <QQuickWindow>
#include <QTextLayout>
#include <algorithm>
#include <cmath>
#include <rhi/qrhi.h>

namespace terminal_view::detail {
namespace {

// Four megabytes hold some three thousand characters, more than most sessions
// ever show. It grows for others until the largest size.
constexpr int initialSize = 1024;
constexpr int largestSize = 4096;
constexpr int gap = 1;

// One paint device per ratio, so that a font's point size becomes the same
// number of pixels as elsewhere in the interface.
QImage canvas(const QSize& size)
{
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    constexpr qreal dotsPerMeter = 96 / 0.0254;
    image.setDotsPerMeterX(qRound(dotsPerMeter));
    image.setDotsPerMeterY(qRound(dotsPerMeter));
    image.fill(Qt::transparent);
    return image;
}

QFont scaled(QFont font, qreal factor)
{
    if (font.pixelSize() > 0)
        font.setPointSizeF(font.pixelSize() * 72.0 / 96.0 * factor);
    else
        font.setPointSizeF(font.pointSizeF() * factor);
    return font;
}

QRect visiblePixels(const QImage& image)
{
    QRect area;
    for (int y = 0; y < image.height(); ++y) {
        const auto* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        const auto* end = line + image.width();
        const auto* first = std::find_if(line, end, [](QRgb pixel) { return pixel != 0; });
        if (first == end)
            continue;
        const auto* last = end - 1;
        while (*last == 0)
            --last;
        area |= QRect(QPoint(int(first - line), y), QPoint(int(last - line), y));
    }
    return area;
}

bool isColored(const QImage& image, const QRect& area)
{
    for (int y = area.top(); y <= area.bottom(); ++y) {
        const auto* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = area.left(); x <= area.right(); ++x) {
            const QRgb pixel = line[x];
            // White text leaves the same value in every channel.
            if (qRed(pixel) != qAlpha(pixel) || qGreen(pixel) != qAlpha(pixel) || qBlue(pixel) != qAlpha(pixel))
                return true;
        }
    }
    return false;
}

void drawText(QImage& image, const GlyphAtlas::Face& face, const QString& text, int style, int width, int margin)
{
    const bool wide = width > face.metrics.width;
    QFont font = scaled(face.font, face.devicePixelRatio);
    font.setBold(font.bold() || style & GlyphAtlas::Bold);
    font.setItalic(font.italic() || style & GlyphAtlas::Italic);
    const auto layOut = [&](QTextLayout& layout) {
        QTextOption option;
        option.setWrapMode(QTextOption::NoWrap);
        layout.setTextOption(option);
        layout.beginLayout();
        QTextLine line = layout.createLine();
        layout.endLayout();
        return line;
    };
    auto layout = std::make_unique<QTextLayout>(text, font, &image);
    QTextLine line = layOut(*layout);
    qreal advance = line.naturalTextWidth();
    if (wide && advance > width) {
        // Emoji of a substituted font are often wider than two cells.
        font.setPointSizeF(font.pointSizeF() * width / advance);
        layout = std::make_unique<QTextLayout>(text, font, &image);
        line = layOut(*layout);
        advance = line.naturalTextWidth();
    }
    // Characters from other fonts are narrower than their cells.
    const qreal x = margin + (wide ? std::floor(std::max<qreal>(width - advance, 0) / 2) : 0);
    {
        QPainter painter(&image);
        painter.setPen(Qt::white);
        layout->draw(&painter, QPointF(x, face.metrics.baseline - line.ascent()));
    }
}

} // namespace

CellMetrics cellMetrics(const QFont& font, qreal devicePixelRatio)
{
    QImage device = canvas({1, 1});
    const QFontMetricsF metrics(scaled(font, devicePixelRatio), &device);
    CellMetrics cell;
    cell.width = std::max(1, qRound(metrics.horizontalAdvance(QLatin1Char('0'))));
    cell.height = std::max(1, qCeil(metrics.ascent() + metrics.descent() + std::max<qreal>(metrics.leading(), 0)));
    cell.baseline = qRound(metrics.ascent() + std::max<qreal>(metrics.leading(), 0) / 2);
    cell.lineWidth = std::max(1, qRound(metrics.lineWidth()));
    cell.underline = std::min(cell.baseline + std::max(1, qRound(metrics.underlinePos())),
                              cell.height - cell.lineWidth);
    cell.strikeOut = cell.baseline - qRound(metrics.strikeOutPos());
    return cell;
}

std::shared_ptr<GlyphAtlas> GlyphAtlas::forWindow(QQuickWindow* window)
{
    // Render threads of different windows never synchronize at the same time,
    // since each does so while it blocks the interface thread.
    static QHash<QQuickWindow*, std::weak_ptr<GlyphAtlas>> atlases;
    atlases.removeIf([](const auto& entry) { return entry.value().expired(); });
    std::shared_ptr<GlyphAtlas> atlas = atlases.value(window).lock();
    if (!atlas || atlas->full()) {
        atlas.reset(new GlyphAtlas);
        atlases.insert(window, atlas);
    }
    return atlas;
}

GlyphAtlas::GlyphAtlas()
{
    setFiltering(QSGTexture::Nearest);
    image_ = canvas({initialSize, initialSize});
    changed_ = image_.rect();
    // The first pixel is the solid one; the shelf leaves it and a gap free.
    image_.setPixel(0, 0, 0xffffffff);
    shelfHeight_ = 1;
    shelfRight_ = 1 + gap;
}

GlyphAtlas::~GlyphAtlas() = default;

GlyphAtlas::Face GlyphAtlas::face(const QFont& font, qreal devicePixelRatio, bool builtinGlyphs)
{
    for (const auto& cache : faces_) {
        if (cache->face.font == font && cache->face.devicePixelRatio == devicePixelRatio
            && cache->face.builtinGlyphs == builtinGlyphs)
            return cache->face;
    }
    auto cache = std::make_unique<FaceCache>();
    cache->face = {font, devicePixelRatio, builtinGlyphs, cellMetrics(font, devicePixelRatio), int(faces_.size())};
    faces_.push_back(std::move(cache));
    return faces_.back()->face;
}

Glyph GlyphAtlas::glyph(const Face& face, char32_t character, int style, int columns)
{
    FaceCache& cache = *faces_[size_t(face.id)];
    if (character < 128) {
        Entry& entry = cache.common[character * 4 + size_t(style)];
        if (!entry.known) {
            const Glyph drawn = draw(face, QString(QChar(char16_t(character))), style, columns);
            entry = {drawn, true};
        }
        return entry.glyph;
    }
    const quint64 key = (quint64(character) << 8) | quint64(style << 4) | quint64(columns);
    if (const auto found = cache.characters.constFind(key); found != cache.characters.cend())
        return *found;
    const Glyph drawn = draw(face, QString::fromUcs4(&character, 1), style, columns);
    cache.characters.insert(key, drawn);
    return drawn;
}

Glyph GlyphAtlas::glyph(const Face& face, const QString& text, int style, int columns)
{
    FaceCache& cache = *faces_[size_t(face.id)];
    const std::pair key(text, (style << 4) | columns);
    if (const auto found = cache.clusters.constFind(key); found != cache.clusters.cend())
        return *found;
    const Glyph drawn = draw(face, text, style, columns);
    cache.clusters.insert(key, drawn);
    return drawn;
}

Glyph GlyphAtlas::draw(const Face& face, const QString& text, int style, int columns)
{
    // Slanted letters and symbols reach a little into the neighbouring cells.
    const int margin = face.metrics.width / 2;
    const int width = face.metrics.width * columns;
    QImage image = canvas({width + 2 * margin, face.metrics.height});

    if (const char32_t character = text.size() == 1 ? text.front().unicode() : 0;
        face.builtinGlyphs && drawsBoxGlyph(character)) {
        QPainter painter(&image);
        painter.translate(margin, 0);
        painter.setClipRect(0, 0, width, face.metrics.height);
        drawBoxGlyph(painter, character, face.metrics);
    } else {
        drawText(image, face, text, style, width, margin);
    }

    const QRect visible = visiblePixels(image);
    if (visible.isEmpty())
        return {};
    const auto place = this->place(visible.size());
    if (!place)
        return {};
    const QPoint target = *place;
    for (int y = 0; y < visible.height(); ++y) {
        const auto* from = reinterpret_cast<const QRgb*>(image.constScanLine(visible.top() + y)) + visible.left();
        auto* to = reinterpret_cast<QRgb*>(image_.scanLine(target.y() + y)) + target.x();
        std::copy_n(from, visible.width(), to);
    }
    const QRect source(target, visible.size());
    changed_ |= source;
    return {source, visible.topLeft() - QPoint(margin, 0), isColored(image, visible)};
}

std::optional<QPoint> GlyphAtlas::place(const QSize& size)
{
    const auto fits = [&] {
        if (shelfRight_ + size.width() > image_.width()) {
            shelfTop_ += shelfHeight_ + gap;
            shelfHeight_ = 0;
            shelfRight_ = 0;
        }
        return shelfTop_ + size.height() <= image_.height();
    };
    if (!full_ && !fits()) {
        full_ = image_.width() == largestSize;
        if (!full_) {
            // Places stay valid: the shader gets the size with every frame.
            const QImage previous = std::exchange(image_, canvas(image_.size() * 2));
            for (int y = 0; y < previous.height(); ++y)
                std::copy_n(reinterpret_cast<const QRgb*>(previous.constScanLine(y)), previous.width(),
                            reinterpret_cast<QRgb*>(image_.scanLine(y)));
            changed_ = image_.rect();
            fits();
        }
    }
    if (full_)
        return std::nullopt;
    const QPoint position(shelfRight_, shelfTop_);
    shelfRight_ += size.width() + gap;
    shelfHeight_ = std::max(shelfHeight_, size.height());
    return position;
}

qint64 GlyphAtlas::comparisonKey() const
{
    return qint64(this);
}

QRhiTexture* GlyphAtlas::rhiTexture() const
{
    return texture_.get();
}

void GlyphAtlas::commitTextureOperations(QRhi* rhi, QRhiResourceUpdateBatch* updates)
{
    if (!texture_ || texture_->pixelSize() != image_.size()) {
        // The frame being drawn may still use the smaller one.
        if (texture_)
            texture_.release()->deleteLater();
        texture_.reset(rhi->newTexture(QRhiTexture::BGRA8, image_.size()));
        texture_->create();
        changed_ = image_.rect();
    }
    if (changed_.isEmpty())
        return;
    QRhiTextureSubresourceUploadDescription upload(image_);
    upload.setSourceTopLeft(changed_.topLeft());
    upload.setSourceSize(changed_.size());
    upload.setDestinationTopLeft(changed_.topLeft());
    updates->uploadTexture(texture_.get(), QRhiTextureUploadDescription({0, 0, upload}));
    changed_ = {};
}

} // namespace terminal_view::detail
