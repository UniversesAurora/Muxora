// SPDX-License-Identifier: MIT
#pragma once

#include "../render/glass_node.hpp"

#include <QQuickItem>

namespace glass_ui {

// Provides what glass bends and blurs: the texture of `source`, which covers
// this item. GlassBackdrop.qml puts it around ordinary items.
class BackdropItem : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QQuickItem* source READ source WRITE setSource NOTIFY sourceChanged FINAL)
    // Whether any visible glass lies over it.
    Q_PROPERTY(bool used READ used NOTIFY usedChanged FINAL)
public:
    explicit BackdropItem(QQuickItem* parent = nullptr);

    QQuickItem* source() const { return source_; }
    void setSource(QQuickItem* source);
    bool used() const { return users_ > 0; }

    void addUser();
    void removeUser();

    // While the scene graph is synchronized. The texture is null when there
    // is nothing to show.
    std::shared_ptr<BackdropTexture> texture();
    const std::shared_ptr<Anchor>& anchor() const { return anchor_; }

signals:
    void sourceChanged();
    void usedChanged();

protected:
    void itemChange(ItemChange change, const ItemChangeData& data) override;
    QSGNode* updatePaintNode(QSGNode* node, UpdatePaintNodeData*) override;

private:
    QPointer<QQuickItem> source_;
    int users_ = 0;
    // Both belong to the window the item is in. The nodes own the texture,
    // since only the render thread may delete it.
    std::weak_ptr<BackdropTexture> texture_;
    std::shared_ptr<Anchor> anchor_ = std::make_shared<Anchor>();
};

} // namespace glass_ui
