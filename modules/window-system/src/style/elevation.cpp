// SPDX-License-Identifier: MIT
#include "elevation.hpp"
#include "rounded_path.hpp"
#include <window_system/ui_scale.hpp>

#include <QCache>
#include <QImage>
#include <QElapsedTimer>
#include <QPainter>
#include <QRegion>
#include <QString>
#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace window_system {
namespace {
constexpr int progressSteps = 32;
constexpr int cacheBudgetKiB = int(elevationImageBudgetBytes / 1024);

qreal mix(qreal from, qreal to, qreal progress) { return from + (to - from) * progress; }
ElevationLayer mix(const ElevationLayer& from, const ElevationLayer& to, qreal progress)
{
    return {mix(from.offset, to.offset, progress), mix(from.blur, to.blur, progress),
            mix(from.opacity, to.opacity, progress)};
}

struct Patch : ElevationBodyPatch {
    int cost() const { return std::max(1, int((image.sizeInBytes() + 1023) / 1024)); }
};

// The fill drawn above antialiases its own edge. Shadow and edge line must
// lie under all of those pixels at full strength: with a complementary edge
// both would cover a curve's pixels only partly, the background would show
// through, and the line would look thinner there than along straight edges.
constexpr qreal underlapPixels = 1.5;

// The path's coverage, grown (or shrunk) by `grow` logical pixels.
QImage mask(const QPainterPath& path, const QRectF& bounds, qreal ratio, qreal grow = 0)
{
    QImage result(QSize(qCeil(bounds.width() * ratio - 1e-6), qCeil(bounds.height() * ratio - 1e-6)), QImage::Format_ARGB32_Premultiplied);
    result.fill(Qt::transparent);
    QPainter painter(&result);
    painter.scale(ratio, ratio);
    painter.translate(-bounds.topLeft());
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillPath(path, Qt::white);
    if (grow != 0) {
        if (grow < 0) painter.setCompositionMode(QPainter::CompositionMode_DestinationOut);
        painter.strokePath(path, QPen(Qt::white, 2 * std::abs(grow), Qt::SolidLine, Qt::FlatCap, Qt::RoundJoin));
    }
    return result;
}

QVector<float> alpha(const QImage& image)
{
    QVector<float> result(image.width() * image.height());
    // Raw pointers: per-element QList access checks for sharing every time.
    float* output = result.data();
    for (int y = 0; y < image.height(); ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) *output++ = qAlpha(row[x]) / 255.0f;
    }
    return result;
}

QVector<float> gaussian(const QVector<float>& source, QSize size, qreal blur)
{
    if (blur <= 0.01) return source;
    const int extent = qCeil(blur);
    const qreal sigma = blur / 2;
    QVector<qreal> weights(2 * extent + 1);
    qreal total = 0;
    for (int index = -extent; index <= extent; ++index) {
        const qreal weight = std::exp(-qreal(index * index) / (2 * sigma * sigma));
        weights[index + extent] = weight;
        total += weight;
    }
    for (auto& weight : weights) weight /= total;
    QVector<float> horizontal(source.size()), result(source.size());
    struct Support { int begin = 0; int end = 0; };
    QVector<Support> support(size.height());
    int top = size.height(), bottom = 0;
    QVector<qreal> accumulated(size.width());
    for (int y = 0; y < size.height(); ++y) {
        const int row = y * size.width();
        int first = 0, last = size.width();
        while (first < last && source[row + first] == 0) ++first;
        while (last > first && source[row + last - 1] == 0) --last;
        if (first == last) continue;
        top = std::min(top, y); bottom = y + 1;
        const int left = std::max(0, first - extent), right = std::min(size.width(), last + extent);
        support[y] = {left, right};
        std::fill(accumulated.begin(), accumulated.end(), qreal(0));
        for (int tap = -extent; tap <= extent; ++tap) {
            const qreal weight = weights[tap + extent];
            const float* input = source.constData() + row;
            qreal* output = accumulated.data();
            const int begin = std::max(left, first - tap), end = std::min(right, last - tap);
            // Consecutive pixels share this coefficient. Keeping the pixel
            // loop innermost permits SIMD without changing coefficients,
            // accumulation precision, kernel extent or addition order.
            for (int x = begin; x < end; ++x) output[x] += input[x + tap] * weight;
        }
        float* blurredRow = horizontal.data() + row;
        for (int x = left; x < right; ++x) blurredRow[x] = float(accumulated[x]);
    }
    // Padding and the transparent corner bands have exactly zero support.
    // Skipping their zero products preserves the kernel and addition order.
    for (int y = std::max(0, top - extent); y < std::min(size.height(), bottom + extent); ++y) {
        std::fill(accumulated.begin(), accumulated.end(), qreal(0));
        for (int tap = std::max(-extent, top - y); tap <= std::min(extent, bottom - y - 1); ++tap) {
            const qreal weight = weights[tap + extent];
            const float* input = horizontal.constData() + (y + tap) * size.width();
            qreal* output = accumulated.data();
            const auto band = support[y + tap];
            for (int x = band.begin; x < band.end; ++x) output[x] += input[x] * weight;
        }
        float* resultRow = result.data() + y * size.width();
        for (int x = 0; x < size.width(); ++x) resultRow[x] = float(accumulated[x]);
    }
    return result;
}

// Where the fill hides everything below it.
QVector<float> coveredBy(const QPainterPath& path, const QRectF& bounds, qreal ratio)
{
    return alpha(mask(path, bounds, ratio, -underlapPixels / ratio));
}

