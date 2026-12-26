// SPDX-License-Identifier: MIT
#include "glass_item.hpp"

#include <QQmlInfo>
#include <QQuickWindow>
#include <algorithm>
#include <private/qquickwindow_p.h>
#include <utility>

namespace glass_ui {

// Scale around the middle and shift, both from PressMotion.
class GlassTransform final : public QQuickTransform {
public:
    void set(const PressMotion& motion, const QPointF& middle)
    {
        scale_ = motion.scale();
        shift_ = motion.translation();
        middle_ = middle;
        update();
    }

    void applyTo(QMatrix4x4* matrix) const override
    {
        matrix->translate(float(middle_.x() + shift_.x()), float(middle_.y() + shift_.y()));
        matrix->scale(float(scale_.x()), float(scale_.y()));
        matrix->translate(float(-middle_.x()), float(-middle_.y()));
    }

private:
    QPointF scale_{1, 1};
    QPointF shift_;
    QPointF middle_;
};

GlassSurface::GlassSurface(QQuickItem* parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents);
}

GlassSurface::~GlassSurface()
{
    if (used_)
        used_->removeUser();
}

void GlassSurface::setMaterial(GlassMaterial::Material material) { change(traits_.material, material); }
void GlassSurface::setGlassState(GlassMaterial::State state) { change(traits_.state, state); }
void GlassSurface::setDark(bool dark) { change(traits_.dark, dark); }
void GlassSurface::setUnit(double unit) { change(unit_, unit); }
void GlassSurface::setOpaqueness(double opaqueness) { change(traits_.tint, std::clamp(opaqueness, 0.0, 1.0)); }
void GlassSurface::setTint(const QColor& tint) { change(tint_, tint); }
void GlassSurface::setVeil(const QColor& veil) { change(veil_, veil); }
void GlassSurface::setGround(const QColor& ground) { change(ground_, ground); }

void GlassSurface::setFormed(double formed)
{
    change(formed_, formed);
    refreshUse();
}

void GlassSurface::setBackdrop(BackdropItem* backdrop)
{
    if (backdrop == backdrop_)
        return;
    if (backdrop_)
        disconnect(backdrop_, nullptr, this, nullptr);
    backdrop_ = backdrop;
    if (backdrop) {
        // Its texture has the size of the item.
        connect(backdrop, &QQuickItem::widthChanged, this, &QQuickItem::update);
        connect(backdrop, &QQuickItem::heightChanged, this, &QQuickItem::update);
        connect(backdrop, &BackdropItem::sourceChanged, this, &QQuickItem::update);
    }
    emit backdropChanged();
    refreshUse();
    update();
}

void GlassSurface::refreshUse()
{
    BackdropItem* use = isVisible() && formed_ > 0 && draws() ? backdrop_.get() : nullptr;
    if (use == used_)
        return;
    if (used_)
        used_->removeUser();
    used_ = use;
    if (use)
        use->addUser();
    update();
}

void GlassSurface::itemChange(ItemChange change, const ItemChangeData& data)
{
    QQuickItem::itemChange(change, data);
    if (change == ItemVisibleHasChanged)
        refreshUse();
    else if (change == ItemDevicePixelRatioHasChanged)
        update();
}

void GlassSurface::geometryChange(const QRectF& now, const QRectF& before)
{
    QQuickItem::geometryChange(now, before);
    if (now.size() != before.size()) {
        refreshUse();
        update();
    }
}

double GlassSurface::thickness(const GlassShapes& shapes) const
{
    double result = 0;
    for (const auto& shape : shapes)
        result = std::max(result, std::min(shape.size.width(), shape.size.height()));
    return result;
}

QSGNode* GlassSurface::updatePaintNode(QSGNode* old, UpdatePaintNodeData*)
{
    const auto texture = used_ ? used_->texture() : nullptr;
    auto parts = texture ? shapes() : GlassShapes();
    if (parts.empty()) {
        delete old;
        return nullptr;
    }
    auto* node = static_cast<GlassNode*>(old);
    if (!node)
        node = new GlassNode;
    GlassTraits traits = traits_;
    const double ratio = window()->effectiveDevicePixelRatio();
    traits.shortSide = thickness(parts) / unit_;
    traits.pixelRatio = ratio * unit_;
    node->setBackdrop(texture, used_->anchor());
    node->setLook({glassRecipe(traits).formed(formed_).scaled(unit_), tint_, veil_, ground_, traits.dark}, ratio);
    node->setShapes(std::move(parts));
    return node;
}

Glass::Glass(QQuickItem* parent)
    : GlassSurface(parent)
    , transform_(std::make_unique<GlassTransform>())
    , ticker_(this, [this](double seconds) {
        motion_.advance(seconds);
        applyMotion();
    })
{
}

Glass::~Glass()
{
    if (group_)
        group_->removeMember(this);
}

void Glass::setRadius(double radius)
{
    if (radius == radius_)
        return;
    radius_ = radius;
    emit radiusChanged();
    refresh();
}

void Glass::setArrowTip(const QVariant& tip)
{
    const auto next = tip.canConvert<QPointF>() ? std::optional(tip.toPointF()) : std::nullopt;
    if (next == arrowTip_)
        return;
    arrowTip_ = next;
    emit arrowTipChanged();
    refresh();
}

void Glass::setGroup(GlassGroup* group)
{
    if (group == group_)
        return;
    if (group && !group->addMember(this)) {
        qmlWarning(this) << "The group has no room for another glass, which is drawn on its own";
        group = nullptr;
    }
    if (group_)
        group_->removeMember(this);
    group_ = group;
    emit groupChanged();
    refreshUse();
    update();
}

