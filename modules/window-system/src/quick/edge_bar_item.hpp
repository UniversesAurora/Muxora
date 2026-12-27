// SPDX-License-Identifier: MIT
#pragma once

#include "tab_bar_owner.hpp"

#include <window_system/layout_model.hpp>

namespace window_system::quick {

// The panels that are put away at one side of a window, as a snug bar: at the
// left and right in EdgeCapsule.qml, above and below in a strip, StripPanels.qml.
// The current one is the one that is open over the content.
class EdgeBarItem final : public TabBarOwner {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("")
    // There are any, and the window shows its sides.
    Q_PROPERTY(bool shown READ shown NOTIFY shownChanged FINAL)
    Q_PROPERTY(int count READ count NOTIFY countChanged FINAL)
    Q_PROPERTY(bool onRight READ onRight CONSTANT FINAL)
    // Longer names are cut off; 0 leaves that to the view.
    Q_PROPERTY(double greatestNameWidth READ greatestNameWidth NOTIFY shownChanged FINAL)
    // The view, which has a function `entry(tab)` with the place of a tab in the
    // scene once nothing moves, and what of it counts as the bar.
    Q_PROPERTY(QQuickItem* view MEMBER view_ NOTIFY viewChanged FINAL)
    Q_PROPERTY(QQuickItem* area MEMBER area_ NOTIFY viewChanged FINAL)
    // What the view covers from the side of the window on.
    Q_PROPERTY(double room MEMBER room_ NOTIFY roomChanged FINAL)
public:
    EdgeBarItem(Edge edge, QQuickItem* parent);

    [[nodiscard]] Edge edge() const { return edge_; }
    [[nodiscard]] bool upright() const { return edge_ == Edge::Left || edge_ == Edge::Right; }
    [[nodiscard]] bool onRight() const { return edge_ == Edge::Right; }
    [[nodiscard]] bool shown() const { return shown_; }
    [[nodiscard]] int count() const { return tabs()->rowCount(); }
    [[nodiscard]] double greatestNameWidth() const { return greatestNameWidth_; }
    void show(bool shown, double greatestNameWidth);
    [[nodiscard]] QQuickItem* view() const { return view_; }
    [[nodiscard]] double room() const { return room_; }
    [[nodiscard]] QRect barRectGlobal() const override;
    // Empty where the view does not show it.
    [[nodiscard]] QRectF entryInScene(QUuid tab) const;

signals:
    void shownChanged();
    void countChanged();
    void viewChanged();
    void roomChanged();

private:
    const Edge edge_;
    bool shown_ = false;
    double greatestNameWidth_ = 0;
    QPointer<QQuickItem> view_;
    QPointer<QQuickItem> area_;
    double room_ = 0;
};

} // namespace window_system::quick
