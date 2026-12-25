// SPDX-License-Identifier: MIT
#pragma once

#include "platform/keyboard_cues.hpp"

#include "commands/menu_description.hpp"
#include "menu_bar_overflow.hpp"
#include <window_system/theme.hpp>
#include <QFont>
#include <QHash>
#include <QSet>
#include <QPointer>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>
#include <functional>
#include <memory>

namespace window_system::quick {

class PopupMenu;
class MenuTitleItem;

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
    Q_PROPERTY(QColor marker READ marker CONSTANT)
    Q_PROPERTY(QVariantList rowActions READ rowActions CONSTANT)
    Q_PROPERTY(QString tooltip READ tooltip NOTIFY changed)
    Q_PROPERTY(bool visible READ visible NOTIFY changed)
    Q_PROPERTY(bool enabled READ enabled NOTIFY changed)
    Q_PROPERTY(bool checkable READ checkable NOTIFY changed)
    Q_PROPERTY(bool checked READ checked NOTIFY changed)
    // The title in the menu bar; null for the rows of a menu.
    Q_PROPERTY(QQuickItem* content READ content CONSTANT)
public:
    MenuEntry(MenuItemDescription description, PopupMenu& owner, bool menuBar = false);
    QString title() const { return action().title; }
    bool literal() const { return description_.kind == MenuItemDescription::Kind::Tab; }
    QString id() const { return description_.id; }
    QString shortcut() const { return action().shortcut; }
    QString otherTitle() const { return other().title; }
    QString otherShortcut() const { return other().shortcut; }
    QString iconName() const;
    QColor marker() const { return description_.marker.isValid() ? description_.marker : QColor(Qt::transparent); }
    QVariantList rowActions() const;
    QString tooltip() const { return description_.tooltip; }
    bool visible() const { return action().visible; }
    bool enabled() const { return action().enabled; }
    bool checkable() const { return action().checkable; }
    bool checked() const { return action().checked.value_or(false); }
    QQuickItem* content() const;
    const QVector<MenuItemDescription>& childDescriptions() const { return description_.children; }
    void updateDescription(MenuItemDescription description);
    void setAlternate(bool shown);
    void updatePresentation(const Theme& theme, const QFont& font, bool remeasure);
    void setMnemonicsShown(bool shown);
    Q_INVOKABLE void activate();
    Q_INVOKABLE void activateAction(const QString& action);
signals:
    void changed();
private:
    const CommandActionDescription& action() const { return alternate_ ? description_.alternateAction : description_.action; }
    const CommandActionDescription& other() const { return alternate_ ? description_.action : description_.alternateAction; }
    MenuItemDescription description_;
    bool alternate_ = false;
    PopupMenu& owner_;
    MenuTitleItem* label_;
};

// One retained tree, rooted at a popup or the title's menu bar. Quick Controls
// owns popup capture, cascades, scrolling and key routing.
// This session owns only the description.
class PopupMenu final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by the window adapter")
    Q_PROPERTY(bool mnemonicsShown READ mnemonicsShown NOTIFY mnemonicsShownChanged)
    // The menu bar has these; menus look as GlassUi says.
    Q_PROPERTY(QFont menuFont READ menuFont NOTIFY presentationChanged)
    // Single colors, not a QPalette: QML turns a QPalette property into its own
    // Palette object, which reads the system's colors instead.
    Q_PROPERTY(QColor selection READ selection NOTIFY presentationChanged)
    Q_PROPERTY(QColor hoverFill READ hoverFill NOTIFY presentationChanged)
    Q_PROPERTY(MenuBarOverflow* overflow READ overflow CONSTANT)
public:
    explicit PopupMenu(const Theme& theme, QObject* parent = nullptr);
    ~PopupMenu() override;
    bool open(QQuickItem* anchor, QPoint globalPosition, const QVector<MenuItemDescription>& items);
    // Drops the menu from a trigger rectangle in global coordinates: left
    // edges below it, or right edges above it where
    // the trigger's screen has no room.
    bool open(QQuickItem* anchor, const QRect& trigger, const QVector<MenuItemDescription>& items);
    QQuickItem* createMenuBar(QQuickItem* parent, const QVector<MenuItemDescription>& items);
    void setExcludedRoots(const QStringList& excluded);
    [[nodiscard]] const QVector<MenuItemDescription>& menuBarItems() const { return barItems_; }
    void setPresentation(const Theme& theme);
    void dismiss();
    bool isOpen() const;
    // Whether titles underline their access keys: when the system asks for
    // it, or while the keyboard drives the menus.
    void setMnemonicsShown(bool shown);
    [[nodiscard]] bool mnemonicsShown() const { return mnemonicsShown_; }
    QFont menuFont() const { return font_; }
    QColor selection() const { return theme_.selection; }
    QColor hoverFill() const { return theme_.accentSoft; }
    const Theme& theme() const { return theme_; }
    MenuBarOverflow* overflow() const { return overflow_; }
    void activate(const MenuItemDescription& item);
    void activateAction(const MenuItemDescription& item, const QString& action);
    void setRefreshHandler(std::function<QVector<MenuItemDescription>()> handler);
    Q_INVOKABLE void finished();
    Q_INVOKABLE void prepareSubmenu(QObject* submenu);
public slots:
    void requestRefresh();
    void requestCatalogRefresh();
signals:
    void presentationChanged();
    void mnemonicsShownChanged();
    void contextMenuRequested(QPoint global);
    void triggered(window_system::MenuItemDescription item);
    void rowActionTriggered(window_system::MenuItemDescription item, QString action);
    void closed();
protected:
    bool eventFilter(QObject* object, QEvent* event) override;
private slots:
    void placeDropDown();
private:
    friend class MenuBarOverflow;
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
    Row createRow(QObject* menu, const MenuItemDescription& item, int index, bool menuBar);
    void syncMenu(QObject* menu, QVector<Row>& rows, const QVector<MenuItemDescription>& items, bool menuBar = false);
    void removeRow(QObject* menu, const Row& row);
    void watchWindow(QObject* menu, QQuickItem* content);
    void closeWithWindow(QQuickItem* item);
    void setAlternates(bool shown);
    void refresh();
    void queueRefresh(bool force);
    void syncMenuBar();
    Theme theme_;
    QFont font_;
    qreal scale_ = 1;
    bool mnemonicsShown_ = keyboardCuesAlwaysShown();
    bool alternates_ = false;
    QRect trigger_;
    QPointer<QQuickItem> anchor_;
    std::unique_ptr<QObject> menu_;
    QHash<QObject*, QPointer<QObject>> menuWindows_;
    QVector<Row> rows_;
    MenuBarOverflow* overflow_ = nullptr;
    std::function<QVector<MenuItemDescription>()> refreshHandler_;
    std::function<void(bool)> rootNavigation_;
    std::function<bool(QEvent*)> keyboardHandler_;
    QVector<MenuItemDescription> barItems_;
    QSet<QString> excludedRoots_;
    bool menuBar_ = false, refreshing_ = false, refreshQueued_ = false, forceRefresh_ = false;
};

} // namespace window_system::quick