void Glass::setBrightness(double brightness)
{
    if (brightness == brightness_)
        return;
    brightness_ = brightness;
    refresh();
    emit brightnessChanged();
}

void Glass::setPressed(bool pressed)
{
    if (pressed == pressed_)
        return;
    pressed_ = pressed;
    motion_.setSize(size());
    if (pressed)
        motion_.press(pressPoint_);
    else
        motion_.release();
    ticker_.start();
    emit pressedChanged();
}

void Glass::setPressPoint(const QPointF& point)
{
    if (point == pressPoint_)
        return;
    pressPoint_ = point;
    if (pressed_) {
        motion_.move(point);
        ticker_.start();
    }
    emit pressPointChanged();
}

void Glass::setIsMenu(bool isMenu)
{
    if (isMenu == isMenu_)
        return;
    isMenu_ = isMenu;
    motion_.setKind(isMenu ? PressMotion::Kind::Menu : PressMotion::Kind::Button);
    emit isMenuChanged();
}

void Glass::setFlexItem(QQuickItem* item)
{
    if (item == flexItem_)
        return;
    flexItem_ = item;
    transform_ = std::make_unique<GlassTransform>(); // leaves the old item
    transform_->appendToItem(item);
    emit flexItemChanged();
}

void Glass::componentComplete()
{
    GlassSurface::componentComplete();
    if (!flexItem_)
        transform_->appendToItem(this);
}

void Glass::applyMotion()
{
    const auto* item = flexItem_ ? flexItem_.get() : this;
    transform_->set(motion_, {item->width() / 2, item->height() / 2});
    refresh();
    const auto glares = motion_.light().glares;
    const bool lit = glares[0].opacity > 0 || glares[1].opacity > 0;
    if (lit || lit_) {
        lit_ = lit;
        emit lightChanged();
    }
    if (!motion_.moving())
        ticker_.stop();
}

void Glass::refresh()
{
    if (group_)
        group_->memberChanged();
    else
        update();
}

void Glass::itemChange(ItemChange change, const ItemChangeData& data)
{
    GlassSurface::itemChange(change, data);
    if (change == ItemSceneChange)
        anchor_ = std::make_shared<Anchor>(); // the last window still has the old one
    if (change != ItemVisibleHasChanged)
        return;
    if (!isVisible()) {
        ticker_.stop();
        motion_.finish();
        applyMotion();
    }
    if (group_)
        group_->memberChanged();
}

void Glass::geometryChange(const QRectF& now, const QRectF& before)
{
    GlassSurface::geometryChange(now, before);
    motion_.setSize(now.size());
    if (motion_.moving())
        ticker_.start();
    // The group works out itself where its members are, but only when drawn.
    refresh();
}

GlassShape Glass::shape() const
{
    const double radius = radius_ < 0 ? std::min(width(), height()) / 2 : radius_;
    return {group_ ? anchor_ : nullptr, size(), radius, brightness_, motion_.light(), group_ ? std::nullopt : arrowTip_};
}

GlassShapes Glass::shapes() const
{
    if (size().isEmpty())
        return {};
    return {shape()};
}

QSGNode* Glass::updatePaintNode(QSGNode* node, UpdatePaintNodeData* data)
{
    const bool anchors = node && node == anchor_->node;
    if (group_) {
        if (anchors)
            return node;
        delete node;
        return new AnchorNode(anchor_);
    }
    if (anchors) {
        delete node;
        node = nullptr;
    }
    return GlassSurface::updatePaintNode(node, data);
}

GlassGroup::~GlassGroup()
{
    releaseResources();
}

QSGTextureProvider* GlassGroup::textureProvider() const
{
    if (!field_)
        field_ = new FieldTexture(window());
    return field_;
}

void GlassGroup::releaseResources()
{
    if (field_)
        QQuickWindowQObjectCleanupJob::schedule(window(), field_);
    field_ = nullptr;
}

void GlassGroup::invalidateSceneGraph()
{
    delete std::exchange(field_, nullptr);
}

QSGNode* GlassGroup::updatePaintNode(QSGNode* old, UpdatePaintNodeData* data)
{
    auto* node = static_cast<GlassNode*>(GlassSurface::updatePaintNode(old, data));
    if (node)
        node->setField(softness_ >= 0 ? static_cast<FieldTexture*>(textureProvider()) : nullptr, size(), softness_);
    return node;
}

double GlassGroup::thickness(const GlassShapes& shapes) const
{
    return shortSide_ > 0 ? shortSide_ : GlassSurface::thickness(shapes);
}

bool GlassGroup::addMember(Glass* glass)
{
    if (qsizetype(members_.size()) == mostGlassShapes)
        return false;
    members_.push_back(glass);
    memberChanged();
    return true;
}

void GlassGroup::removeMember(Glass* glass)
{
    std::erase(members_, glass);
    memberChanged();
}

void GlassGroup::memberChanged()
{
    refreshUse();
    update();
}

bool GlassGroup::draws() const
{
    return std::any_of(members_.begin(), members_.end(), [](const auto* glass) { return glass->drawable(); });
}

GlassShapes GlassGroup::shapes() const
{
    GlassShapes result;
    for (const auto* glass : members_) {
        if (glass->drawable())
            result.push_back(glass->shape());
    }
    return result;
}

} // namespace glass_ui