// The one-pixel line around the path, reaching under the fill as well.
QVector<float> edgeLine(const QPainterPath& path, const QRectF& bounds, qreal ratio, const QVector<float>& covered)
{
    auto result = alpha(mask(path, bounds, ratio, 1));
    for (qsizetype index = 0; index < result.size(); ++index) result[index] = std::max(0.0f, result[index] - covered[index]);
    return result;
}

// The shadow the path casts, also below the path itself.
QVector<float> castShadow(const QPainterPath& path, const QRectF& bounds, qreal ratio,
                          const ElevationProfile& profile, const ElevationStyle& style)
{
    const QSize size(qCeil(bounds.width() * ratio - 1e-6), qCeil(bounds.height() * ratio - 1e-6));
    QVector<float> result(size.width() * size.height());
    if (path.isEmpty()) return result;
    const qreal influence = std::max(profile.key.blur + std::abs(profile.key.offset),
                                     profile.ambient.blur + std::abs(profile.ambient.offset));
    const int padding = qCeil(influence * ratio) + 1;
    const QRectF paddedBounds(bounds.topLeft() - QPointF(padding / ratio, padding / ratio),
                             QSizeF((size.width() + 2 * padding) / ratio,
                                    (size.height() + 2 * padding) / ratio));
    // A large body's edge crosses this local image. Keep convolution input
    // beyond its crop so the crop does not create an artificial shadow edge.
    const auto paddedMask = mask(path, paddedBounds, ratio);
    const auto paddedInside = alpha(paddedMask);
    for (const auto& layer : {profile.key, profile.ambient}) {
        if (layer.opacity <= 0) continue;
        const auto blurred = gaussian(paddedInside, paddedMask.size(), layer.blur * ratio);
        const qreal opacity = std::min(qreal(0.5), layer.opacity * style.shadowMultiplier);
        // The offset is vertical: each output row interpolates the same two
        // blurred rows by the same fraction.
        const int width = size.width(), stride = paddedMask.width(), rows = paddedMask.height();
        float* shadow = result.data();
        for (int y = 0; y < size.height(); ++y) {
            const qreal position = y + padding - layer.offset * ratio;
            const int first = qFloor(position);
            const qreal fraction = position - first;
            const float* upper = first >= 0 && first < rows ? blurred.constData() + first * stride + padding : nullptr;
            const float* lower = first + 1 >= 0 && first + 1 < rows ? blurred.constData() + (first + 1) * stride + padding : nullptr;
            float* output = shadow + y * width;
            for (int x = 0; x < width; ++x) {
                const qreal a = upper ? upper[x] : 0, b = lower ? lower[x] : 0;
                const qreal added = mix(a, b, fraction) * opacity;
                output[x] = float(1 - (1 - output[x]) * (1 - added));
            }
        }
    }
    return result;
}

QRgb colored(qreal shadow, qreal edge, const ElevationStyle& style)
{
    const qreal a = shadow * style.shadow.alphaF();
    const qreal b = edge * style.edge.alphaF();
    const qreal total = b + a * (1 - b);
    const auto channel = [a, b](qreal lower, qreal upper) { return qRound(255 * (upper * b + lower * a * (1 - b))); };
    return qRgba(channel(style.shadow.redF(), style.edge.redF()), channel(style.shadow.greenF(), style.edge.greenF()),
                 channel(style.shadow.blueF(), style.edge.blueF()), qRound(255 * total));
}

QRgb missing(QRgb desired, QRgb existing)
{
    const qreal targetAlpha = qAlpha(desired) / 255.0, baseAlpha = qAlpha(existing) / 255.0;
    if (targetAlpha <= baseAlpha) return 0;
    qreal addedAlpha = (targetAlpha - baseAlpha) / (1 - baseAlpha);
    const std::array<int, 3> target{qRed(desired), qGreen(desired), qBlue(desired)};
    const std::array<int, 3> base{qRed(existing), qGreen(existing), qBlue(existing)};
    for (int index = 0; index < 3; ++index) {
        const qreal a = target[index] / 255.0, b = base[index] / 255.0;
        if (b > 0) addedAlpha = std::max(addedAlpha, 1 - a / b);
        if (b < 1) addedAlpha = std::max(addedAlpha, (a - b) / (1 - b));
    }
    addedAlpha = std::clamp(addedAlpha, qreal(0), qreal(1));
    const auto channel = [addedAlpha](int targetChannel, int baseChannel) {
        return std::clamp(qRound(targetChannel - baseChannel * (1 - addedAlpha)), 0, qRound(255 * addedAlpha));
    };
    return qRgba(channel(target[0], base[0]), channel(target[1], base[1]), channel(target[2], base[2]), qRound(255 * addedAlpha));
}

// Adds coordinates to a key. Written as text they took longer than the lookup.
void appendCoordinates(QString& key, std::initializer_list<qreal> values)
{
    for (const qreal value : values) {
        const auto steps = quint32(qRound(value * 1024));
        key += QChar(ushort(steps >> 16)); key += QChar(ushort(steps));
    }
}

QString keyFor(const ElevationProfile& profile, const ElevationStyle& style, qreal ratio)
{
    return QStringLiteral("%1,%2,%3,%4,%5,%6,%7,%8,%9,%10,%11")
        .arg(profile.key.offset).arg(profile.key.blur).arg(profile.key.opacity)
        .arg(profile.ambient.offset).arg(profile.ambient.blur).arg(profile.ambient.opacity)
        .arg(profile.edgeOpacity).arg(style.shadow.rgba()).arg(style.edge.rgba())
        .arg(style.shadowMultiplier).arg(ratio);
}

