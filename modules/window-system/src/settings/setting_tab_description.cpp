// SPDX-License-Identifier: MIT
#include "setting_description.hpp"
#include "../window_manager_p.hpp"
#include "style/tab_appearance_p.hpp"
#include <QCoreApplication>

namespace window_system {
namespace {

const QStringList& keys(TabBarPlacement) { return tabBarPlacementNames(); }
const QStringList& keys(TabRowExpansion) { return tabRowExpansionNames(); }
QStringList keys(StickyTabSizing) { return {"normal", "compact", "shrink"}; }
QStringList keys(StickyTabCloseGuard) { return {"keyboardAndMouse", "keyboard", "mouse", "never"}; }

template <class T>
QString key(T value) { return keys(T{}).value(int(value)); }

void fields(auto& value, auto visit)
{
    visit("tabs.centralPlacement", value.centralPlacement);
    visit("tabs.pinnedPlacement", value.pinnedPlacement);
    visit("tabs.verticalTabWidth", value.verticalTabWidth);
    visit("tabs.multiline", value.multiline);
    visit("tabs.showAllRows", value.showAllRows);
    visit("tabs.stickyMultiline", value.stickyMultiline);
    visit("tabs.stickyShowAllRows", value.stickyShowAllRows);
    visit("tabs.rowExpansion", value.rowExpansion);
    visit("tabs.wheelExpandRows", value.wheelExpandRows);
    visit("tabs.showIcons", value.showIcons);
    visit("tabs.showNewTabButton", value.showNewTabButton);
    visit("tabs.showNumbers", value.showNumbers);
    visit("tabs.showGroupNames", value.showGroupNames);
    visit("tabs.showSidebarIcons", value.showSidebarIcons);
    visit("tabs.showSidebarNumbers", value.showSidebarNumbers);
    visit("tabs.clipTitles", value.clipTitles);
    visit("tabs.maximumTitleWidth", value.maximumTitleWidth);
    visit("tabs.clipSidebarTitles", value.clipSidebarTitles);
    visit("tabs.maximumSidebarTitleWidth", value.maximumSidebarTitleWidth);
    visit("tabs.stickySizing", value.stickySizing);
    visit("tabs.shrinkStickyTitleWidth", value.shrinkStickyTitleWidth);
    visit("tabs.stickyTabsOnSeparateRow", value.stickyTabsOnSeparateRow);
    visit("tabs.preventStickyClose", value.preventStickyClose);
}

} // namespace

void declareTabAppearance(SettingsRegistry& settings)
{
    using Kind = SettingDefinition::Kind;
    const auto choice = [](const QString& label, auto value) {
        return SettingDefinition::Choice{label, key(value)};
    };
    const TabAppearance defaults;
    const QVector<SettingDefinition::Choice> placements = {choice(QCoreApplication::translate("WindowSystem", "Top"), TabBarPlacement::Top),
            choice(QCoreApplication::translate("WindowSystem", "Bottom"), TabBarPlacement::Bottom),
            choice(QCoreApplication::translate("WindowSystem", "Left"), TabBarPlacement::Left),
            choice(QCoreApplication::translate("WindowSystem", "Right"), TabBarPlacement::Right)};
    settings.add({.category = "window/tabs", .id = "tabs.centralPlacement",
        .title = QCoreApplication::translate("WindowSystem", "Central tab bar position"),
        .description = QCoreApplication::translate("WindowSystem", "Place central tab bars above, below or beside the content. Left and right show the tabs as a vertical list."),
        .kind = Kind::Choice, .defaultValue = key(defaults.centralPlacement),
        .choices = placements});
    settings.add({.category = "window/tabs", .id = "tabs.pinnedPlacement",
        .title = QCoreApplication::translate("WindowSystem", "Pinned sidebar tab position"),
        .description = QCoreApplication::translate("WindowSystem", "Choose the tab position for pinned sidebar panels independently."),
        .kind = Kind::Choice, .defaultValue = key(defaults.pinnedPlacement),
        .choices = placements});
    settings.add({.category = "window/tabs", .id = "tabs.verticalTabWidth",
        .title = QCoreApplication::translate("WindowSystem", "Vertical tab bar width"),
        .description = QCoreApplication::translate("WindowSystem", "The width of new vertical tab bars. Drag a vertical tab bar's edge to resize it on its own."),
        .kind = Kind::Integer, .defaultValue = defaults.verticalTabWidth,
        .minimum = minimumVerticalTabWidth, .maximum = maximumVerticalTabWidth, .suffix = QStringLiteral(" px")});
    settings.add({.category = "window/tabs", .id = "tabs.multiline",
        .title = QCoreApplication::translate("WindowSystem", "Show regular tabs in multiple rows"),
        .description = QCoreApplication::translate("WindowSystem", "Wrap tabs to additional rows instead of using a horizontal scrollbar."),
        .kind = Kind::Toggle, .defaultValue = defaults.multiline});
    settings.add({.category = "window/tabs", .id = "tabs.showAllRows",
        .title = QCoreApplication::translate("WindowSystem", "Always show all regular tab rows"),
        .description = QCoreApplication::translate("WindowSystem", "When off, show the active row until the shared tab panel is expanded."),
        .kind = Kind::Toggle, .defaultValue = defaults.showAllRows});
    settings.add({.category = "window/tabs", .id = "tabs.stickyMultiline",
        .title = QCoreApplication::translate("WindowSystem", "Show sticky tabs in multiple rows"),
        .description = QCoreApplication::translate("WindowSystem", "Use a separate row layout for sticky tabs when they have their own section."),
        .kind = Kind::Toggle, .defaultValue = defaults.stickyMultiline});
    settings.add({.category = "window/tabs", .id = "tabs.stickyShowAllRows",
        .title = QCoreApplication::translate("WindowSystem", "Always show all sticky tab rows"),
        .description = QCoreApplication::translate("WindowSystem", "When off, sticky rows expand and collapse together with regular rows."),
        .kind = Kind::Toggle, .defaultValue = defaults.stickyShowAllRows});
    settings.add({.category = "window/tabs", .id = "tabs.rowExpansion",
        .title = QCoreApplication::translate("WindowSystem", "Expanded tab rows"),
        .description = QCoreApplication::translate("WindowSystem", "Sticky and regular tabs share one expanded panel and the same expansion behavior."),
        .kind = Kind::Choice, .defaultValue = key(defaults.rowExpansion),
        .choices = {choice(QCoreApplication::translate("WindowSystem", "Push the content"), TabRowExpansion::Push),
            choice(QCoreApplication::translate("WindowSystem", "Overlay the content"), TabRowExpansion::Overlay)}});
    settings.add({.category = "window/tabs", .id = "tabs.wheelExpandRows",
        .title = QCoreApplication::translate("WindowSystem", "Expand tab rows with mouse wheel"),
        .description = QCoreApplication::translate("WindowSystem", "Expand toward the content and collapse away from it. Horizontal tab scrolling takes priority."),
        .kind = Kind::Toggle, .defaultValue = defaults.wheelExpandRows});
    settings.add({.category = "window/tabs", .id = "tabs.showIcons",
        .title = QCoreApplication::translate("WindowSystem", "Show tab icons"),
        .description = QCoreApplication::translate("WindowSystem", "Applies to central tab bars independently of sidebars. Per-tab icon visibility set by the host still applies."),
        .kind = Kind::Toggle, .defaultValue = defaults.showIcons});
    settings.add({.category = "window/tabs", .id = "tabs.showNewTabButton",
        .title = QCoreApplication::translate("WindowSystem", "Show new tab button"),
        .description = QCoreApplication::translate("WindowSystem", "Show the plus button and type menu after the last tab. When hidden, menus, commands, and shortcuts can still create tabs."),
        .kind = Kind::Toggle, .defaultValue = defaults.showNewTabButton});
    settings.add({.category = "window/tabs", .id = "tabs.showNumbers",
        .title = QCoreApplication::translate("WindowSystem", "Show tab numbers"),
        .description = QCoreApplication::translate("WindowSystem", "Show central tab numbers before the icon, starting at 1 in each tab bar."),
        .kind = Kind::Toggle, .defaultValue = defaults.showNumbers});
    settings.add({.category = "window/tabs", .id = "tabs.showGroupNames",
        .title = QCoreApplication::translate("WindowSystem", "Show tab group names"),
        .description = QCoreApplication::translate("WindowSystem", "Show a named group's name at the end of its tab bar."),
        .kind = Kind::Toggle, .defaultValue = defaults.showGroupNames});
    settings.add({.category = "window/tabs", .id = "tabs.showSidebarIcons",
        .title = QCoreApplication::translate("WindowSystem", "Show sidebar tab icons"),
        .description = QCoreApplication::translate("WindowSystem", "Show icons in pinned and auto-hide sidebar bars independently. Hidden by default; per-tab icon visibility still applies."),
        .kind = Kind::Toggle, .defaultValue = defaults.showSidebarIcons});
    settings.add({.category = "window/tabs", .id = "tabs.showSidebarNumbers",
        .title = QCoreApplication::translate("WindowSystem", "Show sidebar tab numbers"),
        .description = QCoreApplication::translate("WindowSystem", "Show numbers in pinned and auto-hide sidebar bars independently. Hidden by default. Number pinned bars separately and each auto-hide side continuously, starting at 1."),
        .kind = Kind::Toggle, .defaultValue = defaults.showSidebarNumbers});
    settings.add({.category = "window/tabs", .id = "tabs.clipTitles",
        .title = QCoreApplication::translate("WindowSystem", "Clip long regular and pinned tab titles"),
        .description = QCoreApplication::translate("WindowSystem", "Clip titles that exceed the display limit without adding an ellipsis. Applies to regular tabs and pinned sidebar tab bars."),
        .kind = Kind::Toggle, .defaultValue = defaults.clipTitles});
    settings.add({.category = "window/tabs", .id = "tabs.maximumTitleWidth",
        .title = QCoreApplication::translate("WindowSystem", "Maximum regular and pinned tab title width"),
        .description = QCoreApplication::translate("WindowSystem", "Clip title text that exceeds this length."),
        .kind = Kind::Integer, .defaultValue = defaults.maximumTitleWidth,
        .minimum = minimumTabTitleWidth, .maximum = maximumTabTitleWidth, .suffix = QStringLiteral(" px")});
    settings.add({.category = "window/tabs", .id = "tabs.clipSidebarTitles",
        .title = QCoreApplication::translate("WindowSystem", "Clip long auto-hide sidebar tab titles"),
        .description = QCoreApplication::translate("WindowSystem", "Clip titles in auto-hide sidebar rails without adding an ellipsis. Regular and pinned tabs use their own settings."),
        .kind = Kind::Toggle, .defaultValue = defaults.clipSidebarTitles});
    settings.add({.category = "window/tabs", .id = "tabs.maximumSidebarTitleWidth",
        .title = QCoreApplication::translate("WindowSystem", "Maximum auto-hide sidebar tab title length"),
        .description = QCoreApplication::translate("WindowSystem", "Clip title text that exceeds this length."),
        .kind = Kind::Integer, .defaultValue = defaults.maximumSidebarTitleWidth,
        .minimum = minimumTabTitleWidth, .maximum = maximumTabTitleWidth, .suffix = QStringLiteral(" px")});
    settings.add({.category = "window/tabs/sticky", .id = "tabs.stickySizing",
        .title = QCoreApplication::translate("WindowSystem", "Sticky tab size"),
        .description = QCoreApplication::translate("WindowSystem", "Compact and shrunk sticky tabs stay at the start of a single-row tab bar while the other tabs scroll."),
        .kind = Kind::Choice, .defaultValue = key(defaults.stickySizing),
        .choices = {choice(QCoreApplication::translate("WindowSystem", "Normal"), StickyTabSizing::Normal),
            choice(QCoreApplication::translate("WindowSystem", "Compact: icon or first letter only"), StickyTabSizing::Compact),
            choice(QCoreApplication::translate("WindowSystem", "Shrink: the start of the title"), StickyTabSizing::Shrink)}});
    settings.add({.category = "window/tabs/sticky", .id = "tabs.shrinkStickyTitleWidth",
        .title = QCoreApplication::translate("WindowSystem", "Shrunk sticky tab title width"),
        .description = QCoreApplication::translate("WindowSystem", "Clip the title of a shrunk sticky tab that exceeds this length. Separate from the regular title clipping."),
        .kind = Kind::Integer, .defaultValue = defaults.shrinkStickyTitleWidth,
        .minimum = minimumTabTitleWidth, .maximum = maximumTabTitleWidth, .suffix = QStringLiteral(" px")});
    settings.add({.category = "window/tabs/sticky", .id = "tabs.stickyTabsOnSeparateRow",
        .title = QCoreApplication::translate("WindowSystem", "Show sticky tabs on a separate row"),
        .description = QCoreApplication::translate("WindowSystem", "Sticky tabs take their own row above the other tabs and stay in place while those scroll. Drag a tab between the rows to stick or unstick it."),
        .kind = Kind::Toggle, .defaultValue = defaults.stickyTabsOnSeparateRow});
    settings.add({.category = "window/tabs/sticky", .id = "tabs.preventStickyClose",
        .title = QCoreApplication::translate("WindowSystem", "Keep sticky tabs open"),
        .description = QCoreApplication::translate("WindowSystem", "A kept sticky tab stays open; the close shortcut then switches to the first tab that is not sticky. Menus and commands still close it."),
        .kind = Kind::Choice, .defaultValue = key(defaults.preventStickyClose),
        .choices = {choice(QCoreApplication::translate("WindowSystem", "On the close shortcut and middle click"), StickyTabCloseGuard::KeyboardAndMouse),
            choice(QCoreApplication::translate("WindowSystem", "On the close shortcut"), StickyTabCloseGuard::Keyboard),
            choice(QCoreApplication::translate("WindowSystem", "On middle click"), StickyTabCloseGuard::Mouse),
            choice(QCoreApplication::translate("WindowSystem", "Never"), StickyTabCloseGuard::Never)}});
    settings.add({.category = "window/tabs", .id = "tabs.colors",
        .title = QCoreApplication::translate("WindowSystem", "Tab colors"),
        .description = QCoreApplication::translate("WindowSystem", "Edit a strict JSON array to override the default palette. Each entry has a stable ID, name, and active/inactive states for central and auto-hide bars. Each state contains background, text, underline, and icon colors in #RRGGBB or #AARRGGBB format."),
        .kind = Kind::Json, .defaultValue = tabColorsToJson(defaults.colors),
        .jsonError = tabColorsError});
}

void readTabAppearance(const SettingsRegistry& settings, TabAppearance& value)
{
    fields(value, [&]<class T>(const QString& id, T& field) {
        const auto stored = settings.value(id);
        if constexpr (std::is_enum_v<T>) field = T(keys(T{}).indexOf(stored.toString()));
        else field = stored.toVariant().value<T>();
    });
}

bool WindowManager::setTabAppearance(const TabAppearance& value)
{
    QJsonObject changes;
    fields(value, [&]<class T>(const QString& id, T field) {
        if constexpr (std::is_enum_v<T>) changes.insert(id, key(field));
        else changes.insert(id, field);
    });
    if (value.colors != d->appearance.colors) changes.insert("tabs.colors", tabColorsToJson(value.colors));
    return d->settings.setValues(changes);
}

static bool rowsAvailable(const TabAppearance& appearance)
{
    const auto horizontal = [](TabBarPlacement value) { return value == TabBarPlacement::Top || value == TabBarPlacement::Bottom; };
    return horizontal(appearance.centralPlacement) || horizontal(appearance.pinnedPlacement);
}

void describeTabControl(SettingDescription& setting, WindowManager* owner)
{
    if (setting.id == "tabs.multiline") setting.enabled = [owner] { return rowsAvailable(owner->tabAppearance()); };
    if (setting.id == "tabs.showAllRows") setting.enabled = [owner] { return rowsAvailable(owner->tabAppearance()) && owner->tabAppearance().multiline; };
    if (setting.id == "tabs.stickyMultiline") setting.enabled = [owner] { return rowsAvailable(owner->tabAppearance()) && owner->tabAppearance().stickyTabsOnSeparateRow; };
    if (setting.id == "tabs.stickyShowAllRows") setting.enabled = [owner] {
        const auto& appearance = owner->tabAppearance();
        return rowsAvailable(appearance) && appearance.stickyTabsOnSeparateRow && appearance.stickyMultiline;
    };
    if (setting.id == "tabs.rowExpansion") setting.enabled = [owner] {
        const auto& appearance = owner->tabAppearance();
        return rowsAvailable(appearance) && (appearance.multiline || (appearance.stickyTabsOnSeparateRow && appearance.stickyMultiline));
    };
    if (setting.id == "tabs.wheelExpandRows") setting.enabled = [owner] {
        const auto& appearance = owner->tabAppearance();
        return rowsAvailable(appearance) && ((appearance.multiline && !appearance.showAllRows)
            || (appearance.stickyTabsOnSeparateRow && appearance.stickyMultiline && !appearance.stickyShowAllRows));
    };
    if (setting.id == "tabs.maximumTitleWidth") setting.enabled = [owner] { return owner->tabAppearance().clipTitles; };
    if (setting.id == "tabs.maximumSidebarTitleWidth") setting.enabled = [owner] { return owner->tabAppearance().clipSidebarTitles; };
    if (setting.id == "tabs.shrinkStickyTitleWidth") setting.enabled = [owner] { return owner->tabAppearance().stickySizing == StickyTabSizing::Shrink; };
    if (setting.id == "tabs.colors") setting.applyLabel = QCoreApplication::translate("WindowSystem", "Apply color list");
    if (setting.id.endsWith("TitleWidth")) {
        setting.kind = SettingDescription::Kind::IntegerSlider;
        setting.sliderMaximum = 1000;
    }
}

} // namespace window_system
