// SPDX-License-Identifier: MIT
#include "setting_description.hpp"
#include "../window_manager_p.hpp"
#include "style/tab_appearance_p.hpp"
#include <QCoreApplication>

namespace window_system {
namespace {

const QStringList& keys(TabBarPlacement) { return tabBarPlacementNames(); }
const QStringList& keys(TabRowExpansion) { return tabRowExpansionNames(); }
QStringList keys(StickyTabCloseGuard) { return {"keyboardAndMouse", "keyboard", "mouse", "never"}; }

template <class T>
QString key(T value) { return keys(T{}).value(int(value)); }

void fields(auto& value, auto visit)
{
    visit("tabs.centralPlacement", value.centralPlacement);
    visit("tabs.pinnedPlacement", value.pinnedPlacement);
    visit("tabs.joinToolbars", value.joinToolbars);
    visit("tabs.verticalTabWidth", value.verticalTabWidth);
    visit("tabs.minimumTabWidth", value.minimumTabWidth);
    visit("tabs.multiline", value.multiline);
    visit("tabs.showAllRows", value.showAllRows);
    visit("tabs.rowExpansion", value.rowExpansion);
    visit("tabs.wheelExpandRows", value.wheelExpandRows);
    visit("tabs.showIcons", value.showIcons);
    visit("tabs.showNewTabButton", value.showNewTabButton);
    visit("tabs.showNumbers", value.showNumbers);
    visit("tabs.showGroupNames", value.showGroupNames);
    visit("tabs.showSidebarIcons", value.showSidebarIcons);
    visit("tabs.showSidebarNumbers", value.showSidebarNumbers);
    visit("tabs.clipSidebarTitles", value.clipSidebarTitles);
    visit("tabs.maximumSidebarTitleWidth", value.maximumSidebarTitleWidth);
    visit("tabs.maximumStickyTabWidth", value.maximumStickyTabWidth);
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
    settings.add({.category = "tabs", .id = "tabs.centralPlacement",
        .title = QCoreApplication::translate("WindowSystem", "Central tab bar position"),
        .description = QCoreApplication::translate("WindowSystem", "Place central tab bars above, below or beside the content. Left and right show the tabs as a vertical list."),
        .kind = Kind::Choice, .defaultValue = key(defaults.centralPlacement),
        .choices = placements});
    settings.add({.category = "tabs", .id = "tabs.pinnedPlacement",
        .title = QCoreApplication::translate("WindowSystem", "Pinned sidebar tab position"),
        .description = QCoreApplication::translate("WindowSystem", "Choose the tab position for pinned sidebar panels independently."),
        .kind = Kind::Choice, .defaultValue = key(defaults.pinnedPlacement),
        .choices = placements});
    settings.add({.category = "tabs", .id = "tabs.joinToolbars",
        .title = QCoreApplication::translate("WindowSystem", "Show the tab bar among the toolbars"),
        .description = QCoreApplication::translate("WindowSystem", "The only tab bar of a window, above or below the content, takes the place of the title. In a window that is too narrow it stays with the content."),
        .kind = Kind::Toggle, .defaultValue = defaults.joinToolbars});
    settings.add({.category = "tabs", .id = "tabs.verticalTabWidth",
        .title = QCoreApplication::translate("WindowSystem", "Vertical tab bar width"),
        .description = QCoreApplication::translate("WindowSystem", "The width of new vertical tab bars. Drag a vertical tab bar's edge to resize it on its own."),
        .kind = Kind::Integer, .defaultValue = defaults.verticalTabWidth,
        .minimum = minimumVerticalTabWidth, .maximum = maximumVerticalTabWidth, .suffix = QStringLiteral(" px")});
    settings.add({.category = "tabs", .id = "tabs.minimumTabWidth",
        .title = QCoreApplication::translate("WindowSystem", "Minimum tab width"),
        .description = QCoreApplication::translate("WindowSystem", "Tabs share the width of their bar evenly. When they would get narrower than this, they scroll or take another row."),
        .kind = Kind::Integer, .defaultValue = defaults.minimumTabWidth,
        .minimum = minimumTabWidthLimit, .maximum = maximumTabWidthLimit, .suffix = QStringLiteral(" px")});
    settings.add({.category = "tabs/rows", .id = "tabs.multiline",
        .title = QCoreApplication::translate("WindowSystem", "Show tabs in multiple rows"),
        .description = QCoreApplication::translate("WindowSystem", "Put tabs that do not fit into more rows instead of scrolling them."),
        .kind = Kind::Toggle, .defaultValue = defaults.multiline});
    settings.add({.category = "tabs/rows", .id = "tabs.showAllRows",
        .title = QCoreApplication::translate("WindowSystem", "Always show all tab rows"),
        .description = QCoreApplication::translate("WindowSystem", "When off, only one row shows until the others are opened."),
        .kind = Kind::Toggle, .defaultValue = defaults.showAllRows});
    settings.add({.category = "tabs/rows", .id = "tabs.rowExpansion",
        .title = QCoreApplication::translate("WindowSystem", "Expanded tab rows"),
        .description = QCoreApplication::translate("WindowSystem", "What opening the other rows does with the content."),
        .kind = Kind::Choice, .defaultValue = key(defaults.rowExpansion),
        .choices = {choice(QCoreApplication::translate("WindowSystem", "Push the content"), TabRowExpansion::Push),
            choice(QCoreApplication::translate("WindowSystem", "Overlay the content"), TabRowExpansion::Overlay)}});
    settings.add({.category = "tabs/rows", .id = "tabs.wheelExpandRows",
        .title = QCoreApplication::translate("WindowSystem", "Expand tab rows with mouse wheel"),
        .description = QCoreApplication::translate("WindowSystem", "Turning the wheel towards the content opens the other rows, turning it away closes them."),
        .kind = Kind::Toggle, .defaultValue = defaults.wheelExpandRows});
    settings.add({.category = "tabs/content", .id = "tabs.showIcons",
        .title = QCoreApplication::translate("WindowSystem", "Show tab icons"),
        .description = QCoreApplication::translate("WindowSystem", "Applies to central tab bars independently of sidebars. Per-tab icon visibility set by the host still applies."),
        .kind = Kind::Toggle, .defaultValue = defaults.showIcons});
    settings.add({.category = "tabs/content", .id = "tabs.showNewTabButton",
        .title = QCoreApplication::translate("WindowSystem", "Show new tab button"),
        .description = QCoreApplication::translate("WindowSystem", "Show the plus button at the end of the tab bar. A right click on it lists what can be opened. When hidden, menus, commands, and shortcuts can still create tabs."),
        .kind = Kind::Toggle, .defaultValue = defaults.showNewTabButton});
    settings.add({.category = "tabs/content", .id = "tabs.showNumbers",
        .title = QCoreApplication::translate("WindowSystem", "Show tab numbers"),
        .description = QCoreApplication::translate("WindowSystem", "Show central tab numbers before the icon, starting at 1 in each tab bar."),
        .kind = Kind::Toggle, .defaultValue = defaults.showNumbers});
    settings.add({.category = "tabs/content", .id = "tabs.showGroupNames",
        .title = QCoreApplication::translate("WindowSystem", "Show tab group names"),
        .description = QCoreApplication::translate("WindowSystem", "Show a named group's name at the end of its tab bar."),
        .kind = Kind::Toggle, .defaultValue = defaults.showGroupNames});
    settings.add({.category = "tabs/content", .id = "tabs.showSidebarIcons",
        .title = QCoreApplication::translate("WindowSystem", "Show sidebar tab icons"),
        .description = QCoreApplication::translate("WindowSystem", "Show icons in the tab bars of pinned sidebars. Hidden by default; per-tab icon visibility still applies. Panels that are put away always have one."),
        .kind = Kind::Toggle, .defaultValue = defaults.showSidebarIcons});
    settings.add({.category = "tabs/content", .id = "tabs.showSidebarNumbers",
        .title = QCoreApplication::translate("WindowSystem", "Show sidebar tab numbers"),
        .description = QCoreApplication::translate("WindowSystem", "Show numbers in pinned and auto-hide sidebar bars independently. Hidden by default. Number pinned bars separately and each auto-hide side continuously, starting at 1."),
        .kind = Kind::Toggle, .defaultValue = defaults.showSidebarNumbers});
    settings.add({.category = "tabs/titles", .id = "tabs.clipSidebarTitles",
        .title = QCoreApplication::translate("WindowSystem", "Clip long auto-hide sidebar tab titles"),
        .description = QCoreApplication::translate("WindowSystem", "Shorten long titles of panels that are put away."),
        .kind = Kind::Toggle, .defaultValue = defaults.clipSidebarTitles});
    settings.add({.category = "tabs/titles", .id = "tabs.maximumSidebarTitleWidth",
        .title = QCoreApplication::translate("WindowSystem", "Maximum auto-hide sidebar tab title length"),
        .description = QCoreApplication::translate("WindowSystem", "Longer titles end in an ellipsis."),
        .kind = Kind::Integer, .defaultValue = defaults.maximumSidebarTitleWidth,
        .minimum = minimumTabTitleWidth, .maximum = maximumTabTitleWidth, .suffix = QStringLiteral(" px")});
    settings.add({.category = "tabs/sticky", .id = "tabs.maximumStickyTabWidth",
        .title = QCoreApplication::translate("WindowSystem", "Maximum sticky tab width"),
        .description = QCoreApplication::translate("WindowSystem", "On a row of their own, sticky tabs are all this wide while they fit."),
        .kind = Kind::Integer, .defaultValue = defaults.maximumStickyTabWidth,
        .minimum = minimumTabWidthLimit, .maximum = maximumTabWidthLimit, .suffix = QStringLiteral(" px")});
    settings.add({.category = "tabs/sticky", .id = "tabs.stickyTabsOnSeparateRow",
        .title = QCoreApplication::translate("WindowSystem", "Show sticky tabs on a separate row"),
        .description = QCoreApplication::translate("WindowSystem", "Sticky tabs take their own row above the other tabs and stay in place while those scroll. Drag a tab between the rows to stick or unstick it."),
        .kind = Kind::Toggle, .defaultValue = defaults.stickyTabsOnSeparateRow});
    settings.add({.category = "tabs/sticky", .id = "tabs.preventStickyClose",
        .title = QCoreApplication::translate("WindowSystem", "Keep sticky tabs open"),
        .description = QCoreApplication::translate("WindowSystem", "A kept sticky tab stays open; the close shortcut then switches to the first tab that is not sticky. Menus and commands still close it."),
        .kind = Kind::Choice, .defaultValue = key(defaults.preventStickyClose),
        .choices = {choice(QCoreApplication::translate("WindowSystem", "On the close shortcut and middle click"), StickyTabCloseGuard::KeyboardAndMouse),
            choice(QCoreApplication::translate("WindowSystem", "On the close shortcut"), StickyTabCloseGuard::Keyboard),
            choice(QCoreApplication::translate("WindowSystem", "On middle click"), StickyTabCloseGuard::Mouse),
            choice(QCoreApplication::translate("WindowSystem", "Never"), StickyTabCloseGuard::Never)}});
    settings.add({.category = "tabs/content", .id = "tabs.colors",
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
    if (setting.id == "tabs.rowExpansion" || setting.id == "tabs.wheelExpandRows") setting.enabled = [owner] {
        const auto& appearance = owner->tabAppearance();
        return rowsAvailable(appearance) && appearance.multiline && !appearance.showAllRows;
    };
    if (setting.id == "tabs.maximumSidebarTitleWidth") setting.enabled = [owner] { return owner->tabAppearance().clipSidebarTitles; };
    if (setting.id.endsWith("TitleWidth")) {
        setting.kind = SettingDescription::Kind::IntegerSlider;
        setting.sliderMaximum = 1000;
    }
}

} // namespace window_system