void highContrast(QPainter& painter, const QPainterPath& path, const ElevationStyle& style)
{
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(style.focused ? style.focusBorder : style.contrastBorder, style.focused ? 2 : 1));
    painter.drawPath(path);
}

// Images start and end on whole device pixels from the edges they surround.
// Off by a fraction, filtering would smear the one-pixel line.
qreal wholePixels(qreal length, qreal ratio) { return std::ceil(length * ratio - 1e-6) / ratio; }

// The anchor with its shoulders and `extent` around them.
QRectF anchorBounds(const SurfaceGeometry& geometry, qreal extent, qreal ratio)
{
    const auto path = geometry.anchorPath.boundingRect();
    const auto& anchor = geometry.anchor;
    const auto around = [extent, ratio](qreal overhang) { return wholePixels(std::ceil(overhang - 1e-6) + extent, ratio); };
    return anchor.adjusted(-around(anchor.left() - path.left()), -around(anchor.top() - path.top()),
                           around(path.right() - anchor.right()), around(path.bottom() - anchor.bottom()));
}

qreal anchorExtent(const ElevationProfile& body, const ElevationProfile& anchor)
{
    const auto a = elevationMargins(anchor), b = elevationMargins(body);
    return qCeil(std::max({a.left(), a.top(), a.bottom(), b.left(), b.top(), b.bottom()})) + 1;
}

// A run of image lines across one axis that no path feature reaches: the
// line at `at` repeats `count` more times in the full image. Along a tab's
// edge, and for a vertical tab also along its length, between its ends.
struct UniformRun {
    bool horizontal = true;
    int at = 0;
    int count = 0;
};

UniformRun uniformRun(const SurfaceGeometry& geometry, const QRectF& bounds, qreal ratio, qreal reach, bool horizontal)
{
    const auto along = [horizontal](QPointF point) { return horizontal ? point.x() : point.y(); };
    QVector<qreal> features;
    for (const auto* path : {&geometry.bodyPath, &geometry.anchorPath, &geometry.mergedPath})
        for (int index = 0; index < path->elementCount(); ++index) features.append(along(path->elementAt(index)));
    std::sort(features.begin(), features.end());
    const qreal start = horizontal ? bounds.left() : bounds.top();
    const int lines = qCeil((horizontal ? bounds.width() : bounds.height()) * ratio);
    // The same shape elsewhere differs in its last digits, not in its lines.
    constexpr qreal rounding = 1e-6;
    int first = 0, last = -1;
    for (qsizetype index = 0; index + 1 < features.size(); ++index) {
        // Line centers at least `reach` from the features on both sides.
        const int from = std::max(0, qCeil((features[index] + reach - start) * ratio - 0.5 - rounding));
        const int to = std::min(lines - 1, qFloor((features[index + 1] - reach - start) * ratio - 0.5 + rounding));
        if (to - from > last - first) { first = from; last = to; }
    }
    // Keep a uniform line on each side of the repeated one, for filtering.
    UniformRun run{horizontal, first + 1, last - first - 2};
    if (run.count < 4) return {};
    // Only straight segments along the edge may cross the removed lines.
    const qreal removedFrom = start + (run.at + 1) / ratio, removedTo = start + (run.at + 1 + run.count) / ratio;
    for (const auto* path : {&geometry.bodyPath, &geometry.anchorPath, &geometry.mergedPath}) {
        for (int index = 1; index < path->elementCount(); ++index) {
            const auto element = path->elementAt(index);
            if (element.isMoveTo()) continue;
            const QPointF previous = path->elementAt(index - 1);
            const bool crosses = std::min(along(previous), along(element)) < removedFrom
                && std::max(along(previous), along(element)) > removedTo;
            if (!crosses) continue;
            const bool straight = element.isLineTo() && (horizontal ? previous.y() == element.y : previous.x() == element.x);
            if (!straight) return {};
        }
    }
    return run;
}

// The geometry with the run's repeated lines removed: features beyond them
// move back by their length.
SurfaceGeometry withoutRun(const SurfaceGeometry& geometry, const QRectF& bounds, qreal ratio, const UniformRun& run)
{
    const bool horizontal = run.horizontal;
    const qreal cut = (horizontal ? bounds.left() : bounds.top()) + (run.at + 1) / ratio, length = run.count / ratio;
    const auto shift = [&](QPainterPath path) {
        for (int index = 0; index < path.elementCount(); ++index) {
            const auto element = path.elementAt(index);
            if (horizontal && element.x > cut) path.setElementPositionAt(index, element.x - length, element.y);
            else if (!horizontal && element.y > cut) path.setElementPositionAt(index, element.x, element.y - length);
        }
        return path;
    };
    auto result = geometry;
    result.bodyPath = shift(geometry.bodyPath);
    result.anchorPath = shift(geometry.anchorPath);
    result.mergedPath = shift(geometry.mergedPath);
    if (horizontal) {
        if (result.body.left() > cut) result.body.setLeft(result.body.left() - length);
        if (result.body.right() > cut) result.body.setRight(result.body.right() - length);
    } else {
        if (result.body.top() > cut) result.body.setTop(result.body.top() - length);
        if (result.body.bottom() > cut) result.body.setBottom(result.body.bottom() - length);
    }
    return result;
}

