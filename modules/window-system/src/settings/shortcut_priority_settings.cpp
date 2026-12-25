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
const QString skipContentSetting = QStringLiteral("keyboard.commandsToSkipContent");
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
    settings.add({.category = "application", .id = skipContentSetting,
        .title = QCoreApplication::translate("WindowSystem", "Shortcuts that work in terminals and editors"),
        .description = QCoreApplication::translate("WindowSystem", "IDs of further commands whose shortcuts are not passed on to a terminal or an editor. With \"-\" before it, a command that has this already leaves its shortcuts to them."),
        .kind = SettingDefinition::Kind::StringList, .defaultValue = QJsonArray()});
}

bool isShortcutPrioritySetting(const QString& id) { return id == scopeSetting || id == chosenSetting; }
bool isSkipContentSetting(const QString& id) { return id == skipContentSetting; }

QSet<QString> effectiveCommandsToSkipContent(const SettingsRegistry& settings, const QSet<QString>& defaults)
{
    auto result = defaults;
    for (const auto& entry : settings.value(skipContentSetting).toArray()) {
        const auto id = entry.toString();
        if (id.startsWith(QLatin1Char('-'))) result.remove(id.sliced(1));
        else if (!id.isEmpty()) result.insert(id);
    }
    return result;
}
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

bool hasPriority(const SettingsRegistry& settings, const QKeySequence& shortcut, int stroke)
{
    if (choosesShortcutPriority(settings)) return settings.value(chosenSetting).toArray().contains(portableKeys(shortcut));
    // Function keys and the like alone mostly mean something in one place only;
    // elsewhere the other program keeps them, unless chosen.
    return settings.value(scopeSetting).toString() == all
        && (stroke > 0 || shortcut[stroke].keyboardModifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
}

} // namespace window_system
