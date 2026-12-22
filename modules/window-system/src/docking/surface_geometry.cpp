// SPDX-License-Identifier: MIT
#include "surface_geometry.hpp"
#include "style/rounded_path.hpp"

#include <QTransform>
#include <algorithm>
#include <cmath>

namespace window_system {
namespace {
QTransform toTop(SurfaceEdge edge)
{
    switch (edge) {
    case SurfaceEdge::Top: return {};
    case SurfaceEdge::Bottom: return QTransform(1, 0, 0, -1, 0, 0);
    case SurfaceEdge::Left: return QTransform(0, 1, 1, 0, 0, 0);
    case SurfaceEdge::Right: return QTransform(0, -1, 1, 0, 0, 0);
    }
    return {};
}

QPainterPath anchorOutline(const QRectF& rect, qreal outerRadius, qreal inwardRadius,
                           qreal leftShoulder, qreal rightShoulder,
                           qreal leftReach, qreal rightReach,
                           bool clippedLeft, bool clippedRight)
{
    const qreal left = rect.left(), right = rect.right();
    const qreal top = rect.top(), bottom = rect.bottom();
    const qreal radius = std::min({outerRadius, rect.width() / 2, rect.height() / 2});
    const qreal topLeft = clippedLeft ? 0 : radius;
    const qreal topRight = clippedRight ? 0 : radius;
    const qreal reach = cornerReach(radius, std::min(rect.width(), rect.height()) / 2);
    const qreal reachLeft = clippedLeft ? 0 : reach, reachRight = clippedRight ? 0 : reach;
    // While a label joins, its lower corners turn from round into shoulders:
    // positive is round, negative reaches outwards.
    struct Lower { qreal radius, along, up; };
    const auto lower = [&](bool clipped, qreal shoulder, qreal shoulderReach) -> Lower {
        const qreal turn = (clipped ? 0 : std::min(inwardRadius, radius)) - shoulder;
        const qreal room = turn > 0 ? rect.width() / 2 : shoulderReach;
        const qreal size = std::min(std::abs(turn), rect.height() / 2);
        const qreal extent = cornerReach(size, std::min(room, rect.height() / 2));
        return {size, turn > 0 ? extent : -extent, extent};
    };
    const auto lowerLeft = lower(clippedLeft, leftShoulder, leftReach), lowerRight = lower(clippedRight, rightShoulder, rightReach);
    QPainterPath path;
    path.moveTo(left + lowerLeft.along, bottom);
    cornerTo(path, {left, bottom}, {left, bottom - lowerLeft.up}, lowerLeft.radius, lowerLeft.up);
    path.lineTo(left, top + reachLeft);
    cornerTo(path, {left, top}, {left + reachLeft, top}, topLeft, reachLeft);
    path.lineTo(right - reachRight, top);
    cornerTo(path, {right, top}, {right, top + reachRight}, topRight, reachRight);
    path.lineTo(right, bottom - lowerRight.up);
    cornerTo(path, {right, bottom}, {right + -lowerRight.along, bottom}, lowerRight.radius, lowerRight.up);
    path.closeSubpath();
    return path;
}
qreal limitedBodyRadius(const SurfaceGeometryInput& input)
{
    return std::max(qreal(0), std::min({input.bodyRadius, input.body.width() / 2, input.body.height() / 2}));
}

QRectF visibleAnchor(const SurfaceGeometryInput& input)
{
    return input.visibleAnchor.isNull() ? input.anchor : input.anchor.intersected(input.visibleAnchor);
}
} // namespace

SurfaceAttachment surfaceAttachment(const SurfaceGeometryInput& input)
{
    SurfaceAttachment result;
    if (input.covered && !input.overlay && !input.compact) result.coveredProgress = std::clamp(input.coveredProgress, qreal(0), qreal(1));
    if (!input.adjacent || input.overlay || input.compact || result.coveredProgress >= 1 || input.body.isEmpty()) return result;
    const auto visible = visibleAnchor(input);
    if (visible.isEmpty()) return result;
    // The body's edge between its rounded corners is where an anchor joins.
    const qreal radius = limitedBodyRadius(input);
    const bool horizontal = input.edge == SurfaceEdge::Top || input.edge == SurfaceEdge::Bottom;
    const bool meets = horizontal
        ? std::min(visible.right(), input.body.right() - radius) > std::max(visible.left(), input.body.left() + radius)
        : std::min(visible.bottom(), input.body.bottom() - radius) > std::max(visible.top(), input.body.top() + radius);
    if (meets) result.joinProgress = std::clamp(input.joinProgress, qreal(0), qreal(1));
    return result;
}

SurfaceGeometry surfaceGeometry(const SurfaceGeometryInput& input)
{
    const auto attachment = surfaceAttachment(input);
    SurfaceGeometry result;
    result.body = input.body;
    result.bodyRadius = limitedBodyRadius(input);
    result.edge = input.edge;
    result.covered = input.covered && !input.overlay && !input.compact;
    result.coveredProgress = attachment.coveredProgress;
    result.compact = input.compact;
    if (!input.body.isEmpty()) result.bodyPath = roundedRectangle(input.body, result.bodyRadius);
    result.mergedPath = result.bodyPath;
    if (input.anchor.isEmpty()) return result;

    const auto transform = toTop(input.edge);
    const auto inverse = transform.inverted();
    const QRectF body = transform.mapRect(input.body);
    const QRectF original = transform.mapRect(input.anchor);
    const QRectF visible = transform.mapRect(visibleAnchor(input));
    if (visible.isEmpty()) return result;
    QRectF anchor = visible;
    const qreal start = std::max(visible.left(), body.left() + result.bodyRadius);
    const qreal end = std::min(visible.right(), body.right() - result.bodyRadius);
    result.joinProgress = attachment.joinProgress;
    result.joined = result.joinProgress > 0;
    result.joinStart = start;
    result.joinEnd = std::max(start, end);
    const bool clippedLeft = visible.left() > original.left() + 0.01;
    const bool clippedRight = visible.right() < original.right() - 0.01;
    const bool flushLeft = std::abs(visible.left() - body.left()) < 0.01;
    const bool flushRight = std::abs(visible.right() - body.right()) < 0.01;
    qreal leftShoulder = 0, rightShoulder = 0;
    qreal leftReach = 0, rightReach = 0; // How far each shoulder extends along the body.
    const qreal bodyReach = cornerReach(result.bodyRadius, std::min(body.width(), body.height()) / 2);
    // A flush side covers the body's rounded corner below it. Only that
    // corner: the other side still meets the body's edge with a shoulder.
    QPainterPath flushPieces;
    if (result.joined) {
        anchor.setBottom(visible.bottom() + (body.top() - visible.bottom()) * result.joinProgress);
        const qreal depth = visible.bottom() + (body.top() + bodyReach - visible.bottom()) * result.joinProgress;
        const qreal width = std::min(bodyReach, visible.width());
        if (flushLeft) flushPieces.addRect(QRectF(visible.left(), visible.top(), width, depth - visible.top()));
        if (flushRight) flushPieces.addRect(QRectF(visible.right() - width, visible.top(), width, depth - visible.top()));
        const qreal shoulder = input.shoulderRadius * result.joinProgress;
        if (!clippedLeft && visible.left() - shoulder >= body.left() + result.bodyRadius) {
            leftShoulder = shoulder;
            leftReach = cornerReach(shoulder, visible.left() - body.left() - bodyReach);
        }
        if (!clippedRight && visible.right() + shoulder <= body.right() - result.bodyRadius) {
            rightShoulder = shoulder;
            rightReach = cornerReach(shoulder, body.right() - bodyReach - visible.right());
        }
    }
    const qreal inward = input.anchorRadius * (1 - result.joinProgress) * (1 - result.coveredProgress);
    QPainterPath outline;
    if (input.compact) {
        // Tiles keep the same corners as their resting fill and
        // outline. Clipping cuts that shape; it never creates new corners.
        const qreal radius = std::min({input.anchorRadius, original.width() / 2, original.height() / 2});
        outline = roundedRectangle(original, radius);
        if (visible != original) {
            QPainterPath clip; clip.addRect(visible);
            outline = outline.intersected(clip);
        }
    } else {
        outline = anchorOutline(anchor, input.anchorRadius, inward, leftShoulder,
                                rightShoulder, leftReach, rightReach, clippedLeft, clippedRight);
    }
    QPainterPath cornerBridges;
    if (result.joined) {
        // Near a body's corner, turn the label's side into the body's side
        // with one tangent-continuous curve, rather than leaving a thin
        // background wedge between the two surfaces.
        const auto bridgeCorner = [&](bool left) {
            const qreal labelEdge = left ? visible.left() : visible.right();
            const qreal bodyEdge = left ? body.left() : body.right();
            const qreal distance = left ? labelEdge - bodyEdge : bodyEdge - labelEdge;
            if (distance <= 0.01 || distance >= result.bodyRadius) return;
            const qreal progress = result.joinProgress;
            const qreal bend = std::min(input.anchorRadius, visible.height() / 2) * progress;
            const qreal endX = labelEdge + (bodyEdge - labelEdge) * progress;
            const qreal endY = visible.bottom() + (body.top() + bodyReach - visible.bottom()) * progress;
            const qreal middle = (visible.bottom() - bend + endY) / 2;
            const qreal inner = left ? body.left() + bodyReach : body.right() - bodyReach;
            QPainterPath bridge;
            bridge.moveTo(labelEdge, visible.bottom() - bend);
            bridge.cubicTo(labelEdge, middle, endX, middle, endX, endY);
            bridge.lineTo(inner, endY);
            bridge.lineTo(inner, visible.bottom() - bend);
            bridge.closeSubpath();
            cornerBridges = cornerBridges.united(bridge);
        };
        if (!clippedLeft) bridgeCorner(true);
        if (!clippedRight) bridgeCorner(false);
    }
    if (result.joined && anchor.bottom() > visible.bottom()
        && (start > visible.left() || end < visible.right())) {
        // Approach a body's straight edge smoothly when its rounded corner
        // leaves no room for a shoulder. A rectangular extension crop would
        // punch a step into the first/last anchor's outside contour.
        const QRectF bounds = outline.boundingRect();
        const qreal leftTaper = !flushLeft && !clippedLeft && start > visible.left() && leftShoulder <= 0
            ? std::min(input.anchorRadius, start - visible.left()) * result.joinProgress : 0;
        const qreal rightTaper = !flushRight && !clippedRight && end < visible.right() && rightShoulder <= 0
            ? std::min(input.anchorRadius, visible.right() - end) * result.joinProgress : 0;
        const qreal leftTop = visible.bottom() - leftTaper;
        const qreal rightTop = visible.bottom() - rightTaper;
        QPainterPath allowed, extension;
        allowed.addRect(QRectF(bounds.left() - 1, bounds.top() - 1,
                               bounds.width() + 2, std::min(leftTop, rightTop) - bounds.top() + 1));
        const qreal extensionStart = flushLeft || leftShoulder > 0 ? visible.left() - leftReach : start;
        const qreal extensionEnd = flushRight || rightShoulder > 0 ? visible.right() + rightReach : end;
        extension.moveTo(bounds.left(), leftTop - 0.01);
        if (leftTaper > 0)
            extension.quadTo(visible.left(), anchor.bottom(), extensionStart, anchor.bottom());
        else {
            extension.lineTo(extensionStart, leftTop - 0.01);
            extension.lineTo(extensionStart, anchor.bottom());
        }
        extension.lineTo(extensionEnd, anchor.bottom());
        if (rightTaper > 0)
            extension.quadTo(visible.right(), anchor.bottom(), bounds.right(), rightTop - 0.01);
        else {
            extension.lineTo(extensionEnd, rightTop - 0.01);
            extension.lineTo(bounds.right(), rightTop - 0.01);
        }
        extension.lineTo(bounds.right(), std::min(leftTop, rightTop) - 0.01);
        extension.lineTo(bounds.left(), std::min(leftTop, rightTop) - 0.01);
        extension.closeSubpath();
        outline = outline.intersected(allowed.united(extension));
    }
    if (!flushPieces.isEmpty()) {
        // Below the anchor's rounded top, so its outer corners stay round.
        QPainterPath below;
        below.addRect(QRectF(visible.left(), visible.top() + input.anchorRadius, visible.width(), body.height() + visible.height()));
        outline = outline.united(flushPieces.intersected(below));
    }
    result.anchorPath = inverse.map(outline.united(cornerBridges));
    if (result.joined) {
        QPainterPath bodyRectangle;
        bodyRectangle.addRect(input.body);
        auto protectedCorners = bodyRectangle.subtracted(result.bodyPath);
        // An exactly aligned anchor turns this corner into an internal
        // junction. Let its fill meet the body's outer straight edge.
        QPainterPath flushCorners;
        if (flushLeft) flushCorners.addRect(QRectF(body.left(), body.top(), bodyReach, bodyReach));
        if (flushRight) flushCorners.addRect(QRectF(body.right() - bodyReach, body.top(), bodyReach, bodyReach));
        protectedCorners = protectedCorners.subtracted(inverse.map(flushCorners.united(cornerBridges)));
        result.anchorPath = result.anchorPath.subtracted(protectedCorners);
    }
    result.anchor = inverse.mapRect(anchor);
    if (result.joined && result.joinProgress >= 1) {
        // A tiny overlap removes a numerical seam when two filled paths
        // share exactly an edge. It lies entirely inside the larger surface.
        QPainterPath overlap;
        overlap.addRect(QRectF(start, body.top() - 0.01, end - start, 0.02));
        result.mergedPath = result.bodyPath.united(result.anchorPath).united(inverse.map(overlap));
    } else result.mergedPath = result.bodyPath.united(result.anchorPath);
    return result;
}

SurfaceGeometry translatedSurfaceGeometry(const SurfaceGeometry& geometry, QPointF offset)
{
    SurfaceGeometry result = geometry;
    result.body.translate(offset);
    result.anchor.translate(offset);
    result.bodyPath.translate(offset);
    result.anchorPath.translate(offset);
    result.mergedPath.translate(offset);
    const qreal axis = geometry.edge == SurfaceEdge::Top || geometry.edge == SurfaceEdge::Bottom ? offset.x() : offset.y();
    result.joinStart += axis;
    result.joinEnd += axis;
    return result;
}

QRectF surfaceShadowClip(const SurfaceGeometry& geometry, qreal extent)
{
    // Whole units from the anchor, so that clipped images keep their pixels.
    const auto path = geometry.anchorPath.boundingRect();
    const auto& anchor = geometry.anchor;
    const auto around = [extent](qreal overhang) { return std::ceil(overhang - 1e-6) + extent; };
    QRectF clip = anchor.adjusted(-around(anchor.left() - path.left()), -around(anchor.top() - path.top()),
                                  around(path.right() - anchor.right()), around(path.bottom() - anchor.bottom()));
    if (!geometry.covered || geometry.coveredProgress <= 0) return clip;
    const qreal outside = extent * (1 - geometry.coveredProgress);
    switch (geometry.edge) {
    case SurfaceEdge::Top: clip.setBottom(geometry.anchor.bottom() + outside); break;
    case SurfaceEdge::Bottom: clip.setTop(geometry.anchor.top() - outside); break;
    case SurfaceEdge::Left: clip.setRight(geometry.anchor.right() + outside); break;
    case SurfaceEdge::Right: clip.setLeft(geometry.anchor.left() - outside); break;
    }
    return clip;
}

} // namespace window_system