void anchorBorder(QPainter& painter, const SurfaceGeometry& geometry,
                  const ElevationStyle& style, const QRectF& clip)
{
    if (geometry.covered && geometry.coveredProgress >= 1) {
        auto borderClip = clip;
        const qreal width = style.focused ? 2 : 1;
        switch (geometry.edge) {
        case SurfaceEdge::Top: borderClip.setBottom(geometry.anchor.bottom() - width / 2); break;
        case SurfaceEdge::Bottom: borderClip.setTop(geometry.anchor.top() + width / 2); break;
        case SurfaceEdge::Left: borderClip.setRight(geometry.anchor.right() - width / 2); break;
        case SurfaceEdge::Right: borderClip.setLeft(geometry.anchor.left() + width / 2); break;
        }
        painter.setClipRect(borderClip, Qt::IntersectClip);
    }
    highContrast(painter, geometry.mergedPath, style);
}
} // namespace

ElevationProfile elevationProfile(ElevationLevel level)
{
    auto profile = [level]() -> ElevationProfile {
    switch (level) {
    case ElevationLevel::Flat: return {{}, {}, 0};
    case ElevationLevel::AnchorRest: return {{1, 2, 0.10}, {1, 3, 0.06}, 1};
    case ElevationLevel::AnchorRaised: return {{1, 3, 0.14}, {2, 5, 0.07}, 1};
    case ElevationLevel::BodyRest: return {{1, 3, 0.10}, {2, 8, 0.06}, 1};
    case ElevationLevel::BodyRaised: return {{2, 6, 0.14}, {4, 12, 0.08}, 1};
    case ElevationLevel::Lifted: return {{2, 4, 0.16}, {3, 6, 0.08}, 1};
    case ElevationLevel::RowsOverlay: return {{0, 8, 50.0 / 255}, {}, 0};
    case ElevationLevel::ColumnOverlay: return {{0, 2, 0.14}, {}, 0};
    }
    return {};
    }();
    for (auto* layer : {&profile.key, &profile.ambient}) { layer->offset = uiPixelsF(layer->offset); layer->blur = uiPixelsF(layer->blur); }
    return profile;
}

int elevationStep(qreal progress) { return qRound(std::clamp(progress, qreal(0), qreal(1)) * (progressSteps - 1)); }
qreal quantizedElevation(qreal progress) { return qreal(elevationStep(progress)) / (progressSteps - 1); }
ElevationProfile interpolateElevation(const ElevationProfile& from, const ElevationProfile& to, qreal progress)
{
    const qreal amount = quantizedElevation(progress);
    return {mix(from.key, to.key, amount), mix(from.ambient, to.ambient, amount), mix(from.edgeOpacity, to.edgeOpacity, amount)};
}

QMarginsF elevationMargins(const ElevationProfile& profile)
{
    qreal sides = profile.edgeOpacity > 0 ? 1 : 0, top = sides, bottom = sides;
    for (const auto& layer : {profile.key, profile.ambient}) {
        if (layer.opacity <= 0) continue;
        sides = std::max(sides, layer.blur);
        top = std::max(top, layer.blur - layer.offset);
        bottom = std::max(bottom, layer.blur + layer.offset);
    }
    return {sides, top, sides, bottom};
}

struct ElevationRenderer::Cache {
    QCache<QString, Patch> patches{cacheBudgetKiB};
    quint64 generatedImages = 0;
    qsizetype largestImageBytes = 0;
    qint64 generationNs = 0;
    void generated(const QImage& image, const QElapsedTimer& started)
    {
        generationNs += started.nsecsElapsed();
        ++generatedImages;
        largestImageBytes = std::max(largestImageBytes, image.sizeInBytes());
    }
};
ElevationRenderer::ElevationRenderer()
{
    // A window or group does not receive a separate shadow-cache budget.
    // Paint devices on one GUI thread reuse the same bounded cache, which
    // disappears when its last renderer is destroyed.
    static thread_local std::weak_ptr<Cache> shared;
    cache_ = shared.lock();
    if (!cache_) { cache_ = std::make_shared<Cache>(); shared = cache_; }
}
ElevationRenderer::~ElevationRenderer() = default;
void ElevationRenderer::clear() { cache_->patches.clear(); }
ElevationCacheStats ElevationRenderer::cacheStats() const
{
    return {int(cache_->patches.size()), qsizetype(cache_->patches.totalCost()) * 1024,
            cache_->generatedImages, cache_->largestImageBytes, cache_->generationNs};
}

void ElevationRenderer::paintBody(QPainter& painter, const QRectF& body, qreal radius,
                                  const ElevationProfile& elevation, const ElevationStyle& style,
                                  const QRectF& excluded)
{
    if (body.isEmpty()) return;
    if (elevation.edgeOpacity <= 0 && elevation.key.opacity <= 0 && elevation.ambient.opacity <= 0) return;
    radius = std::max(qreal(0), std::min({radius, body.width() / 2, body.height() / 2}));
    painter.save();
    if (!excluded.isEmpty()) {
        const auto margins = elevationMargins(elevation);
        QPainterPath surrounding, local;
        surrounding.addRect(body.marginsAdded(margins));
        local.addRect(excluded);
        painter.setClipPath(surrounding.subtracted(local), Qt::IntersectClip);
    }
    if (style.highContrast) {
        highContrast(painter, roundedRectangle(body, radius), style);
        painter.restore();
        return;
    }
    const auto patch = bodyPatch(radius, elevation, style, painter.device()->devicePixelRatioF());
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    for (const auto& quad : patch.quads(body, radius))
        painter.drawImage(quad.target, patch.image, quad.sourcePixels);
    painter.restore();
}

