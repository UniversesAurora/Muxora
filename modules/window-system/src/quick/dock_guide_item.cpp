// SPDX-License-Identifier: MIT
#include "dock_guide_item.hpp"
#include "qml_scene_component.hpp"

namespace window_system::quick {
namespace {

int sideOf(const DockGuide& guide)
{
    if (guide.toEdge) return int(guide.edge);
    switch (guide.placement) {
    case Placement::Left: return int(Edge::Left);
    case Placement::Right: return int(Edge::Right);
    case Placement::Top: return int(Edge::Top);
    case Placement::Bottom: return int(Edge::Bottom);
    case Placement::Center: break;
    }
    return -1;
}

} // namespace

DockGuideItem::DockGuideItem(QQuickItem* parent) : QQuickItem(parent) {}

DockGuideItem::~DockGuideItem() { delete view_; } // While what it is bound to is still there.

void DockGuideItem::setTarget(const DropTarget& target, int count, bool whole)
{
    target_ = target.window.isNull() ? DropTarget{} : target;
    if (!view_ && !target_.guides.isEmpty())
        view_ = createSceneItem(SceneComponent::DockGuides, *this, {{QStringLiteral("dock"), QVariant::fromValue(this)}});
    const auto origin = mapToGlobal(QPointF()).toPoint();
    QVariantList squares;
    int selected = -1;
    for (const auto& guide : std::as_const(target_.guides)) {
        if (selectsGuide(target_, guide)) selected = int(squares.size());
        squares.append(QVariantMap{{"area", QRectF(guide.rect.translated(-origin))}, {"side", sideOf(guide)},
                                   {"atEdge", guide.toEdge}, {"slim", guide.toEdge && !guide.pinned}});
    }
    if (squares != squares_) {
        squares_ = squares;
        emit squaresChanged();
    }
    const auto preview = target_.accepted ? QRectF(target_.preview.translated(-origin)) : QRectF{};
    const auto caption = target_.accepted ? dropCaption(target_, count, whole) : QString{};
    if (selected == selected_ && preview == preview_ && caption == caption_) return;
    selected_ = selected;
    preview_ = preview;
    caption_ = caption;
    emit selectionChanged();
}

} // namespace window_system::quick
