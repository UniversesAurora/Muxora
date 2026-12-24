// SPDX-License-Identifier: MIT
#include "tool_tip.hpp"
#include "qml_scene_component.hpp"
#include <glass_ui/glass_ui.hpp>
#include <QCursor>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QTimer>
#include <utility>

namespace window_system::quick {
namespace {

struct Tip {
    QPointer<QQuickItem> anchor;
    QPointer<QObject> popup;
    QString text;
    QRectF area;
    QTimer wake;
};

Tip& tip()
{
    static auto* state = [] {
        auto* created = new Tip;
        created->wake.setSingleShot(true);
        QObject::connect(&created->wake, &QTimer::timeout, [] {
            auto& current = tip();
            if (!current.anchor || current.text.isEmpty()) return;
            const auto pointer = current.anchor->mapFromGlobal(QPointF(QCursor::pos()));
            if (!current.anchor->contains(pointer) || (!current.area.isEmpty() && !current.area.contains(pointer))) return;
            auto* popup = sceneComponent(SceneComponent::ToolTip).createWithInitialProperties({
                {"parent", QVariant::fromValue(current.anchor.data())}, {"text", current.text}, {"pointerAt", pointer}});
            Q_ASSERT(popup);
            QQmlEngine::setObjectOwnership(popup, QQmlEngine::CppOwnership);
            popup->setParent(current.anchor);
            QObject::connect(popup, SIGNAL(closed()), popup, SLOT(deleteLater()));
            current.popup = popup;
            QMetaObject::invokeMethod(popup, "open");
        });
        return created;
    }();
    return *state;
}

// It is no longer the current one, though it may take a while to fade.
void letGo(Tip& current)
{
    current.wake.stop();
    if (auto* popup = std::exchange(current.popup, {}).data()) QMetaObject::invokeMethod(popup, "close");
}

} // namespace

void showToolTip(QQuickItem* anchor, const QString& text, QRectF area)
{
    if (text.isEmpty()) return leaveToolTip(anchor);
    auto& current = tip();
    if (current.anchor == anchor && current.text == text && current.area == area && (current.popup || current.wake.isActive())) return;
    letGo(current);
    current.anchor = anchor; current.text = text; current.area = area;
    current.wake.start(glass_ui::toolTipDelay(sceneEngine()));
}

void leaveToolTip(QQuickItem* anchor)
{
    auto& current = tip();
    if (current.anchor != anchor) return;
    letGo(current);
    current.anchor.clear();
}

void hideToolTip(QQuickItem* anchor)
{
    auto& current = tip();
    if (current.anchor == anchor) delete current.popup.data();
    leaveToolTip(anchor);
}

} // namespace window_system::quick
