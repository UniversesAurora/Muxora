// SPDX-License-Identifier: MIT
#include "command_panel.hpp"
#include "floating_window.hpp"
#include "platform/click_through.hpp"
#include "qml_scene_component.hpp"
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QQuickItem>
#include <QQuickWindow>

namespace window_system::quick {

CommandPanel::CommandPanel(QWindow* owner, const FloatingPanelOptions& options, Setup setup, const PanelOrigin& origin)
    : setup_(std::move(setup)), options_(options)
{
    if (origin.button) comeOutOf(origin);
    else showWindow(owner);
}

void CommandPanel::open()
{
    const QPointer<CommandPanel> self(this);
    refresh();
    if (!self || !window_) return;
    window_->installEventFilter(this);
    if (ownsWindow_) {
        window_->show();
        window_->requestActivate();
    }
    takeFocus();
    if (options_.dismissOnOutsidePress) qApp->installEventFilter(this);
}

void CommandPanel::showWindow(QWindow* owner)
{
    ownsWindow_ = true;
    const auto [window, content] = createFloatingWindow(this, owner, SceneComponent::CommandPanel, {{"panel", QVariant::fromValue(this)}});
    window_ = window;
    content_ = content;
    window->setObjectName(setup_.name);
    window->setTitle(setup_.title);
    window->setModality(options_.modal ? Qt::WindowModal : Qt::NonModal);
    const int room = qCeil(content->property("room").toReal());
    const QMargins around(room, room, room, room);
    const QSize size = QSize(qCeil(content->implicitWidth()), qCeil(content->implicitHeight())).shrunkBy(around);
    // As far down as Spotlight is on its screen.
    const QRect place = placeOver(owner, size, owner ? qRound(owner->height() * 0.227) : 0).marginsAdded(around);
    window->setGeometry(place);
    content->setSize(place.size());
    letClicksThrough(window, [this](QPointF point) { return covers(point); });
    connect(window, &QWindow::visibleChanged, this, [this](bool visible) { if (!visible) close(); });
    if (owner) connect(owner, &QObject::destroyed, this, &CommandPanel::close);
}

void CommandPanel::comeOutOf(const PanelOrigin& origin)
{
    window_ = origin.button->window();
    focusBefore_ = window_->activeFocusItem();
    // One that is there already only changes what it is about.
    qreal progress = 0;
    if (auto* previous = window_->findChild<CommandPanel*>({}, Qt::FindDirectChildrenOnly)) {
        if (previous->focusBefore_ && previous->holdsFocus()) focusBefore_ = previous->focusBefore_;
        if (previous->content_->property("button").value<QQuickItem*>() == origin.button)
            progress = previous->content_->property("progress").toReal();
        delete previous;
    }
    setParent(window_); // which deletes it while it still is whole
    content_ = createSceneItem(SceneComponent::CommandDrop, *window_->contentItem(),
        {{"panel", QVariant::fromValue(this)}, {"button", QVariant::fromValue(origin.button)}, {"before", origin.before},
         {"after", origin.after}, {"modal", options_.modal}, {"begin", progress}});
    content_->setObjectName(setup_.name);
    connect(origin.button, &QObject::destroyed, this, [this] { delete this; });
    // What gets the keys by itself meanwhile, such as a page that has just been
    // shown, has them when the panel is gone. A press elsewhere closes it.
    if (options_.dismissOnOutsidePress) connect(window_, &QQuickWindow::activeFocusItemChanged, this, [this] {
        if (closing_ || !window_->activeFocusItem() || holdsFocus()) return;
        focusBefore_ = window_->activeFocusItem();
        takeFocus();
    }, Qt::QueuedConnection);
}

CommandPanel::~CommandPanel()
{
    if (qApp) qApp->removeEventFilter(this);
    // The view goes while the panel it reads is still whole.
    if (ownsWindow_) delete window_.data();
    else delete content_.data();
}

bool CommandPanel::holdsFocus() const
{
    const auto* focused = window_->activeFocusItem();
    return focused && content_->isAncestorOf(focused);
}

// Typing goes into the search field.
void CommandPanel::takeFocus() { content_->findChild<QQuickItem*>(QStringLiteral("PanelSearch"))->forceActiveFocus(Qt::PopupFocusReason); }

void CommandPanel::giveFocusBack()
{
    if (ownsWindow_ || !window_ || !holdsFocus()) return;
    if (focusBefore_ && focusBefore_->window() == window_ && focusBefore_->isVisible() && focusBefore_->isEnabled()) {
        focusBefore_->forceActiveFocus(Qt::PopupFocusReason);
        return;
    }
    if (setup_.fallbackFocus) setup_.fallbackFocus();
}

void CommandPanel::leave()
{
    if (ownsWindow_) {
        if (window_) window_->hide();
        deleteLater();
    } else QMetaObject::invokeMethod(content_, "leave");
}

void CommandPanel::gone() { deleteLater(); }

bool CommandPanel::covers(QPointF point) const
{
    if (closing_ || !content_) return false;
    bool covered = false;
    QMetaObject::invokeMethod(content_, "covers", qReturnArg(covered), point);
    return covered;
}

void CommandPanel::refresh()
{
    const QString previous = current_ >= 0 && current_ < rows_.size() ? rows_.at(current_).id : setup_.initial;
    const QPointer<CommandPanel> self(this);
    auto rows = setup_.rows ? std::function(setup_.rows)(QString(query_)) : QVector<PanelRow>{};
    if (!self) return;
    rows_ = std::move(rows);
    rowValues_.clear();
    for (const auto& row : std::as_const(rows_)) {
        rowValues_.append(QVariantMap{{"id", row.id}, {"title", row.title}, {"detail", row.detail}, {"keys", row.keys},
            {"toolTip", row.toolTip}, {"enabled", row.enabled}, {"symbol", row.symbol}});
    }
    emit rowsChanged();
    int index = -1;
    for (int row = 0; row < rows_.size(); ++row) if (rows_.at(row).id == previous && rows_.at(row).enabled) index = row;
    if (index < 0) for (int row = 0; row < rows_.size() && index < 0; ++row) if (rows_.at(row).enabled) index = row;
    current_ = -2; // Force the notification for a list that changed.
    setCurrent(index);
}

QString CommandPanel::acceptableId(int index) const
{
    if (index < 0 || index >= rows_.size() || !rows_.at(index).enabled) return {};
    const auto id = rows_.at(index).id;
    return !setup_.acceptable || setup_.acceptable(id) ? id : QString{};
}

void CommandPanel::search(const QString& query)
{
    if (query_ == query) return;
    query_ = query;
    if (setup_.bestFirst) current_ = -1;
    refresh();
}

void CommandPanel::move(int step)
{
    if (rows_.isEmpty() || !step) return;
    const int direction = step > 0 ? 1 : -1;
    int row = current_ >= 0 ? current_ : (step > 0 ? -1 : int(rows_.size()));
    int remaining = std::abs(step), selected = -1;
    while (row + direction >= 0 && row + direction < rows_.size()) {
        row += direction;
        if (!rows_.at(row).enabled) continue;
        selected = row;
        if (--remaining == 0) break;
    }
    if (selected >= 0) setCurrent(selected);
}

void CommandPanel::select(int index)
{
    if (index >= 0 && index < rows_.size() && rows_.at(index).enabled) setCurrent(index);
}

void CommandPanel::setCurrent(int index)
{
    if (current_ == index) return;
    current_ = index;
    emit currentChanged();
}

void CommandPanel::accept() { activate(current_); }

void CommandPanel::activate(int index)
{
    const auto id = closing_ ? QString() : acceptableId(index); // Its rows are still there as it leaves.
    if (id.isEmpty()) return;
    const auto accepted = setup_.accepted;
    closing_ = true;
    if (qApp) qApp->removeEventFilter(this);
    // The choice runs after this input returns, and may close the owner;
    // the panel goes after it. Hiding an active window first would hand the
    // activation back to its owner, ahead of a window the choice shows.
    giveFocusBack();
    QMetaObject::invokeMethod(qApp, [accepted, id, self = QPointer<CommandPanel>(this)] {
        if (accepted) accepted(id);
        if (self) self->leave();
    }, Qt::QueuedConnection);
}

void CommandPanel::close()
{
    if (std::exchange(closing_, true)) return;
    if (qApp) qApp->removeEventFilter(this);
    giveFocusBack();
    leave();
}

bool CommandPanel::eventFilter(QObject* watched, QEvent* event)
{
    if (closing_ || !window_ || !window_->isVisible()) return false;
    // Esc closes and the list keys move the selection from any control of
    // the panel.
    if (watched == window_ && event->type() == QEvent::KeyPress && (ownsWindow_ || holdsFocus())) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Escape) { close(); return true; }
        if ((key->modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier) {
            const int step = key->key() == Qt::Key_Down ? 1 : key->key() == Qt::Key_Up ? -1
                : key->key() == Qt::Key_PageDown ? 8 : key->key() == Qt::Key_PageUp ? -8 : 0;
            if (step) { move(step); return true; }
        }
    }
    if (!options_.dismissOnOutsidePress) return false;
    if (event->type() == QEvent::ApplicationDeactivate) close();
    else if (auto* target = qobject_cast<QWindow*>(watched); target && event->type() == QEvent::MouseButtonPress)
        dismissOnPress(target, static_cast<QMouseEvent*>(event)->globalPosition());
    return false;
}

// The press still reaches its own target; only the panel goes.
void CommandPanel::dismissOnPress(QWindow* target, QPointF global)
{
    if (target == window_) {
        if (!ownsWindow_ && !covers(window_->mapFromGlobal(global))) close();
        return;
    }
    // A popup the panel opened, as a field's menu, is part of it.
    if (ownsWindow_ || target->type() == Qt::Popup) {
        for (auto* owner = target; owner; owner = owner->transientParent()) if (owner == window_) return;
    }
    close();
}

} // namespace window_system::quick
