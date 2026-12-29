// SPDX-License-Identifier: MIT
#pragma once

#include "platform/keyboard_cues.hpp"

#include "commands/menu_description.hpp"
#include <QHash>
#include <QPointer>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>
#include <functional>
#include <memory>

namespace window_system::quick {

class PopupMenu;

// The caller resolves state and structure; the adapter retains unchanged rows
// while adding or retiring only the input objects whose identity changed.
class MenuEntry final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by a menu session")
    Q_PROPERTY(QString title READ title NOTIFY changed)
    // Shown as it is: no access key is marked in it.
    Q_PROPERTY(bool literal READ literal CONSTANT)
    Q_PROPERTY(QString id READ id CONSTANT)
    Q_PROPERTY(QString shortcut READ shortcut NOTIFY changed)
    // Of the one it turns into, or has turned from, while the menu is open.
    Q_PROPERTY(QString otherTitle READ otherTitle NOTIFY changed)
    Q_PROPERTY(QString otherShortcut READ otherShortcut NOTIFY changed)
    Q_PROPERTY(QString iconName READ iconName NOTIFY changed)
    Q_PROPERTY(QString label READ label NOTIFY changed)
    Q_PROPERTY(QColor marker READ marker CONSTANT)
    Q_PROPERTY(QVariantList rowActions READ rowActions CONSTANT)
    Q_PROPERTY(QString tooltip READ tooltip NOTIFY changed)
    Q_PROPERTY(bool visible READ visible NOTIFY changed)
    Q_PROPERTY(bool enabled READ enabled NOTIFY changed)
    Q_PROPERTY(bool checkable READ checkable NOTIFY changed)
    Q_PROPERTY(bool checked READ checked NOTIFY changed)
    // What a row of tiles consists of.
    Q_PROPERTY(QList<window_system::quick::MenuEntry*> tiles READ tiles NOTIFY tilesChanged)
public:
    MenuEntry(MenuItemDescription description, PopupMenu& owner);
    QString title() const { return action().title; }
    bool literal() const { return description_.kind == MenuItemDescription::Kind::Tab; }
    QString id() const { return description_.id; }
    QString shortcut() const { return action().shortcut; }
    QString otherTitle() const { return other().title; }
    QString otherShortcut() const { return other().shortcut; }
    QString iconName() const;
    QString label() const { return description_.label; }
    QColor marker() const { return description_.marker.isValid() ? description_.marker : QColor(Qt::transparent); }
    QVariantList rowActions() const;
    QString tooltip() const { return description_.tooltip; }
    bool visible() const { return action().visible; }
    bool enabled() const { return action().enabled; }
    bool checkable() const { return action().checkable; }
    bool checked() const { return action().checked.value_or(false); }
    const QList<MenuEntry*>& tiles() const { return tiles_; }
    const QVector<MenuItemDescription>& childDescriptions() const { return description_.children; }
    void updateDescription(MenuItemDescription description);
    void setAlternate(bool shown);
    Q_INVOKABLE void activate();
    Q_INVOKABLE void activateAction(const QString& action);
signals:
    void changed();
    void tilesChanged();
private:
    void syncTiles();
    const CommandActionDescription& action() const { return alternate_ ? description_.alternateAction : description_.action; }
    const CommandActionDescription& other() const { return alternate_ ? description_.action : description_.alternateAction; }
    MenuItemDescription description_;
    bool alternate_ = false;
    PopupMenu& owner_;
    QList<MenuEntry*> tiles_;
};

// One retained tree of menus, either as macOS has them or as those of iPadOS
// that come out of glass. Quick Controls owns popup capture, cascades,
// scrolling and key routing. This session owns only the description.
class PopupMenu final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by the window adapter")
    Q_PROPERTY(bool mnemonicsShown READ mnemonicsShown NOTIFY mnemonicsShownChanged)
public:
    explicit PopupMenu(QObject* parent = nullptr);
    ~PopupMenu() override;
    bool open(QQuickItem* anchor, QPointF globalPosition, const QVector<MenuItemDescription>& items);
    // Drops the menu from a trigger rectangle in global coordinates: left
    // edges below it, or right edges above it where
    // the trigger's screen has no room.
    bool open(QQuickItem* anchor, const QRectF& trigger, const QVector<MenuItemDescription>& items);
    // Out of `button`: with what is on it, `face`, that turns into the menu, and
    // without it stays, and the menu comes out beside it.
    bool openFrom(QQuickItem* button, QQuickItem* face, const QVector<MenuItemDescription>& items);
    void selectFirst();
    void dismiss();
    bool isOpen() const;
    [[nodiscard]] QRectF lastActivatedRect() const { return lastActivatedRect_; }
    // Whether titles underline their access keys: when the system asks for
    // it, or while the keyboard drives the menus.
    void setMnemonicsShown(bool shown);
    [[nodiscard]] bool mnemonicsShown() const { return mnemonicsShown_; }
    void activate(const MenuItemDescription& item, const MenuEntry* entry = nullptr);
    void activateAction(const MenuItemDescription& item, const QString& action);
    void setRefreshHandler(std::function<QVector<MenuItemDescription>()> handler);
    // Left or right in the first menu, where that leads out of it.
    std::function<void(bool forward)> sideways;
    Q_INVOKABLE void finished();
    Q_INVOKABLE void prepareSubmenu(QObject* submenu);
public slots:
    void requestRefresh();
    void requestCatalogRefresh();
signals:
    void mnemonicsShownChanged();
    // The pointer is there, in the window, while a menu that came out beside its
    // button is open.
    void pointed(QPointF scene);
    // It is no longer open but may still be seen, until closed().
    void leaving();
    void triggered(window_system::MenuItemDescription item);
    void rowActionTriggered(window_system::MenuItemDescription item, QString action);
    void closed();
protected:
    bool eventFilter(QObject* object, QEvent* event) override;
private:
    struct Row {
        QStringList key;
        QPointer<MenuEntry> entry;
        QPointer<QQuickItem> item;
        QPointer<QObject> submenu;
        QVector<Row> children;
        bool childrenPrepared = false;
    };
    QObject* buildMenu(MenuEntry* entry, QObject* parent);
    void prepare(Row& row);
    Row createRow(QObject* menu, const MenuItemDescription& item, int index);
    void syncMenu(QObject* menu, QVector<Row>& rows, const QVector<MenuItemDescription>& items);
    void removeRow(QObject* menu, const Row& row);
    // Where the keys of a menu arrive.
    void watchKeys(QObject* menu);
    void closeWithWindow(QQuickItem* item);
    void setAlternates(bool shown);
    void refresh();
    void queueRefresh(bool force);
    bool fromGlass_ = false;
    bool mnemonicsShown_ = keyboardCuesAlwaysShown();
    bool alternates_ = false;
    QRectF lastActivatedRect_;
    std::unique_ptr<QObject> menu_;
    QHash<QObject*, QPointer<QObject>> keyReceivers_;
    QVector<Row> rows_;
    std::function<QVector<MenuItemDescription>()> refreshHandler_;
    bool refreshing_ = false, refreshQueued_ = false, forceRefresh_ = false;
};

} // namespace window_system::quick