ElevationBodyPatch ElevationRenderer::bodyPatch(qreal radius, const ElevationProfile& elevation,
                                               const ElevationStyle& style, qreal ratio)
{
    const QString key = QStringLiteral("body:%1:%2:%3:").arg(radius)
        .arg(style.highContrast ? (style.focused ? 2 : 1) : 0)
        .arg(style.highContrast ? (style.focused ? style.focusBorder : style.contrastBorder).rgba() : 0)
        + keyFor(elevation, style, ratio);
    const Patch* patch = cache_->patches.object(key);
    std::unique_ptr<Patch> owned;
    if (!patch) {
        QElapsedTimer started; started.start();
        const auto margins = elevationMargins(elevation);
        const qreal spread = wholePixels(qCeil(std::max({margins.left(), margins.top(), margins.bottom()})) + 1, ratio);
        const qreal side = 2 * (wholePixels(cornerReach(radius), ratio) + spread) + wholePixels(1, ratio);
        const QRectF spriteBody(spread, spread, side, side);
        const QRectF bounds(0, 0, spriteBody.width() + 2 * spread, spriteBody.height() + 2 * spread);
        const auto path = roundedRectangle(spriteBody, radius);
        owned = std::make_unique<Patch>();
        owned->bounds = bounds; owned->bodyInset = spread; owned->devicePixelRatio = ratio;
        owned->image = QImage(QSize(qCeil(bounds.width() * ratio - 1e-6), qCeil(bounds.height() * ratio - 1e-6)), QImage::Format_ARGB32_Premultiplied);
        if (style.highContrast) {
            owned->image.fill(Qt::transparent);
            QPainter painter(&owned->image);
            painter.scale(ratio, ratio);
            highContrast(painter, path, style);
        } else {
            const auto shadow = castShadow(path, bounds, ratio, elevation, style);
            const auto covered = coveredBy(path, bounds, ratio), edge = edgeLine(path, bounds, ratio, covered);
            for (int y = 0; y < owned->image.height(); ++y) {
                auto* row = reinterpret_cast<QRgb*>(owned->image.scanLine(y));
                for (int x = 0; x < owned->image.width(); ++x) {
                    const int at = y * owned->image.width() + x;
                    row[x] = colored(shadow[at] * (1 - covered[at]), edge[at] * elevation.edgeOpacity, style);
                }
            }
        }
        patch = owned.get();
        cache_->generated(owned->image, started);
        if (owned->cost() <= cacheBudgetKiB) cache_->patches.insert(key, owned.release(), patch->cost());
    }
    return *patch;
}

QVector<ElevationPatchQuad> ElevationAnchorPatch::quads() const
{
    if (image.isNull() || bounds.isEmpty()) return {};
    const bool horizontal = axis == Qt::Horizontal;
    const int stored = horizontal ? image.width() : image.height();
    // Image lines per logical unit, as if the repeated lines were stored.
    const qreal along = (stored + stretch) / (horizontal ? bounds.width() : bounds.height());
    const qreal across = (horizontal ? image.height() / bounds.height() : image.width() / bounds.width());
    const qreal origin = horizontal ? bounds.left() : bounds.top();
    struct Piece { qreal from, to, sourceFrom, sourceTo; };
    QVector<Piece> pieces;
    if (!stretch) pieces.append({0, qreal(stored), 0, qreal(stored)});
    else {
        pieces.append({0, qreal(stretchAt), 0, qreal(stretchAt)});
        pieces.append({qreal(stretchAt), qreal(stretchAt + 1 + stretch), qreal(stretchAt), qreal(stretchAt + 1)});
        pieces.append({qreal(stretchAt + 1 + stretch), qreal(stored + stretch), qreal(stretchAt + 1), qreal(stored)});
    }
    QVector<ElevationPatchQuad> result;
    for (const auto& piece : pieces) {
        const QRectF target = horizontal
            ? QRectF(origin + piece.from / along, bounds.top(), (piece.to - piece.from) / along, bounds.height())
            : QRectF(bounds.left(), origin + piece.from / along, bounds.width(), (piece.to - piece.from) / along);
        const QRectF shown = target.intersected(clip);
        if (shown.isEmpty()) continue;
        // The source follows the shown part of the target linearly.
        const qreal scale = (piece.sourceTo - piece.sourceFrom) / (piece.to - piece.from) * along;
        const qreal begin = piece.sourceFrom + ((horizontal ? shown.left() : shown.top()) - (horizontal ? target.left() : target.top())) * scale;
        const qreal length = (horizontal ? shown.width() : shown.height()) * scale;
        const qreal crossBegin = ((horizontal ? shown.top() : shown.left()) - (horizontal ? bounds.top() : bounds.left())) * across;
        const qreal crossLength = (horizontal ? shown.height() : shown.width()) * across;
        result.append({shown, horizontal ? QRectF(begin, crossBegin, length, crossLength) : QRectF(crossBegin, begin, crossLength, length)});
    }
    return result;
}

std::array<ElevationPatchQuad, 8> ElevationBodyPatch::quads(const QRectF& body, qreal radius) const
{
    const qreal ratio = devicePixelRatio;
    const qreal margin = bodyInset;
    const qreal sourceEdge = wholePixels(cornerReach(radius), ratio) + margin;
    const qreal edge = std::min({sourceEdge, body.width() / 2, body.height() / 2});
    const std::array<qreal, 4> sx{0, margin + sourceEdge, bounds.width() - margin - sourceEdge, bounds.width()};
    const std::array<qreal, 4> sy{0, margin + sourceEdge, bounds.height() - margin - sourceEdge, bounds.height()};
    const std::array<qreal, 4> dx{body.left() - margin, body.left() + edge, body.right() - edge, body.right() + margin};
    const std::array<qreal, 4> dy{body.top() - margin, body.top() + edge, body.bottom() - edge, body.bottom() + margin};
    std::array<ElevationPatchQuad, 8> result;
    int at = 0;
    for (int y = 0; y < 3; ++y) for (int x = 0; x < 3; ++x) {
        if (x == 1 && y == 1) continue;
        result[at++] = {QRectF(dx[x], dy[y], dx[x + 1] - dx[x], dy[y + 1] - dy[y]),
                       QRectF(sx[x] * ratio, sy[y] * ratio, (sx[x + 1] - sx[x]) * ratio, (sy[y + 1] - sy[y]) * ratio)};
    }
    return result;
}

