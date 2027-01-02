// SPDX-License-Identifier: MIT
// All settings for programs that read and change them: scripts, AI programs.
#include "setting_description.hpp"
#include <window_system/interface_appearance.hpp>
#include <window_system/localization.hpp>
#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QJsonObject>
#include <QPointer>

#include <algorithm>

namespace window_system {
namespace {

const auto languageId = QStringLiteral("workbench.language");
const auto familyId = QStringLiteral("workbench.fontFamily");
const auto sizeId = QStringLiteral("workbench.fontSize");
const auto zoomId = QStringLiteral("window.zoomLevel");

QJsonObject appearanceValues(const InterfaceAppearance& appearance)
{
    return {{familyId, appearance.fontFamily}, {sizeId, appearance.fontSize}, {zoomId, appearance.zoomLevel}};
}

} // namespace

QJsonObject WindowManager::settingValues()
{
    QJsonObject values;
    for (const auto& setting : settings().definitions()) values.insert(setting.id, settings().value(setting.id));
    if (const auto* language = TranslationManager::applicationInstance())
        values.insert(languageId, uiLanguageId(language->requestedLanguage()));
    if (const auto* look = InterfaceAppearanceController::applicationInstance()) {
        const auto now = appearanceValues(look->appearance());
        for (auto it = now.begin(); it != now.end(); ++it) values.insert(it.key(), *it);
    }
    return values;
}

std::optional<SettingDefinition> WindowManager::settingDefinition(const QString& id)
{
    if (const auto* declared = settings().find(id)) return *declared;
    const auto rows = describeSettings(this, [] { return WindowId(); });
    const auto row = std::ranges::find(rows, id, &SettingDescription::id);
    if (row == rows.end() || !settingValues().contains(id)) return {};
    SettingDefinition result{.category = row->category, .id = id, .title = row->title, .description = row->description,
                             .defaultValue = QJsonValue::fromVariant(row->defaultValue), .minimum = row->minimum, .maximum = row->maximum,
                             .decimals = row->decimals, .suffix = row->suffix};
    using Kind = SettingDefinition::Kind;
    result.kind = id == languageId ? Kind::Choice : id == familyId ? Kind::Text : id == sizeId ? Kind::Integer : Kind::Real;
    for (const auto& choice : row->choices) result.choices.append({choice.label, QJsonValue::fromVariant(choice.value)});
    if (id == zoomId) { // The page shows percent.
        result.description = QCoreApplication::translate("WindowSystem", "In steps of 20 %: 0 is 100 %, 1 is 120 %.");
        result.defaultValue = InterfaceAppearance().zoomLevel;
        result.minimum = InterfaceAppearance::minimumZoomLevel;
        result.maximum = InterfaceAppearance::maximumZoomLevel;
        result.suffix.clear();
    }
    return result;
}

bool WindowManager::changeSettings(const QJsonObject& changes, QString* error)
{
    const auto refuse = [error](const QString& id, const QString& reason) {
        *error = QStringLiteral("%1: %2").arg(id, reason);
        return false;
    };
    const auto unfit = QCoreApplication::translate("WindowSystem", "Invalid setting value");
    const QPointer<TranslationManager> translations = TranslationManager::applicationInstance();
    const QPointer<InterfaceAppearanceController> look = InterfaceAppearanceController::applicationInstance();
    auto language = translations ? translations->requestedLanguage() : UiLanguage::System;
    auto appearance = look ? look->appearance() : InterfaceAppearance();
    const auto usualAppearance = appearanceValues({});
    QJsonObject declared;
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        const auto& id = it.key();
        if (const auto* setting = settings().find(id)) {
            const auto value = it->isNull() ? setting->defaultValue : *it;
            QString problem;
            if (!SettingsRegistry::valid(*setting, value, &problem)) return refuse(id, problem.isEmpty() ? unfit : problem);
            declared.insert(id, value);
        } else if (translations && id == languageId) {
            const auto name = it->isNull() ? uiLanguageId(UiLanguage::System) : it->toString();
            language = uiLanguageFromId(name);
            if (uiLanguageId(language) != name) return refuse(id, unfit);
        } else if (look && usualAppearance.contains(id)) {
            const auto usual = usualAppearance.value(id);
            const auto value = it->isNull() ? usual : *it;
            if (value.type() != usual.type()) return refuse(id, unfit);
            if (id == familyId) appearance.fontFamily = value.toString();
            else if (id == sizeId) appearance.fontSize = value.toInt(); // 0, which is not valid, for what is not whole.
            else appearance.zoomLevel = value.toDouble();
            if (!validInterfaceAppearance(appearance)) return refuse(id, unfit);
        } else {
            return refuse(id, QCoreApplication::translate("WindowSystem", "Unknown setting"));
        }
    }
    // Whoever hears of a change may end this manager.
    settings().setValues(declared);
    if (look) look->setAppearance(appearance);
    if (translations) translations->setRequestedLanguage(language);
    return true;
}

} // namespace window_system
