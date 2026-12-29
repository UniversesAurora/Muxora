// SPDX-License-Identifier: MIT
#include "menu_opener.hpp"

#include <QHash>
#include <QJSEngine>
#include <QPointer>
#include <QtQuickTemplates2/private/qquickmenu_p.h>
#include <QtQuickTemplates2/private/qquickpopup_p_p.h>
#include <QtQuickTemplates2/private/qquickpopupitem_p_p.h>

namespace glass_ui {
namespace {

class EmptyContainmentMask final : public QObject {
    Q_OBJECT
public:
    Q_INVOKABLE bool contains(const QPointF&) const { return false; }
};

QHash<QQuickItem*, QPointer<QObject>>& buttonOwners()
{
    static QHash<QQuickItem*, QPointer<QObject>> owners;
    return owners;
}

} // namespace

void MenuOpener::open(QObject* menu)
{
    auto* popup = qobject_cast<QQuickMenu*>(menu);
    Q_ASSERT(popup);
    if (popup->isVisible())
        popup->QQuickPopup::setVisible(true);
    else
        popup->open();
}

void MenuOpener::finishExit(QObject* popup)
{
    auto* target = qobject_cast<QQuickPopup*>(popup);
    if (!target)
        return;
    auto* d = QQuickPopupPrivate::get(target);
    if (d->transitionState == QQuickPopupPrivate::ExitTransition) {
        d->transitionManager.cancel();
        d->finalizeExitTransition();
    }
}

QObject* MenuOpener::emptyMask()
{
    static EmptyContainmentMask mask;
    // Q_INVOKABLE returning a parentless QObject* defaults to JavaScriptOwnership.
    QJSEngine::setObjectOwnership(&mask, QJSEngine::CppOwnership);
    return &mask;
}

void MenuOpener::setPopupPassThrough(QObject* popup, bool passThrough)
{
    auto* target = qobject_cast<QQuickPopup*>(popup);
    if (!target)
        return;
    if (auto* item = QQuickPopupPrivate::get(target)->popupItem)
        item->setContainmentMask(passThrough ? emptyMask() : nullptr);
}

void MenuOpener::claimButton(QQuickItem* button, QObject* owner, bool hide)
{
    if (!button || !owner)
        return;
    auto& owners = buttonOwners();
    if (hide) {
        if (!owners.contains(button)) {
            QObject::connect(button, &QObject::destroyed, button, [button] { buttonOwners().remove(button); });
        }
        owners.insert(button, owner);
        button->setOpacity(0);
    } else if (owners.value(button) == owner) {
        owners.remove(button);
        button->setOpacity(1);
    }
}

bool MenuOpener::restoreFocus(QQuickItem* previous, QQuickWindow* window, QQuickItem* scope, int reason)
{
    if (!window)
        return false;
    // Do not steal focus if another valid control outside the closing popup already took it.
    if (QQuickItem* current = window->activeFocusItem();
        current && scope && current != scope && !scope->isAncestorOf(current)
        && current != window->contentItem() && current->isVisible() && current->isEnabled()) {
        return false;
    }
    if (previous && previous->window() == window && previous->isVisible() && previous->isEnabled()) {
        previous->forceActiveFocus(Qt::FocusReason(reason));
        return true;
    }
    return false;
}

} // namespace glass_ui

#include "menu_opener.moc"