void ElevationRenderer::paintAnchor(QPainter& painter, const SurfaceGeometry& geometry,
                                    const ElevationProfile& bodyElevation, const ElevationProfile& anchorElevation,
                                    const ElevationStyle& style, bool incremental)
{
    if (geometry.anchorPath.isEmpty() || (geometry.compact && anchorElevation.key.opacity <= 0)) return;
    if (style.highContrast) {
        const qreal extent = anchorExtent(bodyElevation, anchorElevation);
        const auto clip = surfaceShadowClip(geometry, extent);
        painter.save(); painter.setClipRect(clip, Qt::IntersectClip);
        anchorBorder(painter, geometry, style, clip);
        painter.restore();
        return;
    }
    const auto patch = anchorPatch(geometry, bodyElevation, anchorElevation, style,
                                   painter.device()->devicePixelRatioF(), incremental);
    painter.save(); painter.setClipRect(patch.clip, Qt::IntersectClip);
    for (const auto& quad : patch.quads()) painter.drawImage(quad.target, patch.image, quad.sourcePixels);
    painter.restore();
}

ElevationAnchorPatch ElevationRenderer::anchorPatch(const SurfaceGeometry& placed,
    const ElevationProfile& bodyElevation, const ElevationProfile& anchorElevation,
    const ElevationStyle& style, qreal ratio, bool incremental)
{
    if (placed.anchorPath.isEmpty() || (placed.compact && anchorElevation.key.opacity <= 0)) return {};
    const qreal extent = anchorExtent(bodyElevation, anchorElevation);
    const QRectF placedBounds = anchorBounds(placed, extent, ratio);
    const QRectF clip = surfaceShadowClip(placed, extent);
    // Rasterize the anchor without its middle, where every line is the same;
    // its length then does not change the image. The blur and the edge
    // contour reach no farther than extent + 2.
    UniformRun run;
    if (!style.highContrast) {
        const auto columns = uniformRun(placed, placedBounds, ratio, extent + 2, true);
        const auto rows = uniformRun(placed, placedBounds, ratio, extent + 2, false);
        run = columns.count >= rows.count ? columns : rows;
    }
    const bool horizontal = run.horizontal;
    const SurfaceGeometry geometry = run.count ? withoutRun(placed, placedBounds, ratio, run) : placed;
    QRectF bounds = placedBounds;
    if (horizontal) bounds.setWidth(bounds.width() - run.count / ratio);
    else bounds.setHeight(bounds.height() - run.count / ratio);
    const QPointF origin = bounds.topLeft();
    const auto localPath = geometry.anchorPath.translated(-origin);
    QString key = QStringLiteral("anchor:%1:%2:%3:%4:").arg(incremental).arg(geometry.joined).arg(geometry.covered).arg(geometry.compact)
        + keyFor(bodyElevation, style, ratio) + QLatin1Char(':') + keyFor(anchorElevation, style, ratio);
    if (style.highContrast) key += QStringLiteral(":contrast:%1:%2:%3:%4")
        .arg(style.focused).arg((style.focused ? style.focusBorder : style.contrastBorder).rgba())
        .arg(geometry.covered && geometry.coveredProgress >= 1).arg(int(geometry.edge));
    // Remote body corners cannot influence this small raster. Normalize
    // them out of the key so sliding an anchor along a straight body edge
    // reuses its sprite instead of blurring on every pointer move.
    QRectF localBody = geometry.body.isEmpty() ? QRectF{} : geometry.body.translated(-origin);
    if (!geometry.body.isEmpty()) {
        const qreal reach = cornerReach(geometry.bodyRadius);
        if (localBody.left() + reach < -extent) localBody.setLeft(-extent - reach - 1);
        if (localBody.right() - reach > bounds.width() + extent)
            localBody.setRight(bounds.width() + extent + reach + 1);
        if (localBody.top() + reach < -extent) localBody.setTop(-extent - reach - 1);
        if (localBody.bottom() - reach > bounds.height() + extent)
            localBody.setBottom(bounds.height() + extent + reach + 1);
    }
    for (const auto& rect : {localBody, bounds.translated(-origin)})
        appendCoordinates(key, {rect.x(), rect.y(), rect.width(), rect.height()});
    appendCoordinates(key, {geometry.bodyRadius});
    for (int index = 0; index < localPath.elementCount(); ++index) {
        const auto element = localPath.elementAt(index);
        appendCoordinates(key, {qreal(element.type), element.x, element.y});
    }
    const Patch* patch = cache_->patches.object(key);
    std::unique_ptr<Patch> owned;
    if (!patch) {
        QElapsedTimer started; started.start();
        owned = std::make_unique<Patch>();
        owned->bounds = bounds.translated(-origin);
        owned->image = QImage(QSize(qCeil(bounds.width() * ratio - 1e-6), qCeil(bounds.height() * ratio - 1e-6)), QImage::Format_ARGB32_Premultiplied);
        if (style.highContrast) {
            owned->image.fill(Qt::transparent);
            QPainter painter(&owned->image);
            painter.scale(ratio, ratio); painter.translate(-origin);
            anchorBorder(painter, geometry, style, clip);
        } else {
            const auto bodyShadow = castShadow(geometry.bodyPath, bounds, ratio, bodyElevation, style);
            const auto anchorShadow = castShadow(geometry.anchorPath, bounds, ratio, anchorElevation, style);
            const auto mergedCovered = coveredBy(geometry.mergedPath, bounds, ratio);
            const auto mergedEdge = edgeLine(geometry.mergedPath, bounds, ratio, mergedCovered);
            QVector<float> bodyCovered, bodyEdge;
            if (incremental) {
                bodyCovered = coveredBy(geometry.bodyPath, bounds, ratio);
                bodyEdge = edgeLine(geometry.bodyPath, bounds, ratio, bodyCovered);
            }
            for (int y = 0; y < owned->image.height(); ++y) {
                auto* row = reinterpret_cast<QRgb*>(owned->image.scanLine(y));
                for (int x = 0; x < owned->image.width(); ++x) {
                    const int at = y * owned->image.width() + x;
                    const qreal shadow = std::max(bodyShadow[at], anchorShadow[at]) * (1 - mergedCovered[at]);
                    const qreal edge = mergedEdge[at] * std::max(bodyElevation.edgeOpacity, anchorElevation.edgeOpacity);
                    const QRgb desired = colored(shadow, edge, style);
                    row[x] = incremental ? missing(desired, colored(bodyShadow[at] * (1 - bodyCovered[at]), bodyEdge[at] * bodyElevation.edgeOpacity, style)) : desired;
                }
            }
        }
        patch = owned.get();
        cache_->generated(owned->image, started);
        if (owned->cost() <= cacheBudgetKiB) cache_->patches.insert(key, owned.release(), patch->cost());
    }
    return {patch->image, placedBounds, clip, horizontal ? Qt::Horizontal : Qt::Vertical, run.at, run.count};
}

