// SPDX-License-Identifier: MIT
#include "window_manager_p.hpp"
#include "chrome/strip_layout_state.hpp"
#include "chrome/toolbar_editor.hpp"
#include "commands/dialogs.hpp"
#include "size_limits.hpp"

#include <QCoreApplication>
#include <QJsonArray>
#include <QSet>
#include <algorithm>

namespace window_system {
namespace {
constexpr qsizetype maximumDefinitions = 128;
constexpr qsizetype maximumToolbarCommands = 256;
constexpr int maximumToolbarRow = 256;
constexpr qsizetype maximumTextLength = 65536;

bool validId(const QString &id) {
    if (id.isEmpty() || id.size() > 256 || id.trimmed() != id)
        return false;
    for (const auto ch : id)
        if (ch.isSpace() || ch.isNull() || ch.category() == QChar::Other_Control)
            return false;
    return true;
}

bool builtinToolbar(const QString &id) {
    return id == QStringLiteral("menu") || id == QStringLiteral("floating-menu") ||
           id == QStringLiteral("title") || id == QStringLiteral("tabs") || id == QStringLiteral("status") ||
           isBlankStrip(id) || isPanelStrip(id);
}

bool validToolbar(const CommandToolbar &toolbar, const CommandRegistry &commands) {
    if (!validId(toolbar.id) || builtinToolbar(toolbar.id) || toolbar.title.size() > maximumTextLength ||
        toolbar.commands.isEmpty() || toolbar.commands.size() > maximumToolbarCommands || toolbar.row < 0 ||
        toolbar.row > maximumToolbarRow ||
        (toolbar.area != ToolbarArea::Top && toolbar.area != ToolbarArea::Bottom))
        return false;
    QSet<QString> seen;
    for (const auto &command : toolbar.commands) {
        if (!commands.find(command) || seen.contains(command))
            return false;
        seen.insert(command);
    }
    return true;
}

QJsonObject withoutToolbar(QJsonObject layout, const QString &id) {
    auto settings = layout.value(QStringLiteral("strips")).toObject();
    settings.remove(id);
    layout.insert(QStringLiteral("strips"), settings);
    for (const auto *field : {"top", "bottom"}) {
        auto rows = layout.value(field).toArray();
        for (auto row : rows) {
            QJsonArray kept;
            for (const auto entry : row.toArray()) if (entry.toString() != id) kept.append(entry);
            row = kept;
        }
        layout.insert(field, rows);
    }
    return layout;
}
} // namespace

bool WindowManager::registerToolbar(CommandToolbar toolbar) {
    if (!validToolbar(toolbar, d->commands) || d->customToolbars.size() >= maximumDefinitions)
        return false;
    for (const auto &existing : d->customToolbars)
        if (existing.id == toolbar.id)
            return false;
    const auto id = toolbar.id;
    d->customToolbars.append(std::move(toolbar));
    const QPointer<WindowManager> self(this);
    emit layoutChanged();
    return self && std::any_of(d->customToolbars.cbegin(), d->customToolbars.cend(),
                               [&](const auto &item) { return item.id == id; });
}

bool WindowManager::updateToolbar(CommandToolbar toolbar) {
    if (!validToolbar(toolbar, d->commands))
        return false;
    const auto found = std::find_if(d->customToolbars.begin(), d->customToolbars.end(),
                                    [&](const auto &entry) { return entry.id == toolbar.id; });
    if (found == d->customToolbars.end())
        return false;
    if (*found == toolbar)
        return true;
    *found = std::move(toolbar);
    const QPointer<WindowManager> self(this);
    emit layoutChanged();
    return !self.isNull();
}

bool WindowManager::removeToolbar(const QString &id) {
    const auto found = std::find_if(d->customToolbars.begin(), d->customToolbars.end(),
                                    [&](const auto &item) { return item.id == id; });
    if (found == d->customToolbars.end())
        return false;
    d->customToolbars.erase(found);
    for (auto &profile : d->toolbarProfiles)
        profile = withoutToolbar(profile, id);
    // Every window's layouts, current and inactive kinds alike; an empty one
    // still means the defaults.
    for (auto &layouts : d->toolbarLayouts)
        for (auto &layout : layouts)
            if (!layout.isEmpty())
                layout = withoutToolbar(layout, id);
    const QPointer<WindowManager> self(this);
    emit layoutChanged();
    return !self.isNull();
}

QVector<CommandToolbar> WindowManager::toolbars() const { return d->customToolbars; }

QJsonObject WindowManager::toolbarLayout(WindowId window) {
    const auto *record = d->model.window(window);
    Q_ASSERT(record);
    auto &layouts = d->toolbarLayouts[window];
    if (!layouts.contains(record->kind))
        layouts.insert(record->kind, d->toolbarProfiles.value(record->kind));
    return layouts.value(record->kind);
}

void WindowManager::commitToolbarLayout(WindowId window, const QJsonObject &before, const QJsonObject &after) {
    const auto *record = d->model.window(window);
    if (!record)
        return;
    d->toolbarLayouts[window].insert(record->kind, after);
    // Only the edited fields reach the kind's profile, keeping newer edits
    // made in other windows.
    d->toolbarProfiles.insert(record->kind, mergeToolbarEdit(d->toolbarProfiles.value(record->kind), before, after));
    emit layoutChanged();
}

ToolbarEditor *WindowManager::toolbarEditor(WindowId window) const {
    return d->toolbarEditors ? d->toolbarEditors(window) : nullptr;
}

void WindowManager::offerChoices(const CommandContext &context, const QString &command, const CommandChoices &choices) {
    if (!d->model.window(context.window) || choices.isEmpty())
        return;
    emit userAsked(commands().find(command)->title);
    emit choicesOffered(context, command, choices);
}

std::optional<ToolbarState> WindowManager::toolbarState(WindowId window, const QString &id) const {
    const auto *editor = toolbarEditor(window);
    return editor ? editor->toolbarState(id) : std::nullopt;
}

bool WindowManager::setToolbarVisible(WindowId window, const QString &id, bool visible) {
    auto *editor = toolbarEditor(window);
    return editor && editor->setToolbarVisible(id, visible);
}
bool WindowManager::setToolbarWidth(WindowId window, const QString &id, int width) {
    if (width < -1 || width > maximumSize)
        return false;
    auto *editor = toolbarEditor(window);
    return editor && (width == -1 ? editor->resetToolbarWidth(id) : editor->setToolbarWidth(id, width));
}
bool WindowManager::resetToolbarWidth(WindowId window, const QString &id) {
    auto *editor = toolbarEditor(window);
    return editor && editor->resetToolbarWidth(id);
}
bool WindowManager::addToolbarBlank(WindowId window, const QString &after) {
    auto *editor = toolbarEditor(window);
    return editor && editor->addToolbarBlank(after);
}
bool WindowManager::removeToolbarBlank(WindowId window, const QString &id) {
    auto *editor = toolbarEditor(window);
    return editor && editor->removeToolbarBlank(id);
}
bool WindowManager::setToolbarItemVisible(WindowId window, const QString &id, const QString &item,
                                          bool visible) {
    auto *editor = toolbarEditor(window);
    return editor && editor->setToolbarItemVisible(id, item, visible);
}
bool WindowManager::setToolbarsLocked(WindowId window, bool locked) {
    const QPointer<WindowManager> self(this);
    auto *editor = toolbarEditor(window);
    if (!editor)
        return false;
    editor->setToolbarsLocked(locked);
    return !self.isNull();
}
bool WindowManager::toolbarsLocked(WindowId window) const {
    const auto *editor = toolbarEditor(window);
    return editor && editor->toolbarsLocked();
}
bool WindowManager::moveToolbar(WindowId window, const QString &stripId, ToolbarArea area, int row, int index) {
    if (row < 0 || index < -1 || (area != ToolbarArea::Top && area != ToolbarArea::Bottom))
        return false;
    auto *editor = toolbarEditor(window);
    if (!editor || !editor->toolbarIds().contains(stripId))
        return false;
    const auto rows = editor->toolbarRows(area);
    // A new row can only be appended. Reject gaps and untrusted huge indices
    // before the presentation creates rows or cancels an active drag.
    if (row > rows.size())
        return false;
    const int count = row < rows.size() ? int(rows.at(row).size()) : 0;
    if (index > count)
        return false;
    return editor->moveToolbar(stripId, area, row, index < 0 ? count : index);
}

bool WindowManager::registerStatusItem(StatusItem item) {
    if (!validId(item.id) || statusItemIds().contains(item.id) ||
        d->customStatusItems.size() >= maximumDefinitions || item.text.size() > maximumTextLength ||
        item.tooltip.size() > maximumTextLength || (!item.command.isEmpty() && !validId(item.command)))
        return false;
    d->customStatusItems.append(std::move(item));
    const QPointer<WindowManager> self(this);
    emit statusChanged({});
    return !self.isNull();
}
bool WindowManager::removeStatusItem(const QString &id) {
    const auto found = std::find_if(d->customStatusItems.begin(), d->customStatusItems.end(),
                                    [&](const auto &item) { return item.id == id; });
    if (found == d->customStatusItems.end())
        return false;
    d->customStatusItems.erase(found);
    for (auto &options : d->options)
        options.hiddenStatusItems.removeAll(id);
    const QPointer<WindowManager> self(this);
    emit statusChanged({});
    if (!self)
        return false;
    emit layoutChanged();
    return !self.isNull();
}
QVector<StatusItem> WindowManager::statusItems() const { return d->customStatusItems; }
QStringList WindowManager::statusItemIds() const {
    // The built-in items: the status message and the workspace.
    QStringList result{QStringLiteral("message"), QStringLiteral("workspace")};
    for (const auto &item : d->customStatusItems)
        result.append(item.id);
    return result;
}
bool WindowManager::setStatusItemText(const QString &id, QString text, QString tooltip) {
    if (text.size() > maximumTextLength || tooltip.size() > maximumTextLength)
        return false;
    const auto found = std::find_if(d->customStatusItems.begin(), d->customStatusItems.end(),
                                    [&](const auto &item) { return item.id == id; });
    if (found == d->customStatusItems.end())
        return false;
    found->text = std::move(text);
    found->tooltip = std::move(tooltip);
    const QPointer<WindowManager> self(this);
    emit statusChanged({});
    return !self.isNull();
}

bool WindowManager::renameTab(TabId tab, const QString& name) {
    if (!d->model.tab(tab) || name.size() > maximumTextLength)
        return false;
    for (const auto pane : d->model.panes(tab))
        d->descriptors[pane].name = name;
    refresh();
    return true;
}

bool WindowManager::setWindowTitle(WindowId window, QString title) {
    if (!d->model.window(window) || title.size() > maximumTextLength)
        return false;
    auto options = d->options.value(window);
    options.title = std::move(title);
    d->options.insert(window, options);
    const QPointer<WindowManager> self(this);
    emit layoutChanged();
    return !self.isNull();
}

void WindowManager::registerCustomChromeCommands() {
    const QPointer<WindowManager> owner(this);
    const auto hasWindow = [owner](const CommandContext &c) {
        return owner && owner->model().window(c.window);
    };
    const auto registerCommand = [this, &hasWindow](QString id, QString title,
                                                    std::function<bool(const CommandContext &)> run,
                                                    QVector<CommandArgument> arguments) {
        d->commands.add({.id = std::move(id),
                         .title = std::move(title),
                         .category = QStringLiteral("view"),
                         .enabled = hasWindow,
                         .execute = std::move(run),
                         .arguments = std::move(arguments)});
    };
    const CommandArgument argStrip{QStringLiteral("strip"), CommandArgument::Type::Id,
                                   QCoreApplication::translate("WindowSystem", "Toolbar strip ID."), {}, true};
    registerCommand(QStringLiteral("window.toolbar.setVisible"),
                    QCoreApplication::translate("WindowSystem", "Set toolbar visibility"),
                    [owner](const CommandContext &c) {
                        return owner && owner->setToolbarVisible(c.window, c.args.value("strip").toString(),
                                                        c.args.value("visible").toBool());
                    },
                    {argStrip,
                     {QStringLiteral("visible"), CommandArgument::Type::Boolean,
                      QCoreApplication::translate("WindowSystem", "Whether the toolbar strip is visible."), {}, true}});
    registerCommand(QStringLiteral("window.setTitle"),
                    QCoreApplication::translate("WindowSystem", "Set window title"),
                    [owner](const CommandContext &c) {
                        return owner && owner->setWindowTitle(c.window, c.args.value("title").toString());
                    },
                    {{QStringLiteral("title"), CommandArgument::Type::Text,
                      QCoreApplication::translate("WindowSystem", "New window title."), {}, true}});
    registerCommand(
        QStringLiteral("window.toolbar.setWidth"),
        QCoreApplication::translate("WindowSystem", "Set toolbar width"),
        [owner](const CommandContext &c) {
            return owner && owner->setToolbarWidth(c.window, c.args.value("strip").toString(), c.args.value("width").toInt());
        },
        {argStrip,
         {QStringLiteral("width"), CommandArgument::Type::Integer,
          QCoreApplication::translate("WindowSystem", "Toolbar width in logical pixels, or -1 to reset."), {}, true}});
    const auto registerStripCommand = [&](QString id, QString title, QString stripDescription,
                                          bool (WindowManager::*run)(WindowId, const QString &)) {
        registerCommand(
            std::move(id), std::move(title),
            [owner, run](const CommandContext &c) {
                return owner && (owner->*run)(c.window, c.args.value("strip").toString());
            },
            {{QStringLiteral("strip"), CommandArgument::Type::Id, std::move(stripDescription), {}, true}});
    };
    registerStripCommand(QStringLiteral("window.toolbar.addBlank"),
                         QCoreApplication::translate("WindowSystem", "Add spacer after toolbar"),
                         QCoreApplication::translate("WindowSystem", "Toolbar strip ID after which to add a spacer."),
                         &WindowManager::addToolbarBlank);
    registerStripCommand(QStringLiteral("window.toolbar.removeBlank"),
                         QCoreApplication::translate("WindowSystem", "Remove toolbar spacer"),
                         QCoreApplication::translate("WindowSystem", "Spacer strip ID to remove."),
                         &WindowManager::removeToolbarBlank);
    registerCommand(QStringLiteral("window.toolbar.setItemVisible"),
                    QCoreApplication::translate("WindowSystem", "Set toolbar button visibility"),
                    [owner](const CommandContext &c) {
                        return owner && owner->setToolbarItemVisible(c.window, c.args.value("strip").toString(),
                                                            c.args.value("item").toString(),
                                                            c.args.value("visible").toBool());
                    },
                    {argStrip,
                     {QStringLiteral("item"), CommandArgument::Type::Id,
                      QCoreApplication::translate("WindowSystem", "Toolbar button command ID."), {}, true},
                     {QStringLiteral("visible"), CommandArgument::Type::Boolean,
                      QCoreApplication::translate("WindowSystem", "Whether the toolbar button is visible."), {}, true}});
    d->commands.add({.id = QStringLiteral("window.statusItem.setText"),
                     .title = QCoreApplication::translate("WindowSystem", "Set status item text"),
                     .category = QStringLiteral("view"),
                     .execute = [owner](const CommandContext &c) {
                         return owner && owner->setStatusItemText(c.args.value("item").toString(),
                                                         c.args.value("text").toString(),
                                                         c.args.value("tooltip").toString());
                     },
                     .arguments = {{QStringLiteral("item"), CommandArgument::Type::Id,
                                    QCoreApplication::translate("WindowSystem", "Status bar item ID."), {}, true},
                                   {QStringLiteral("text"), CommandArgument::Type::Text,
                                    QCoreApplication::translate("WindowSystem", "Status item text; empty hides it."), {}, true},
                                   {QStringLiteral("tooltip"), CommandArgument::Type::Text,
                                    QCoreApplication::translate("WindowSystem", "Tooltip text for the status item.")}}});
    d->commands.add({.id = QStringLiteral("tab.rename"),
                     .title = QCoreApplication::translate("WindowSystem", "Rename tab…"),
                     .category = QStringLiteral("layout"),
                     .enabled = [owner](const CommandContext &c) { return owner && owner->model().tab(c.tab); },
                     .execute = [owner](const CommandContext &c) {
                         if (!owner)
                             return false;
                         if (c.args.contains("title"))
                             return owner->renameTab(c.tab, c.args.value("title").toString());
                         const auto *tab = owner->model().tab(c.tab);
                         if (!tab)
                             return false;
                         const auto id = c.tab;
                         if (owner->d->nameInPlace && owner->d->nameInPlace(owner->model().group(owner->model().groupForTab(id))->windowId, id))
                             return true;
                         return askForText(*owner, c.window, QStringLiteral("RenameTabDialog"),
                             QCoreApplication::translate("WindowSystem", "Rename tab…"), QCoreApplication::translate("WindowSystem", "Tab name (empty: what its content is called)"), tab->title,
                             [owner, id] { return owner && owner->model().tab(id); },
                             [owner, id, shown = tab->title](const QString& name) { if (owner && name != shown) owner->renameTab(id, name); });
                     },
                     .arguments = {{QStringLiteral("title"), CommandArgument::Type::Text,
                                    QCoreApplication::translate("WindowSystem", "New tab title (empty to use the content's title); asks when omitted.")}}});
}

} // namespace window_system
