// SPDX-License-Identifier: MIT
#pragma once

#include "../motion/ticker.hpp"
#include "backdrop_item.hpp"

#include <QColor>

namespace glass_ui {

class GlassTransform;

// What single glasses and groups of them share: the material and the
// background.
class GlassSurface : public QQuickItem {
    Q_OBJECT
    QML_ANONYMOUS
    // Must not be one of the ancestors, nor be cut off from this item by a
    // layer. Without one, nothing is drawn.
    Q_PROPERTY(glass_ui::BackdropItem* backdrop READ backdrop WRITE setBackdrop NOTIFY backdropChanged FINAL)
    Q_PROPERTY(glass_ui::GlassMaterial::Material material READ material WRITE setMaterial NOTIFY lookChanged FINAL)
    Q_PROPERTY(glass_ui::GlassMaterial::State state READ glassState WRITE setGlassState NOTIFY lookChanged FINAL)
    Q_PROPERTY(bool dark READ dark WRITE setDark NOTIFY lookChanged FINAL)
    // How opaque: 0 the clearest, 1 the most tinted.
    Q_PROPERTY(double opaqueness READ opaqueness WRITE setOpaqueness NOTIFY lookChanged FINAL)
    // Colors the glass itself, as for the default button.
    Q_PROPERTY(QColor tint READ tint WRITE setTint NOTIFY lookChanged FINAL)
    // A color between the backdrop and the glass, for a window that is covered
    // by it while something is open.
    Q_PROPERTY(QColor veil READ veil WRITE setVeil NOTIFY lookChanged FINAL)
    // What the content of the backdrop lies on, where that does not belong to
    // it. The glass then hides what it bends, instead of lying over it.
    Q_PROPERTY(QColor ground READ ground WRITE setGround NOTIFY lookChanged FINAL)
    // How long a point of macOS is here, by which the glass is as thick as
    // the control it is for is large.
    Q_PROPERTY(double unit READ unit WRITE setUnit NOTIFY lookChanged FINAL)
    // From nothing at 0 to the whole glass at 1, for appearing.
    Q_PROPERTY(double formed READ formed WRITE setFormed NOTIFY lookChanged FINAL)
public:
    explicit GlassSurface(QQuickItem* parent = nullptr);
    ~GlassSurface() override;

    BackdropItem* backdrop() const { return backdrop_; }
    void setBackdrop(BackdropItem* backdrop);
    GlassMaterial::Material material() const { return traits_.material; }
    void setMaterial(GlassMaterial::Material material);
    GlassMaterial::State glassState() const { return traits_.state; }
    void setGlassState(GlassMaterial::State state);
    bool dark() const { return traits_.dark; }
    void setDark(bool dark);
    double opaqueness() const { return traits_.tint; }
    void setOpaqueness(double opaqueness);
    QColor tint() const { return tint_; }
    void setTint(const QColor& tint);
    QColor veil() const { return veil_; }
    void setVeil(const QColor& veil);
    QColor ground() const { return ground_; }
    void setGround(const QColor& ground);
    double unit() const { return unit_; }
    void setUnit(double unit);
    double formed() const { return formed_; }
    void setFormed(double formed);

signals:
    void backdropChanged();
    void lookChanged();

protected:
    // Whether it draws by itself.
    virtual bool draws() const = 0;
    virtual GlassShapes shapes() const = 0;
    // The short side that the look of the glass follows.
    virtual double thickness(const GlassShapes& shapes) const;

    // To call when draws() may have changed.
    void refreshUse();
    void itemChange(ItemChange change, const ItemChangeData& data) override;
    void geometryChange(const QRectF& now, const QRectF& before) override;
    QSGNode* updatePaintNode(QSGNode* node, UpdatePaintNodeData*) override;

    template <typename T>
    void change(T& member, const T& value);

private:

    QPointer<BackdropItem> backdrop_;
    QPointer<BackdropItem> used_; // `backdrop_` while this is drawn over it
    GlassTraits traits_;
    QColor tint_ = Qt::transparent;
    QColor veil_ = Qt::transparent;
    QColor ground_ = Qt::transparent;
    double unit_ = 1;
    double formed_ = 1;
};

template <typename T>
void GlassSurface::change(T& member, const T& value)
{
    if (member == value)
        return;
    member = value;
    emit lookChanged();
    update();
}

class GlassGroup;

// A rounded rectangle of Liquid Glass.
class Glass : public GlassSurface {
    Q_OBJECT
    QML_ELEMENT
    // Of the corners; a capsule by default.
    Q_PROPERTY(double radius READ radius WRITE setRadius RESET resetRadius NOTIFY radiusChanged FINAL)
    // Where the pointer of a popover ends, outside the glass; null for none.
    Q_PROPERTY(QVariant arrowTip READ arrowTip WRITE setArrowTip NOTIFY arrowTipChanged FINAL)
    // Draws this one together with others. Their materials are the group's.
    Q_PROPERTY(glass_ui::GlassGroup* group READ group WRITE setGroup NOTIFY groupChanged FINAL)
    // While true, the glass gives way under the pointer at `pressPoint`.
    Q_PROPERTY(bool pressed READ pressed WRITE setPressed NOTIFY pressedChanged FINAL)
    Q_PROPERTY(QPointF pressPoint READ pressPoint WRITE setPressPoint NOTIFY pressPointChanged FINAL)
    // Gives way as the glass of a menu does, not as that of a button.
    Q_PROPERTY(bool isMenu MEMBER isMenu_ WRITE setIsMenu NOTIFY isMenuChanged FINAL)
    // Added to the color of the glass, below the light of a press: how a button
    // shows that it is under the pointer. Below 0 it gets darker.
    Q_PROPERTY(double brightness READ brightness WRITE setBrightness NOTIFY brightnessChanged FINAL)
    // Whether the light of a press can be seen. It also lies over what the
    // glass carries: `glareAt` says how much of it is covered.
    Q_PROPERTY(bool lit READ lit NOTIFY lightChanged FINAL)
    // What grows and stretches with the glass, such as the button around it;
    // the glass alone by default.
    Q_PROPERTY(QQuickItem* flexItem READ flexItem WRITE setFlexItem NOTIFY flexItemChanged FINAL)
public:
    explicit Glass(QQuickItem* parent = nullptr);
    ~Glass() override;