QImage ElevationRenderer::outsideCorner(const SurfaceGeometry& geometry, const QRectF& area,
    const ElevationProfile& bodyElevation, const ElevationProfile& anchorElevation,
    const ElevationStyle& style, qreal ratio, const QColor& background)
{
    // Only what is near the corner matters, whatever the size of the body.
    const qreal extent = anchorExtent(bodyElevation, anchorElevation);
    QString key = QStringLiteral("corner:%1:%2:%3:%4:%5:%6:").arg(qRound(area.width() * ratio)).arg(qRound(area.height() * ratio)).arg(background.rgba())
        .arg(style.highContrast).arg(style.focused).arg((style.focused ? style.focusBorder : style.contrastBorder).rgba())
        + keyFor(bodyElevation, style, ratio) + QLatin1Char(':') + keyFor(anchorElevation, style, ratio);
    const auto near = [&](qreal value, qreal from, qreal to) { return std::clamp(value - from, -4 * extent, to - from + 4 * extent); };
    for (const auto* path : {&geometry.bodyPath, &geometry.anchorPath, &geometry.mergedPath}) {
        key += QLatin1Char('|');
        for (int index = 0; index < path->elementCount(); ++index) {
            const auto element = path->elementAt(index);
            appendCoordinates(key, {qreal(element.type), near(element.x, area.left(), area.right()),
                                    near(element.y, area.top(), area.bottom())});
        }
    }
    if (const auto* cached = cache_->patches.object(key)) return cached->image;
    QElapsedTimer started; started.start();
    auto owned = std::make_unique<Patch>();
    QImage image(QSize(qRound(area.width() * ratio), qRound(area.height() * ratio)), QImage::Format_ARGB32_Premultiplied);
    image.fill(background);
    if (style.highContrast) {
        QPainter painter(&image);
        painter.scale(ratio, ratio); painter.translate(-area.topLeft());
        highContrast(painter, geometry.mergedPath, style);
    } else {
        const auto body = castShadow(geometry.bodyPath, area, ratio, bodyElevation, style);
        const auto anchor = castShadow(geometry.anchorPath, area, ratio, anchorElevation, style);
        const auto line = edgeLine(geometry.mergedPath, area, ratio, coveredBy(geometry.mergedPath, area, ratio));
        const qreal edgeOpacity = std::max(bodyElevation.edgeOpacity, anchorElevation.edgeOpacity);
        QImage shadow(image.size(), QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < shadow.height(); ++y) {
            auto* row = reinterpret_cast<QRgb*>(shadow.scanLine(y));
            for (int x = 0; x < shadow.width(); ++x) {
                const int at = y * shadow.width() + x;
                row[x] = colored(std::max(body[at], anchor[at]), line[at] * edgeOpacity, style);
            }
        }
        QPainter(&image).drawImage(0, 0, shadow);
    }
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(ratio, ratio); painter.translate(-area.topLeft());
    painter.setCompositionMode(QPainter::CompositionMode_DestinationOut);
    painter.fillPath(geometry.mergedPath, Qt::white);
    painter.end();
    owned->image = image;
    cache_->generated(image, started);
    const int cost = owned->cost();
    if (cost <= cacheBudgetKiB) cache_->patches.insert(key, owned.release(), cost);
    return image;
}

