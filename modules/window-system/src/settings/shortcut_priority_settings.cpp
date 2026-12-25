// SPDX-License-Identifier: MIT
#include "shortcut_priority_settings.hpp"

#include <window_system/command_registry.hpp>
#include <window_system/settings_registry.hpp>

#include <QCoreApplication>
#include <QJsonArray>
#include <algorithm>

namespace window_system {
namespace {

const QString scopeSetting = QStringLiteral("keyboard.beforeOtherPrograms");
const QString chosenSetting = QStringLiteral("keyboard.shortcutsBeforeOtherPrograms");
const QString all = QStringLiteral("all"), chosen = QStringLiteral("chosen"), none = QStringLiteral("none");

} // namespace

void declareShortcutPriority(SettingsRegistry& settings)
{
    settings.add({.category = "application", .id = scopeSetting,
        .title = QCoreApplication::translate("WindowSystem", "Shortcuts that other programs use too"),
        .description = QCoreApplication::translate("WindowSystem", "Some programs, such as clipboard and screenshot tools, take key combinations in all windows. This decides who gets them while this application is in front. To choose some, right-click them on the shortcuts page."),
        .kind = SettingDefinition::Kind::Choice, .defaultValue = all,
        .choices = {{QCoreApplication::translate("WindowSystem", "This application"), all},
            {QCoreApplication::translate("WindowSystem", "This application, only those chosen"), chosen},
            {QCoreApplication::translate("WindowSystem", "The other program"), none}}});
    settings.add({.category = "application", .id = chosenSetting,
        .kind = SettingDefinition::Kind::Json, .defaultValue = QJsonArray(),
        .jsonError = [](const QJsonValue& value) {
            return std::ranges::all_of(value.toArray(), [](const auto& keys) { return keys.isString(); }) ? QString()
                : QCoreApplication::translate("WindowSystem", "This is a list of shortcuts, such as \"ctrl+shift+v\".");
        }});
}

bool isShortcutPrioritySetting(const QString& id) { return id == scopeSetting || id == chosenSetting; }
bool isShortcutChoiceSetting(const QString& id) { return id == chosenSetting; }

bool choosesShortcutPriority(const SettingsRegistry& settings) { return settings.value(scopeSetting).toString() == chosen; }

void setShortcutPriority(SettingsRegistry& settings, const QKeySequence& shortcut, bool priority)
{
    const auto keys = portableKeys(shortcut);
    QJsonArray list;
    for (const auto& other : settings.value(chosenSetting).toArray())
        if (other.toString() != keys) list.append(other);
    if (priority) list.append(keys);
    settings.setValue(chosenSetting, list);
}

QList<QKeyCombination> strokesWithPriority(const SettingsRegistry& settings, const QKeySequence& shortcut)
{
    const bool chosenOnly = choosesShortcutPriority(settings);
    if (chosenOnly ? !settings.value(chosenSetting).toArray().contains(portableKeys(shortcut)) : settings.value(scopeSetting).toString() == none) return {};
    QList<QKeyCombination> result;
    for (int i = 0; i < shortcut.count(); ++i)
        // Function keys and the like alone mostly mean something in one place
        // only; elsewhere the other program keeps them, unless chosen.
        if (chosenOnly || shortcut[i].keyboardModifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) result.append(shortcut[i]);
    return result;
}

} // namespace window_system