    double radius() const { return radius_; }
    void setRadius(double radius);
    void resetRadius() { setRadius(-1); }
    QVariant arrowTip() const { return arrowTip_ ? QVariant(*arrowTip_) : QVariant(); }
    void setArrowTip(const QVariant& tip);
    GlassGroup* group() const { return group_; }
    void setGroup(GlassGroup* group);
    bool pressed() const { return pressed_; }
    void setPressed(bool pressed);
    QPointF pressPoint() const { return pressPoint_; }
    void setPressPoint(const QPointF& point);
    void setIsMenu(bool isMenu);
    double brightness() const { return brightness_; }
    void setBrightness(double brightness);
    bool lit() const { return lit_; }
    Q_INVOKABLE double glareAt(const QPointF& position) const { return motion_.glareAt(position); }
    QQuickItem* flexItem() const { return flexItem_; }
    void setFlexItem(QQuickItem* item);

    bool drawable() const { return isVisible() && !size().isEmpty(); }
    GlassShape shape() const;

signals:
    void radiusChanged();
    void arrowTipChanged();
    void groupChanged();
    void pressedChanged();
    void pressPointChanged();
    void isMenuChanged();
    void brightnessChanged();
    void lightChanged(); // also when it only moves or fades
    void flexItemChanged();

protected:
    bool draws() const override { return !group_ && !size().isEmpty(); }
    GlassShapes shapes() const override;
    void componentComplete() override;
    void itemChange(ItemChange change, const ItemChangeData& data) override;
    void geometryChange(const QRectF& now, const QRectF& before) override;
    QSGNode* updatePaintNode(QSGNode* node, UpdatePaintNodeData* data) override;

private:
    void refresh();
    void applyMotion();

    double radius_ = -1;
    double brightness_ = 0;
    bool lit_ = false;
    std::optional<QPointF> arrowTip_;
    QPointer<GlassGroup> group_;
    std::shared_ptr<Anchor> anchor_ = std::make_shared<Anchor>();
    bool pressed_ = false;
    QPointF pressPoint_;
    bool isMenu_ = false;
    QPointer<QQuickItem> flexItem_;
    PressMotion motion_;
    std::unique_ptr<GlassTransform> transform_;
    Ticker ticker_;
};

// Up to eight glasses drawn as one with the same material. Place it below its
// members, covering them.
class GlassGroup : public GlassSurface {
    Q_OBJECT
    QML_ELEMENT
    // From 0 on, their outline is blurred by this much, so that members close
    // to each other flow together. It is then the texture of this item, for
    // drops.frag, but only drawn while the item is seen: at an opacity of 0 it
    // stays as it was. Below 0, as by default, each has its own sharp outline.
    Q_PROPERTY(double softness READ softness WRITE setSoftness NOTIFY lookChanged FINAL)
    // The glass is as thick as one of this short side; 0 for the largest member.
    Q_PROPERTY(double shortSide READ shortSide WRITE setShortSide NOTIFY lookChanged FINAL)
public:
    using GlassSurface::GlassSurface;
    ~GlassGroup() override;

    double softness() const { return softness_; }
    void setSoftness(double softness) { change(softness_, softness); }
    double shortSide() const { return shortSide_; }
    void setShortSide(double side) { change(shortSide_, side); }

    bool isTextureProvider() const override { return true; }
    QSGTextureProvider* textureProvider() const override;

    // Whether there was still room for it.
    [[nodiscard]] bool addMember(Glass* glass);
    void removeMember(Glass* glass);
    // One of them moved, or began or ceased to be seen.
    void memberChanged();

protected:
    bool draws() const override;
    GlassShapes shapes() const override;
    double thickness(const GlassShapes& shapes) const override;
    QSGNode* updatePaintNode(QSGNode* node, UpdatePaintNodeData* data) override;
    void releaseResources() override;

private slots:
    void invalidateSceneGraph(); // called by the window

private:
    double softness_ = -1;
    double shortSide_ = 0;
    std::vector<Glass*> members_;
    // Belongs to the render thread, which makes it when it is first asked for.
    mutable FieldTexture* field_ = nullptr;
};

} // namespace glass_ui