void ElevationRenderer::paintAnchors(QPainter& painter, const QVector<ElevatedAnchor>& anchors,
                                      const ElevationProfile& bodyElevation, const ElevationStyle& style)
{
    if (anchors.isEmpty()) return;
    if (anchors.size() == 1) {
        paintAnchor(painter, anchors.front().geometry, bodyElevation, anchors.front().elevation, style);
        return;
    }
    for (const auto& patch : anchorPatches(anchors, bodyElevation, style, painter.device()->devicePixelRatioF())) {
        painter.save(); painter.setClipRect(patch.clip, Qt::IntersectClip);
        painter.drawImage(patch.bounds.topLeft(), patch.image); painter.restore();
    }
}

QVector<ElevationAnchorPatch> ElevationRenderer::anchorPatches(const QVector<ElevatedAnchor>& anchors,
    const ElevationProfile& bodyElevation, const ElevationStyle& style, qreal ratio)
{
    if (anchors.isEmpty()) return {};
    if (anchors.size() == 1)
        return {anchorPatch(anchors.front().geometry, bodyElevation, anchors.front().elevation, style, ratio)};
    QVector<ElevationAnchorPatch> patches;
    // Several simultaneously elevated anchors may cast nearby shadows.
    // Their local patches both contain the same body shadow: source-over
    // would darken it twice. Merge only their disjoint local regions by max.
    QRegion regions;
    QVector<QRect> bounds;
    const auto bodyMargins = elevationMargins(bodyElevation);
    for (const auto& anchor : anchors) {
        const auto margins = elevationMargins(anchor.elevation);
        const qreal extent = qCeil(std::max({margins.left(), margins.top(), margins.bottom(),
            bodyMargins.left(), bodyMargins.top(), bodyMargins.bottom()})) + 1;
        const QRect area = surfaceShadowClip(anchor.geometry, extent).toAlignedRect();
        bounds.append(area); regions |= area;
    }
    for (const QRect& band : regions) {
        const QSize pixels(qCeil(band.width() * ratio), qCeil(band.height() * ratio));
        QImage merged(pixels, QImage::Format_ARGB32_Premultiplied);
        merged.fill(Qt::transparent); merged.setDevicePixelRatio(ratio);
        QImage layer(pixels, QImage::Format_ARGB32_Premultiplied);
        layer.setDevicePixelRatio(ratio);
        for (int index = 0; index < anchors.size(); ++index) {
            if (!bounds.at(index).intersects(band)) continue;
            layer.fill(Qt::transparent);
            QPainter local(&layer); local.translate(-band.topLeft());
            paintAnchor(local, anchors.at(index).geometry, bodyElevation, anchors.at(index).elevation, style);
            local.end();
            for (int y = 0; y < pixels.height(); ++y) {
                auto* output = reinterpret_cast<QRgb*>(merged.scanLine(y));
                const auto* input = reinterpret_cast<const QRgb*>(layer.constScanLine(y));
                for (int x = 0; x < pixels.width(); ++x)
                    if (qAlpha(input[x]) > qAlpha(output[x])) output[x] = input[x];
            }
        }
        const QRectF naturalBounds(QPointF(band.topLeft()), QSizeF(pixels) / ratio);
        patches.append({std::move(merged), naturalBounds, QRectF(band)});
    }
    return patches;
}

void ElevationRenderer::paintOverlayBand(QPainter& painter, const QRect& band, bool above,
                                          const ElevationStyle& style, qreal progress)
{
    if (band.isEmpty() || progress <= 0 || style.highContrast) return;
    QLinearGradient shade(above ? band.bottomLeft() : band.topLeft(), above ? band.topLeft() : band.bottomLeft());
    auto edge = style.shadow;
    edge.setAlphaF(edge.alphaF() * elevationProfile(ElevationLevel::RowsOverlay).key.opacity * std::clamp(progress, qreal(0), qreal(1)));
    auto clear = edge; clear.setAlpha(0);
    shade.setColorAt(0, edge); shade.setColorAt(1, clear);
    painter.fillRect(band, shade);
}

std::optional<QLinearGradient> anchorCoverageGradient(const SurfaceGeometry& geometry,
    const ElevationStyle& style, qreal progress)
{
    if (!geometry.covered || style.highContrast || progress <= 0
        || (geometry.edge != SurfaceEdge::Top && geometry.edge != SurfaceEdge::Bottom)) return {};
    const bool upperCover = geometry.edge == SurfaceEdge::Bottom;
    const qreal depth = upperCover ? 3 : 2;
    const qreal opacity = (upperCover ? 0.10 : 0.05) * style.shadowMultiplier * geometry.coveredProgress
        * std::clamp(progress, qreal(0), qreal(1));
    const auto& rect = geometry.anchor;
    const QPointF start(rect.center().x(), upperCover ? rect.top() : rect.bottom());
    const QPointF end = start + QPointF(0, upperCover ? depth : -depth);
    QLinearGradient gradient(start, end);
    for (int step = 0; step <= progressSteps; ++step) {
        const qreal distance = qreal(step) / progressSteps;
        QColor color = style.shadow;
        color.setAlphaF(step == progressSteps ? 0 : std::min(qreal(0.5), opacity * std::exp(-8 * distance * distance)));
        gradient.setColorAt(distance, color);
    }
    return gradient;
}

void ElevationRenderer::paintCoverage(QPainter& painter, const SurfaceGeometry& geometry,
                                      const ElevationStyle& style, qreal progress)
{
    const auto gradient = anchorCoverageGradient(geometry, style, progress);
    if (!gradient) return;
    painter.save(); painter.setClipPath(geometry.anchorPath, Qt::IntersectClip);
    painter.fillRect(geometry.anchor, *gradient); painter.restore();
}

} // namespace window_system
