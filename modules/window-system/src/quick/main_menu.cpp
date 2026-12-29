// SPDX-License-Identifier: MIT
#include "main_menu.hpp"
#include "platform/keyboard_cues.hpp"
#include "popup_menu.hpp"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QQuickWindow>
#include <QScopedValueRollback>
#include <QShortcut>
#include <QTimer>

#include <algorithm>
#include <utility>

namespace window_system::quick {

MainMenu::MainMenu(QQuickWindow& window, std::function<QVector<MenuItemDescription>()> describe)
    : QObject(&window), window_(window), describe_(std::move(describe)), mnemonicsShown_(keyboardCuesAlwaysShown())
{
}

MainMenu::~MainMenu() { delete popup_.data(); }

bool MainMenu::isOpen() const { return popup_ && popup_->isOpen(); }
QQuickItem* MainMenu::focusTarget() const
{
    if (hasActiveFocus_) return activeFocus_;
    if (hasTargetFocus_) return targetFocus_;
    if (selected_ >= 0) return previousFocus_;
    return window_.activeFocusItem();
}
void MainMenu::dismiss() { if (popup_) popup_->dismiss(); }

void MainMenu::setItems(const QVector<MenuItemDescription>& items)
{
    items_ = items;
    sync();
}

void MainMenu::setExcluded(const QStringList& excluded)
{
    if (std::exchange(excluded_, excluded) == excluded) return;
    sync();
    requestRefresh();
}

void MainMenu::setFolded(bool folded)
{
    if (std::exchange(folded_, folded) == folded) return;
    dismiss();
    if (selected_ >= 0) select(0);
    emit foldedChanged();
}

void MainMenu::sync()
{
    shown_ = items_;
    shown_.removeIf([this](const auto& item) { return !item.action.visible || excluded_.contains(item.id); });
    QVariantList titles;
    for (const auto& item : std::as_const(shown_))
        titles.append(QVariantMap{{"id", item.id}, {"title", item.action.title}, {"enabled", item.action.enabled}});
    if (titles == titles_) return;
    titles_ = titles;
    qDeleteAll(std::exchange(shortcuts_, {}));
    for (int title = 0; title < shown_.size(); ++title) {
        auto* shortcut = new QShortcut(QKeySequence::mnemonic(shown_.at(title).action.title), &window_);
        connect(shortcut, &QShortcut::activated, this, [this, title] {
            byKeyboard_ = true;
            want(title);
        });
        shortcuts_.append(shortcut);
    }
    if (selected_ >= shown_.size()) leaveKeyboard();
    emit titlesChanged();
}

void MainMenu::requestRefresh() { if (isOpen()) popup_->requestRefresh(); }

void MainMenu::requestCatalogRefresh()
{
    if (isOpen()) { popup_->requestRefresh(); return; }
    if (std::exchange(refreshQueued_, true)) return;
    QTimer::singleShot(0, this, [this] {
        refreshQueued_ = false;
        refresh();
    });
}

void MainMenu::refresh()
{
    const QPointer<MainMenu> self(this);
    const auto items = describe_();
    if (self) setItems(items); // A host query may close the window.
}

QVector<MenuItemDescription> MainMenu::itemsFor(const QString& root) const
{
    // With all titles hidden, the button is the only way to the menus.
    if (root.isEmpty()) return shown_.isEmpty() ? items_ : shown_;
    for (const auto& item : shown_)
        if (item.id == root) return item.action.enabled ? item.children : QVector<MenuItemDescription>{};
    return {};
}

void MainMenu::open(int title, QQuickItem* button, QQuickItem* face)
{
    const bool again = isOpen() && title == opened_;
    // Replace an exiting instance on the same button immediately so two menus never fight over its opacity.
    if (popup_ && !again && popupButton_ == button) delete popup_.data();
    if (popup_) popup_->dismiss();
    if (again) return;
    const auto root = title < 0 ? QString() : shown_.at(title).id;
    const QPointer<MainMenu> self(this);
    const QPointer<QQuickItem> place(button);
    if (!hasTargetFocus_) {
        hasTargetFocus_ = true;
        targetFocus_ = selected_ >= 0 ? previousFocus_.data() : window_.activeFocusItem();
    }
    refresh();
    if (!self || !place) {
        if (self) { hasTargetFocus_ = false; targetFocus_.clear(); }
        return;
    }
    auto* popup = new PopupMenu(this);
    popup->setMnemonicsShown(mnemonicsShown_);
    popup->setRefreshHandler([this, root] {
        const QPointer<MainMenu> self(this);
        refresh();
        return self ? itemsFor(root) : QVector<MenuItemDescription>{};
    });
    if (title >= 0) popup->sideways = [this, title](bool forward) {
        if (const int other = next(title, forward); other >= 0) want(other);
    };
    connect(popup, &PopupMenu::pointed, this, &MainMenu::pointed);
    connect(popup, &PopupMenu::triggered, this, [this, target = targetFocus_, popup = QPointer<PopupMenu>(popup)](const MenuItemDescription& item) {
        const QScopedValueRollback has(hasActiveFocus_, true);
        const QScopedValueRollback focus(activeFocus_, target);
        const QScopedValueRollback anchorGuard(commandAnchor_, popup ? popup->lastActivatedRect() : QRectF());
        emit triggered(item);
    });
    connect(popup, &PopupMenu::closed, popup, &QObject::deleteLater);
    connect(popup, &PopupMenu::leaving, this, [this, popup] {
        if (popup_ != popup) return;
        opened_ = -1;
        emit stateChanged();
        // Unless the next one follows.
        QTimer::singleShot(0, this, [this] {
            if (isOpen()) return;
            hasTargetFocus_ = false;
            targetFocus_.clear();
            byKeyboard_ = false;
            leaveKeyboard();
            updateMnemonics();
        });
    });
    popup_ = popup;
    popupButton_ = button;
    opened_ = title; // The pointer may lie on another title at once.
    if (!popup->openFrom(button, face, itemsFor(root))) {
        opened_ = -1;
        popupButton_ = nullptr;
        hasTargetFocus_ = false;
        targetFocus_.clear();
        delete popup;
        return;
    }
    if (byKeyboard_ || selected_ >= 0) popup->selectFirst();
    emit stateChanged();
}

void MainMenu::want(int title)
{
    // A key that did it is still on its way through what now closes.
    QTimer::singleShot(0, this, [this, title] {
        if (title >= titles_.size()) return;
        if (selected_ >= 0 && title >= 0 && !folded_) selected_ = title;
        emit wanted(title);
    });
}

int MainMenu::next(int from, bool forward) const
{
    const int count = int(shown_.size());
    for (int step = 1; step <= count; ++step)
        if (const int at = ((from + (forward ? step : -step)) % count + count) % count; shown_.at(at).action.enabled) return at;
    return -1;
}

void MainMenu::select(int title)
{
    selected_ = title;
    view_->setProperty("windowSystemKeyCapture", true);
    // PopupFocusReason preserves an active TextInput/TextEdit selection so
    // Alt -> Edit -> Copy acts on what the user had selected.
    view_->forceActiveFocus(Qt::PopupFocusReason);
    updateMnemonics();
    emit stateChanged();
}

void MainMenu::leaveKeyboard()
{
    if (selected_ < 0) return;
    selected_ = -1;
    view_->setProperty("windowSystemKeyCapture", false);
    const auto previous = std::exchange(previousFocus_, {});
    // A command of the menu may have moved it on. A window that is no longer
    // the active one has no active focus, and has to know it for later.
    if (previous && view_->hasFocus() && previous->window() == &window_ && previous->isVisible() && previous->isEnabled())
        previous->forceActiveFocus(Qt::MenuBarFocusReason);
    updateMnemonics();
    emit stateChanged();
}

bool MainMenu::navigate(int key)
{
    switch (key) {
    case Qt::Key_Left: case Qt::Key_Right:
        if (!folded_) select(next(selected_, key == Qt::Key_Right));
        return true;
    case Qt::Key_Up: case Qt::Key_Down: case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_Space:
        want(folded_ ? -1 : selected_);
        return true;
    case Qt::Key_Escape:
        leaveKeyboard();
        return true;
    default: break;
    }
    for (int title = 0; title < shown_.size(); ++title) {
        const auto& action = shown_.at(title).action;
        const auto mnemonic = QKeySequence::mnemonic(action.title);
        if (mnemonic.isEmpty() || mnemonic[0].key() != key || !action.enabled) continue;
        want(title);
        return true;
    }
    return false;
}

void MainMenu::cancelAlt()
{
    if (std::exchange(altCandidate_, false)) qApp->removeEventFilter(this);
}

void MainMenu::setAltHeld(bool held)
{
    altHeld_ = held;
    updateMnemonics();
}

// As Windows does it: while Alt is held, and as long as the keys drive the menu.
void MainMenu::updateMnemonics()
{
    const bool shown = keyboardCuesAlwaysShown() || altHeld_ || byKeyboard_ || selected_ >= 0;
    if (std::exchange(mnemonicsShown_, shown) == shown) return;
    if (popup_) popup_->setMnemonicsShown(shown);
    emit mnemonicsShownChanged();
}

bool MainMenu::eventFilter(QObject* object, QEvent* event)
{
    // As QMenuBar, watch application events only between Alt press and
    // release. A shortcut or pointer action cancels that candidate.
    if (event->type() == QEvent::Shortcut || event->type() == QEvent::MouseButtonPress
        || event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::MouseMove
        || event->type() == QEvent::FocusIn || event->type() == QEvent::FocusOut
        || (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() != Qt::Key_Alt)) cancelAlt();
    return QObject::eventFilter(object, event);
}

bool MainMenu::handleWindowEvent(QEvent* event)
{
    switch (event->type()) {
    case QEvent::WindowDeactivate: case QEvent::Hide:
        cancelAlt();
        if (!isOpen()) leaveKeyboard();
        setAltHeld(false);
        return false;
    case QEvent::MouseButtonPress:
        cancelAlt();
        if (!isOpen()) leaveKeyboard();
        return false;
    case QEvent::ShortcutOverride:
        if (selected_ < 0 || isOpen()) return false;
        event->accept();
        return true;
    case QEvent::KeyPress: case QEvent::KeyRelease: break;
    default: return false;
    }
    const auto* key = static_cast<QKeyEvent*>(event);
    const bool pressed = event->type() == QEvent::KeyPress;
    if (key->key() != Qt::Key_Alt) {
        if (!pressed) return false;
        cancelAlt();
        return selected_ >= 0 && !isOpen() && navigate(key->key());
    }
    if (key->isAutoRepeat()) return false;
    setAltHeld(pressed);
    if (pressed) {
        if (isOpen()) { dismiss(); return true; }
        const auto* focus = window_.activeFocusItem();
        if (view_ && view_->isVisible() && !titles_.isEmpty() && key->modifiers() == Qt::AltModifier
            && (!focus || !focus->property("windowSystemKeyCapture").toBool() || selected_ >= 0)) {
            altCandidate_ = true;
            qApp->installEventFilter(this);
        }
    } else if (altCandidate_) {
        cancelAlt();
        if (selected_ >= 0) leaveKeyboard();
        else if (const int first = folded_ ? 0 : next(-1, true); first >= 0) {
            previousFocus_ = window_.activeFocusItem();
            select(first);
        }
    }
    return false;
}

} // namespace window_system::quick
