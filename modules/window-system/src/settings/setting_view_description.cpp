// SPDX-License-Identifier: MIT
#include "setting_description.hpp"
#include "../window_manager_p.hpp"
#include <QCoreApplication>

namespace window_system {
namespace {

QStringList keys(InputMethodScope)
{
    QStringList result;
    for (int i = 0; i <= int(InputMethodScope::Pane); ++i) result << inputMethodScopeKey(InputMethodScope(i));
    return result;
}
QStringList keys(NewTabPosition) { return {"beginning", "beforeActive", "afterActive", "end"}; }
QStringList keys(WindowKind) { return {"workbench", "floating"}; }
QStringList keys(CaptionButtonOrder) { return {"windows", "reversed", "macos"}; }
QStringList keys(ViewMode) { return {{}, "window", "group", "pane"}; }

template <class T>
QString key(T value) { return keys(T{}).value(int(value)); }

void fields(auto& value, auto visit)
{
    visit("window.inputMethodScope", value.inputMethodScope);
    visit("window.newTabPosition", value.newTabPosition);
    visit("window.dragOutsideKind", value.dragOutsideKind);
    visit("window.closeEmptyWorkbench", value.closeEmptyWorkbench);
    visit("window.revealDuringDrag", value.revealDuringDrag);
    visit("window.revealDelayMs", value.revealDelayMs);
    visit("window.hideSingleTabWorkbench", value.hideSingleTabWorkbench);
    visit("window.hideSingleTabFloating", value.hideSingleTabFloating);
    visit("window.hideToolbarOptionsWhenLocked", value.hideToolbarOptionsWhenLocked);
    visit("window.captionButtonOrder", value.captionButtonOrder);
    visit("window.zenFullscreenMode", value.zenFullscreenMode);
}

} // namespace

void declareWindowBehavior(SettingsRegistry& settings)
{
    using Kind = SettingDefinition::Kind;
    const auto choice = [](const QString& label, auto value) {
        return SettingDefinition::Choice{label, key(value)};
    };
    const WindowBehavior defaults;
    settings.add({.category = "window", .id = "window.inputMethodScope",
        .title = QCoreApplication::translate("WindowSystem", "Remember input method for"),
        .description = QCoreApplication::translate("WindowSystem", "Restore the input method and its modes when switching between these areas. Some input methods only allow the keyboard layout to be restored. States are not kept after restarting."),
        .kind = Kind::Choice, .defaultValue = key(defaults.inputMethodScope),
        .choices = {choice(QCoreApplication::translate("WindowSystem", "Application"), InputMethodScope::Application),
            choice(QCoreApplication::translate("WindowSystem", "Workbench window and its floating windows"), InputMethodScope::Window),
            choice(QCoreApplication::translate("WindowSystem", "Each top-level window"), InputMethodScope::FloatingWindow),
            choice(QCoreApplication::translate("WindowSystem", "Tab group"), InputMethodScope::TabGroup),
            choice(QCoreApplication::translate("WindowSystem", "Tab"), InputMethodScope::Tab),
            choice(QCoreApplication::translate("WindowSystem", "Pane"), InputMethodScope::Pane)}});
    settings.add({.category = "window", .id = "window.newTabPosition",
        .title = QCoreApplication::translate("WindowSystem", "New tab position"),
        .description = QCoreApplication::translate("WindowSystem", "Applies to tabs created using the plus button, type menu, or commands."),
        .kind = Kind::Choice, .defaultValue = key(defaults.newTabPosition),
        .choices = {choice(QCoreApplication::translate("WindowSystem", "After the active tab"), NewTabPosition::AfterActive),
            choice(QCoreApplication::translate("WindowSystem", "Before the active tab"), NewTabPosition::BeforeActive),
            choice(QCoreApplication::translate("WindowSystem", "Start of tab group"), NewTabPosition::Beginning),
            choice(QCoreApplication::translate("WindowSystem", "End of tab group"), NewTabPosition::End)}});
    settings.add({.category = "window", .id = "window.dragOutsideKind",
        .title = QCoreApplication::translate("WindowSystem", "Window type for detached tabs"),
        .description = QCoreApplication::translate("WindowSystem", "Choose a floating or workbench window when detaching a tab."),
        .kind = Kind::Choice, .defaultValue = key(defaults.dragOutsideKind),
        .choices = {choice(QCoreApplication::translate("WindowSystem", "Floating window (keeps its owner)"), WindowKind::Floating),
            choice(QCoreApplication::translate("WindowSystem", "Workbench window"), WindowKind::Workbench)}});
    settings.add({.category = "window", .id = "window.closeEmptyWorkbench",
        .title = QCoreApplication::translate("WindowSystem", "When the window becomes empty"),
        .description = QCoreApplication::translate("WindowSystem", "The workbench window remains open while it owns floating windows."),
        .kind = Kind::Choice, .defaultValue = defaults.closeEmptyWorkbench,
        .choices = {{QCoreApplication::translate("WindowSystem", "Keep the empty workbench window"), false}, {QCoreApplication::translate("WindowSystem", "Automatically close the empty workbench window"), true}}});
    settings.add({.category = "window/drag", .id = "window.revealDuringDrag",
        .title = QCoreApplication::translate("WindowSystem", "Reveal target window"),
        .description = QCoreApplication::translate("WindowSystem", "Hover a dragged tab over a target window to bring it forward for dropping."),
        .kind = Kind::Toggle, .defaultValue = defaults.revealDuringDrag});
    settings.add({.category = "window/drag", .id = "window.revealDelayMs",
        .title = QCoreApplication::translate("WindowSystem", "Hover delay"),
        .description = QCoreApplication::translate("WindowSystem", "Delay before bringing an obscured window forward."),
        .kind = Kind::Integer, .defaultValue = defaults.revealDelayMs, .minimum = 200, .maximum = 2000,
        .suffix = QCoreApplication::translate("WindowSystem", " ms")});
    settings.add({.category = "window/display", .id = "window.hideSingleTabWorkbench",
        .title = QCoreApplication::translate("WindowSystem", "Single-tab bar in workbench windows"),
        .description = QCoreApplication::translate("WindowSystem", "Count tabs across the whole window. Pinned panels and auto-hide sidebars remain visible."),
        .kind = Kind::Toggle, .defaultValue = defaults.hideSingleTabWorkbench});
    settings.add({.category = "window/display", .id = "window.hideSingleTabFloating",
        .title = QCoreApplication::translate("WindowSystem", "Single-tab bar in floating windows"),
        .description = QCoreApplication::translate("WindowSystem", "Enabled by default. The tab bar returns when a second tab is added."),
        .kind = Kind::Toggle, .defaultValue = defaults.hideSingleTabFloating});
    settings.add({.category = "window/display", .id = "window.hideToolbarOptionsWhenLocked",
        .title = QCoreApplication::translate("WindowSystem", "Compact locked toolbars"),
        .description = QCoreApplication::translate("WindowSystem", "Hide the options button when toolbars are locked and all buttons are visible. Keep it visible when buttons overflow."),
        .kind = Kind::Toggle, .defaultValue = defaults.hideToolbarOptionsWhenLocked});
    settings.add({.category = "window/display", .id = "window.captionButtonOrder",
        .title = QCoreApplication::translate("WindowSystem", "Window control button order"),
        .description = QCoreApplication::translate("WindowSystem", "The last two align the buttons to the left with Close outermost, for a window controls toolbar in the top-left corner."),
        .kind = Kind::Choice, .defaultValue = key(defaults.captionButtonOrder),
        .choices = {choice(QCoreApplication::translate("WindowSystem", "Windows: Minimize, Maximize, Close (right)"), CaptionButtonOrder::Windows),
            choice(QCoreApplication::translate("WindowSystem", "Reversed: Close, Maximize, Minimize (left)"), CaptionButtonOrder::Reversed),
            choice(QCoreApplication::translate("WindowSystem", "macOS: Close, Minimize, Maximize (left)"), CaptionButtonOrder::MacOS)}});
    settings.add({.category = "window/display", .id = "window.zenFullscreenMode",
        .title = QCoreApplication::translate("WindowSystem", "Default fullscreen scope for Zen mode"),
        .description = QCoreApplication::translate("WindowSystem", "Used when entering Zen mode from a normal window. Keep the current scope if already fullscreen. Exiting Zen mode restores the bars and keeps fullscreen."),
        .kind = Kind::Choice, .defaultValue = key(defaults.zenFullscreenMode),
        .choices = {choice(QCoreApplication::translate("WindowSystem", "Window fullscreen"), ViewMode::WindowFullscreen),
            choice(QCoreApplication::translate("WindowSystem", "Tab group fullscreen"), ViewMode::GroupFullscreen),
            choice(QCoreApplication::translate("WindowSystem", "Pane fullscreen"), ViewMode::PaneFullscreen)}});
}

void readWindowBehavior(const SettingsRegistry& settings, WindowBehavior& value)
{
    fields(value, [&]<class T>(const QString& id, T& field) {
        const auto stored = settings.value(id);
        if constexpr (std::is_enum_v<T>) field = T(keys(T{}).indexOf(stored.toString()));
        else field = stored.toVariant().value<T>();
    });
}

void WindowManager::setBehavior(const WindowBehavior& value)
{
    QJsonObject changes;
    fields(value, [&]<class T>(const QString& id, T field) {
        if constexpr (std::is_enum_v<T>) changes.insert(id, key(field));
        else changes.insert(id, field);
    });
    // The host API clamps the delay. File and editor values must be in range.
    const auto* delay = d->settings.find("window.revealDelayMs");
    changes.insert(delay->id, qBound(int(delay->minimum), value.revealDelayMs, int(delay->maximum)));
    d->settings.setValues(changes);
}

QVector<SettingDescription> describeViewSettings(WindowManager* manager, const std::function<WindowId()>& currentWindow)
{
    const QPointer<WindowManager> owner(manager);
    using Kind = SettingDescription::Kind;
    QVector<SettingDescription> result;
    struct Bar {
        const char* key;
        const char* name;
        bool BarVisibility::*field;
        bool (WindowManager::*write)(WindowId, bool);
    };
    const Bar bars[] = {
        {"toolbars", QT_TRANSLATE_NOOP("WindowSystem", "Toolbars"), &BarVisibility::toolbars, &WindowManager::setToolbarsVisible},
        {"statusBar", QT_TRANSLATE_NOOP("WindowSystem", "Status bar"), &BarVisibility::statusBar, &WindowManager::setStatusBarVisible},
        {"tabBars", QT_TRANSLATE_NOOP("WindowSystem", "Tab bar"), &BarVisibility::tabBars, &WindowManager::setTabBarsVisible},
        {"sideBars", QT_TRANSLATE_NOOP("WindowSystem", "Auto-hide sidebars"), &BarVisibility::sideBars, &WindowManager::setSideBarsVisible}};
    for (const auto& bar : bars) {
        const auto title = QCoreApplication::translate("WindowSystem", bar.name);
        SettingDescription setting{QStringLiteral("window/display"), QStringLiteral("window.visibility.") + QString::fromLatin1(bar.key), title,
            QCoreApplication::translate("WindowSystem", "Bar visibility is independent of fullscreen, applies to the current window, and is saved with the layout. Zen mode temporarily hides every bar."), Kind::Toggle};
        setting.checkLabel = QCoreApplication::translate("WindowSystem", "Show %1").arg(title);
        setting.read = [owner, currentWindow, bar] { return owner && owner->barVisibility(currentWindow()).*bar.field; };
        setting.write = [owner, currentWindow, bar](const QVariant& value) { return owner && (owner.data()->*bar.write)(currentWindow(), value.toBool()); };
        setting.enabled = [owner, currentWindow] { return owner && owner->model().window(currentWindow()); };
        result.append(std::move(setting));
    }
    return result;
}

} // namespace window_system
