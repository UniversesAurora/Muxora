// SPDX-License-Identifier: MIT
#include "popup_menu.hpp"
#include "platform/keyboard_cues.hpp"
#include "qml_scene_component.hpp"
#include <glass_ui/context_menu.hpp>
#include <QtMath>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QScreen>
#include <QTimer>
#include <algorithm>
#include <utility>

namespace window_system::quick {
namespace {
QObject* create(SceneComponent kind, const QVariantMap& properties, QObject* parent)
{
    auto& source = sceneComponent(kind);
    auto* object = source.createWithInitialProperties(properties);
    if (!object) qFatal("Cannot create Quick menu: %s", qPrintable(source.errorString()));
    object->setParent(parent);
    QQmlEngine::setObjectOwnership(object, QQmlEngine::CppOwnership);
    return object;
}

QStringList rowKey(const MenuItemDescription& item, int ordinal)
{
    auto key = QStringList{QString::number(int(item.kind)) + QLatin1Char(':')
        + (item.id.isEmpty() ? QString::number(ordinal) : item.id)};
    // Contributed submenus share a type ID; their paths distinguish siblings.
    key.append(item.path);
    // A tab row builds its buttons and marker once; a change replaces it.
    for (const auto& action : item.rowActions) key.append(action.id);
    if (item.marker.isValid()) key.append(item.marker.name(QColor::HexArgb));
    return key;
}

bool hasContent(const QVector<MenuItemDescription>& items)
{
    return std::ranges::any_of(items, [](const auto& item) {
        return item.action.visible && item.kind != MenuItemDescription::Kind::Separator;
    });
}

} // namespace

MenuEntry::MenuEntry(MenuItemDescription description, PopupMenu& owner)
    : QObject(&owner), description_(std::move(description)), owner_(owner)
{
    syncTiles();
}
void MenuEntry::syncTiles()
{
    if (description_.kind != MenuItemDescription::Kind::Tiles) return;
    const auto& now = description_.children;
    for (int index = 0; index < std::min(now.size(), tiles_.size()); ++index) tiles_.at(index)->updateDescription(now.at(index));
    if (now.size() == tiles_.size()) return;
    while (tiles_.size() > now.size()) tiles_.takeLast()->deleteLater();
    while (tiles_.size() < now.size()) {
        tiles_.append(new MenuEntry(now.at(tiles_.size()), owner_));
        tiles_.last()->setParent(this);
    }
    emit tilesChanged();
}
// The color of a tab colors its icon, so that there must be one.
QString MenuEntry::iconName() const
{
    return description_.iconName.isEmpty() && description_.marker.isValid() ? QStringLiteral("window") : description_.iconName;
}
QVariantList MenuEntry::rowActions() const
{
    QVariantList result;
    for (const auto& action : description_.rowActions)
        result.append(QVariantMap{{"id", action.id}, {"iconName", action.iconName}, {"tooltip", action.tooltip}, {"hoverOnly", action.hoverOnly}});
    return result;
}
void MenuEntry::activate()
{
    auto chosen = description_;
    if (alternate_) {
        chosen.id = chosen.commandId = description_.alternateId;
        chosen.action = description_.alternateAction;
    }
    owner_.activate(chosen, this);
}
void MenuEntry::setAlternate(bool shown)
{
    shown = shown && !description_.alternateId.isEmpty();
    if (std::exchange(alternate_, shown) != shown) emit changed();
}
void MenuEntry::activateAction(const QString& action) { owner_.activateAction(description_, action); }
void MenuEntry::updateDescription(MenuItemDescription next)
{
    const bool updated = description_.action != next.action || description_.alternateAction != next.alternateAction
        || description_.tooltip != next.tooltip || description_.iconName != next.iconName || description_.label != next.label;
    description_ = std::move(next);
    alternate_ = alternate_ && !description_.alternateId.isEmpty();
    syncTiles();
    if (updated) emit changed();
}

PopupMenu::PopupMenu(QObject* parent) : QObject(parent) {}
PopupMenu::~PopupMenu()
{
    dismiss();
    // Window destruction callbacks still remove their entries from the map.
    // Release the QML tree before any session member is destroyed.
    menu_.reset();
}

void PopupMenu::setMnemonicsShown(bool shown)
{
    if (mnemonicsShown_ == shown) return;
    mnemonicsShown_ = shown;
    emit mnemonicsShownChanged();
}

void PopupMenu::setAlternates(bool shown)
{
    if (std::exchange(alternates_, shown) == shown) return;
    const auto update = [&](auto&& visit, const QVector<Row>& rows) -> void {
        for (const auto& row : rows) { row.entry->setAlternate(shown); visit(visit, row.children); }
    };
    update(update, rows_);
}

QObject* PopupMenu::buildMenu(MenuEntry* entry, QObject* parent)
{
    auto* menu = create(fromGlass_ ? SceneComponent::DropSubmenu : SceneComponent::Menu,
        {{"session", QVariant::fromValue(this)}, {"entry", QVariant::fromValue(entry)}}, parent);
    watchKeys(menu);
    return menu;
}

PopupMenu::Row PopupMenu::createRow(QObject* menu, const MenuItemDescription& item, int index)
{
    Row row;
    row.key = rowKey(item, index);
    row.entry = new MenuEntry(item, *this);
    row.entry->setAlternate(alternates_);
    if (item.kind == MenuItemDescription::Kind::Submenu) {
        row.submenu = buildMenu(row.entry, menu);
        QQuickItem* delegate = nullptr;
        QMetaObject::invokeMethod(menu, "insertBranch", Q_RETURN_ARG(QQuickItem*, delegate),
            Q_ARG(int, index), Q_ARG(QObject*, row.submenu.data()));
        row.item = delegate;
    } else {
        const auto kind = item.kind == MenuItemDescription::Kind::Separator ? SceneComponent::MenuSeparator
            : item.kind == MenuItemDescription::Kind::Tiles ? SceneComponent::DropTiles
            : fromGlass_ ? SceneComponent::DropMenuRow : SceneComponent::MenuRow;
        row.item = qobject_cast<QQuickItem*>(create(kind,
            {{"session", QVariant::fromValue(this)}, {"entry", QVariant::fromValue(row.entry.data())}}, menu));
        QMetaObject::invokeMethod(menu, "insertItem", Q_ARG(int, index), Q_ARG(QQuickItem*, row.item.data()));
    }
    if (fromGlass_) row.item->setProperty("windowSystemKeyCapture", true);
    // Controls releases removed delegates later. Their entries must survive
    // until the delegate has stopped referring to the label and QML state.
    connect(row.item, &QObject::destroyed, row.entry, &QObject::deleteLater);
    return row;
}

void PopupMenu::removeRow(QObject* menu, const Row& row)
{
    if (row.submenu) {
        QMetaObject::invokeMethod(row.submenu, "close");
        QMetaObject::invokeMethod(menu, "removeBranch", Q_ARG(QObject*, row.submenu.data()));
        row.submenu->deleteLater();
    } else QMetaObject::invokeMethod(menu, "removeItem", Q_ARG(QQuickItem*, row.item.data()));
}

void PopupMenu::syncMenu(QObject* menu, QVector<Row>& rows, const QVector<MenuItemDescription>& items)
{
    bool structureChanged = rows.size() != items.size();
    for (int index = 0; !structureChanged && index < items.size(); ++index)
        structureChanged = rows.at(index).key != rowKey(items.at(index), index);
    QPointer<QQuickItem> selected;
    if (structureChanged) {
        const int at = menu->property("currentIndex").toInt();
        if (at >= 0 && at < rows.size()) selected = rows.at(at).item;
        // Qt keeps a current-item pointer as well as its numeric index. Clear
        // both before mutation, then restore the surviving identity once.
        QMetaObject::invokeMethod(menu, "clearCurrent");
    }
    auto previous = std::move(rows);
    rows = {};
    rows.reserve(items.size());
    // Contributions may repeat a sibling's key. find() returns the latest
    // insertion, so inserting backwards reuses equal rows in their order.
    QMultiHash<QStringList, int> remaining;
    for (int index = int(previous.size()) - 1; index >= 0; --index) remaining.insert(previous.at(index).key, index);
    for (int index = 0; index < items.size(); ++index) {
        const auto& item = items.at(index);
        const auto found = remaining.find(rowKey(item, index));
        if (found == remaining.end()) rows.append(createRow(menu, item, index));
        else {
            auto row = std::move(previous[*found]);
            remaining.erase(found);
            row.entry->updateDescription(item);
            if (row.childrenPrepared) syncMenu(row.submenu, row.children, item.children);
            QMetaObject::invokeMethod(menu, "placeItem", Q_ARG(int, index), Q_ARG(QQuickItem*, row.item.data()));
            rows.append(std::move(row));
        }
    }
    for (const auto index : remaining) removeRow(menu, previous.at(index));
    if (structureChanged) {
        QMetaObject::invokeMethod(menu, "clearCurrent");
        for (int index = 0; selected && index < rows.size(); ++index)
            if (rows.at(index).item == selected && rows.at(index).entry->visible() && rows.at(index).entry->enabled()) {
                menu->setProperty("currentIndex", index);
                break;
            }
    }
}

void PopupMenu::prepare(Row& row)
{
    if (!row.submenu || row.childrenPrepared) return;
    row.childrenPrepared = true;
    syncMenu(row.submenu, row.children, row.entry->childDescriptions());
}

void PopupMenu::prepareSubmenu(QObject* submenu)
{
    const auto find = [&](auto&& visit, QVector<Row>& rows) -> bool {
        for (auto& row : rows) {
            if (row.submenu == submenu) { prepare(row); return true; }
            if (visit(visit, row.children)) return true;
        }
        return false;
    };
    find(find, rows_);
}

void PopupMenu::watchKeys(QObject* menu)
{
    auto* content = menu->property("contentItem").value<QQuickItem*>();
    if (fromGlass_) {
        // It lies in a window that has shortcuts of its own.
        auto* popup = content->parentItem();
        for (auto* item : {content, popup}) item->setProperty("windowSystemKeyCapture", true);
        keyReceivers_.insert(popup, menu);
        connect(popup, &QObject::destroyed, this, [this, popup] { keyReceivers_.remove(popup); });
        popup->installEventFilter(this);
        return;
    }
    connect(content, &QQuickItem::windowChanged, this, [this, menu](QQuickWindow* window) {
        if (!window || window->type() != Qt::Popup) return;
        // Closing a child temporarily mounts its content in the parent's
        // popup window. That window belongs to the parent menu, not this one.
        if (keyReceivers_.contains(window)) return;
        keyReceivers_.insert(window, menu);
        connect(menu, &QObject::destroyed, this, [this, observed = QPointer<QQuickWindow>(window)] {
            if (!observed) return;
            keyReceivers_.remove(observed); observed->removeEventFilter(this);
        });
        connect(window, &QObject::destroyed, this, [this, window] { keyReceivers_.remove(window); });
        window->installEventFilter(this);
    });
}

bool PopupMenu::eventFilter(QObject* object, QEvent* event)
{
    const auto found = keyReceivers_.constFind(object);
    if (found == keyReceivers_.cend()) return QObject::eventFilter(object, event);
    if (event->type() == QEvent::Show)
        setAlternates(QGuiApplication::queryKeyboardModifiers().testFlag(alternateModifier));
    else if ((event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) && static_cast<QKeyEvent*>(event)->key() == alternateKey)
        setAlternates(event->type() == QEvent::KeyPress);
    if (event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent*>(event)->key();
        auto* menu = found->data();
        if (sideways && menu == menu_.get() && (key == Qt::Key_Left || key == Qt::Key_Right)) {
            const int selected = menu->property("currentIndex").toInt();
            const bool entersBranch = key == Qt::Key_Right && selected >= 0 && selected < rows_.size() && rows_.at(selected).submenu;
            if (!entersBranch) { sideways(key == Qt::Key_Right); event->accept(); return true; }
        }
        if (key == Qt::Key_Left || key == Qt::Key_Right) {
            Q_ASSERT(menu);
            bool crossed = false;
            QMetaObject::invokeMethod(menu, "cross", qReturnArg(crossed), key == Qt::Key_Right);
            if (crossed) { event->accept(); return true; }
        }
        if (key == Qt::Key_Home || key == Qt::Key_End) {
            Q_ASSERT(menu);
            QMetaObject::invokeMethod(menu, "selectBoundary", Q_ARG(bool, key == Qt::Key_End));
            event->accept();
            return true;
        }
    }
    return QObject::eventFilter(object, event);
}

void PopupMenu::selectFirst() { QMetaObject::invokeMethod(menu_.get(), "selectBoundary", Q_ARG(bool, false)); }

bool PopupMenu::open(QQuickItem* anchor, QPointF globalPosition, const QVector<MenuItemDescription>& items)
{
    Q_ASSERT(!menu_);
    if (!anchor || !anchor->window() || !hasContent(items)) return false;
    menu_.reset(buildMenu(nullptr, this));
    menu_->setProperty("anchorRect", QRectF());
    menu_->setProperty("pointerAnchor", globalPosition);
    menu_->setProperty("hasPointerAnchor", true);
    closeWithWindow(anchor);
    syncMenu(menu_.get(), rows_, items);
    const auto position = anchor->mapFromGlobal(globalPosition);
    return QMetaObject::invokeMethod(menu_.get(), "showAt", Q_ARG(QQuickItem*, anchor), Q_ARG(QPointF, position));
}

bool PopupMenu::open(QQuickItem* anchor, const QRectF& trigger, const QVector<MenuItemDescription>& items)
{
    Q_ASSERT(!menu_);
    if (!anchor || !anchor->window() || !hasContent(items)) return false;
    menu_.reset(buildMenu(nullptr, this));
    menu_->setProperty("anchorRect", trigger);
    menu_->setProperty("hasPointerAnchor", false);
    closeWithWindow(anchor);
    syncMenu(menu_.get(), rows_, items);
    const auto position = anchor->mapFromGlobal(trigger.bottomLeft());
    return QMetaObject::invokeMethod(menu_.get(), "showAt", Q_ARG(QQuickItem*, anchor), Q_ARG(QPointF, position));
}

bool PopupMenu::openFrom(QQuickItem* button, QQuickItem* face, const QVector<MenuItemDescription>& items)
{
    Q_ASSERT(!menu_);
    if (!button->window() || !hasContent(items)) return false;
    fromGlass_ = true;
    menu_.reset(create(SceneComponent::DropMenu, {{"session", QVariant::fromValue(this)}, {"button", QVariant::fromValue(button)},
        {"face", QVariant::fromValue(face)}, {"keepsButton", face == nullptr}}, this));
    watchKeys(menu_.get());
    closeWithWindow(button);
    // It may go at any time, while the menu lies where the button tells it to.
    connect(button, &QQuickItem::windowChanged, this, [this](QQuickWindow* window) {
        if (window || !menu_) return;
        menu_.reset();
        rows_.clear();
        finished();
    });
    syncMenu(menu_.get(), rows_, items);
    setAlternates(QGuiApplication::queryKeyboardModifiers().testFlag(alternateModifier));
    return QMetaObject::invokeMethod(menu_.get(), "unfold");
}

// Qt Quick releases its popup mouse grab only while the window that took it
// exists. A menu closed after that window began its destruction leaves the
// grab marked as taken: later popups open without one, their modal windows
// disable their owners, and outside clicks go nowhere. Close the menu when its
// window hides, which windows do before they are deleted; once the window
// has dropped the item it is too late to close.
void PopupMenu::closeWithWindow(QQuickItem* item)
{
    connect(item->window(), &QWindow::visibleChanged, menu_.get(), [this, item = QPointer<QQuickItem>(item)](bool visible) {
        if (!visible && item && item->window()) dismiss();
    });
}

void PopupMenu::dismiss()
{
    if (menu_) QMetaObject::invokeMethod(menu_.get(), "dismiss");
}

bool PopupMenu::isOpen() const { return menu_ && menu_->property("showing").toBool(); }

void PopupMenu::setRefreshHandler(std::function<QVector<MenuItemDescription>()> handler)
{
    refreshHandler_ = std::move(handler);
}

void PopupMenu::requestRefresh() { if (isOpen()) queueRefresh(false); }
void PopupMenu::requestCatalogRefresh() { queueRefresh(true); }

void PopupMenu::queueRefresh(bool force)
{
    forceRefresh_ |= force;
    if (refreshQueued_) return;
    refreshQueued_ = true;
    QTimer::singleShot(0, this, [this] {
        refreshQueued_ = false;
        const bool force = std::exchange(forceRefresh_, false);
        if (force || isOpen()) refresh();
    });
}

void PopupMenu::refresh()
{
    if (!menu_ || !refreshHandler_ || refreshing_) return;
    refreshing_ = true;
    const QPointer<PopupMenu> self(this);
    const auto resolve = refreshHandler_;
    const auto items = resolve();
    if (!self) return; // A host query may close the workspace and session.
    syncMenu(menu_.get(), rows_, items);
    refreshing_ = false;
    if (!hasContent(items)) dismiss();
}

void PopupMenu::activateAction(const MenuItemDescription& item, const QString& action)
{
    if (!item.action.visible || !item.action.enabled) return;
    QTimer::singleShot(0, this, [this, item, action] { emit rowActionTriggered(item, action); });
    dismiss();
}

void PopupMenu::activate(const MenuItemDescription& item, const MenuEntry* entry)
{
    if (!item.action.visible || !item.action.enabled || item.kind == MenuItemDescription::Kind::Submenu) return;
    lastActivatedRect_ = {};
    if (entry) {
        const auto find = [&](auto&& visit, const QVector<Row>& rows) -> QQuickItem* {
            for (const auto& row : rows) {
                if (row.entry == entry) return row.item;
                if (row.entry && row.entry->tiles().contains(entry)) return row.item;
                if (auto* found = visit(visit, row.children)) return found;
            }
            return nullptr;
        };
        if (auto* rowItem = find(find, rows_))
            lastActivatedRect_ = glass_ui::visibleItemRect(rowItem);
    }
    // Controls dismisses the menu in its trigger handler. Execute only after
    // that handler returns: a command may close the window and this session.
    QTimer::singleShot(0, this, [this, item] { emit triggered(item); });
}

void PopupMenu::finished()
{
    QTimer::singleShot(0, this, [this] { emit closed(); });
}

} // namespace window_system::quick
