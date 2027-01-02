// SPDX-License-Identifier: MIT
#pragma once

#include <window_system/content_options.hpp>
#include <window_system/settings_registry.hpp>
#include <window_system/toolbar_layout.hpp>

#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QStringList>
#include <QVector>
#include <functional>
#include <memory>
#include <optional>

class QQmlEngine;
class QQuickItem;
class QQuickWindow;

namespace window_system {

class WindowManager;

/// A searchable list to choose one item from, looking like the command palette.
struct PickRequest {
    struct Item {
        QString id, title;
        QString detail; ///< Below the title; the search looks in both.
        QString symbol; ///< A name in the SymbolSet of GlassUi.
    };
    QString name; ///< The panel's object name.
    QString title; ///< What the choice does, above the list.
    QString placeholder; ///< Of the search field.
    QVector<Item> items;
    std::function<void(const QString& id)> picked;
    /// What the text in the search field stands for by itself, if anything.
    /// It may be one of the items.
    struct Typed {
        Item item;
        bool first = false; ///< Else it comes after the items that match.
    };
    std::function<std::optional<Typed>(const QString& text)> typed;
};

/// Something of the application among the toolbars, such as a text to write.
/// The user arranges it as they do the others. Windows of the workbench show it
/// from the start, floating ones once the user asks for it.
struct StripRequest {
    QString id;
    QString title; ///< In the menus.
    ToolbarArea area = ToolbarArea::Bottom;
    bool shown = true; ///< From the start; else every window waits to be asked.
    /// Called when a window shows it for the first time. The item lies on a
    /// sheet of glass with corners of half the height of a toolbar. It is never
    /// narrower than its implicitWidth, takes what room there is, and is as
    /// high as its implicitHeight, at least like a toolbar.
    std::function<QQuickItem*(WindowId window)> create;
};

struct ContentSettingsPage {
    QQuickItem* item = nullptr;
    /// Re-reads all values (and rebuilds categories when `includes` changed)
    /// after external changes to the item's own settings.
    std::function<void()> refresh;
};

/// The Qt Quick presentation of a WindowManager. It builds a Quick window for every model window
/// from layoutChanged and turns user input into calls on the manager.
/// Pane content is created once per pane by the content factory and keeps
/// its identity while the pane moves between groups and windows.
class QuickWorkspace final : public QObject {
    Q_OBJECT
public:
    using ContentFactory = std::function<QQuickItem*(const TabOptions&, PaneId)>;

    explicit QuickWorkspace(WindowManager& manager, QObject* parent = nullptr);
    ~QuickWorkspace() override;
    /// The engine of the whole interface, owned by the application. Content
    /// made with it can `import GlassUi`, whose controls have the colors, font
    /// and zoom of the workspace.
    [[nodiscard]] static QQmlEngine& engine();
    /// Set before the first pane needs content. The factory may set the
    /// pane's bars while it creates the content; they show with the page.
    void setContentFactory(ContentFactory factory);
    /// Accepted bars become workspace-owned. Null removes a bar; rejected
    /// items remain caller-owned. Height follows the item's implicitHeight.
    bool setTabBar(TabId tab, QQuickItem* bar, bool top);
    bool setPaneBar(PaneId pane, QQuickItem* bar, bool top);
    /// Before the first window is there.
    void addStrip(StripRequest strip);
    /// Returns at once; false when there is no such window.
    bool pick(WindowId window, PickRequest request);
    /// Builds a settings page for one item's per-content overrides using the
    /// same presentation as the global settings page.
    [[nodiscard]] ContentSettingsPage createContentSettingsPage(PaneId pane, ContentSettingsOptions options);
    [[nodiscard]] QQuickWindow* window(WindowId window) const;
    [[nodiscard]] QQuickItem* content(PaneId pane) const;
    /// What is behind the window shows wherever its content is not opaque, from
    /// now on. That makes the native window anew, so only do it where needed.
    static void letThrough(QQuickWindow& window);
    /// Checks whether the text editor focused in `window` (or before opening a
    /// menu or command panel) can perform `action` ("copy", "paste", "selectAll",
    /// etc.). Nullopt when focus is not in a text editor.
    [[nodiscard]] std::optional<bool> canEditFocusedText(WindowId window, const QString& action) const;
    /// Runs `action` on that focused text editor when enabled.
    bool editFocusedText(WindowId window, const QString& action);

private:
    struct Private;
    std::unique_ptr<Private> d;
    void requestSync();
    void finishProjection();
    void sync();
};

} // namespace window_system
