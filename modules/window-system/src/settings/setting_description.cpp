// SPDX-License-Identifier: MIT
#include "setting_description.hpp"
#include "shortcut_priority_settings.hpp"
#include <window_system/interface_appearance.hpp>
#include <window_system/localization.hpp>
#include <window_system/window_manager.hpp>
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace window_system {
namespace {

// The text of a value that is a list or an object, and the other way round.
QString jsonText(const QJsonValue& value)
{
    const auto document = value.isArray() ? QJsonDocument(value.toArray()) : QJsonDocument(value.toObject());
    return QString::fromUtf8(document.toJson()).trimmed();
}

QJsonValue fromJsonText(const QString& text)
{
    const auto document = QJsonDocument::fromJson(text.toUtf8());
    if (document.isArray()) return document.array();
    return document.isObject() ? QJsonValue(document.object()) : QJsonValue();
}

SettingDescription describedBase(const SettingDefinition& setting)
{
    using Kind = SettingDescription::Kind;
    static constexpr Kind kinds[] = {Kind::Toggle, Kind::Choice, Kind::Integer, Kind::Real, Kind::Text, Kind::Json, Kind::Json, Kind::Color};
    static_assert(std::size(kinds) == int(SettingDefinition::Kind::Color) + 1);
    SettingDescription result{setting.category, setting.id, setting.title, setting.description, kinds[int(setting.kind)]};
    for (const auto& choice : setting.choices) result.choices.append({choice.label, choice.value.toVariant(), choice.color});
    result.defaultValue = result.kind == Kind::Json ? QVariant(jsonText(setting.defaultValue)) : setting.defaultValue.toVariant();
    result.minimum = setting.minimum;
    result.maximum = setting.maximum;
    result.decimals = setting.decimals;
    result.suffix = setting.suffix;
    result.placeholder = setting.placeholder;
    return result;
}

SettingDescription described(const SettingDefinition& setting, const QPointer<SettingsRegistry>& registry)
{
    SettingDescription result = describedBase(setting);
    result.enabled = setting.enabled;
    if (result.kind == SettingDescription::Kind::Json) {
        result.read = [registry, id = setting.id] { return registry ? QVariant(jsonText(registry->value(id))) : QVariant(); };
        result.problem = [registry, id = setting.id](const QString& text) {
            QString error;
            if (!registry || registry->accepts(id, fromJsonText(text), &error)) return QString();
            return error.isEmpty() ? QCoreApplication::translate("WindowSystem", "This is not valid.") : error;
        };
        result.write = [registry, id = setting.id](const QVariant& text) {
            return registry && registry->setValue(id, fromJsonText(text.toString()));
        };
        return result;
    }
    result.read = [registry, id = setting.id] { return registry ? registry->value(id).toVariant() : QVariant(); };
    result.write = [registry, id = setting.id](const QVariant& value) {
        return registry && registry->setValue(id, QJsonValue::fromVariant(value));
    };
    return result;
}

SettingDescription describedForContent(const SettingDefinition& setting, const QPointer<SettingsRegistry>& registry,
                                       const ContentSettingsOptions& options)
{
    SettingDescription result = describedBase(setting);
    const bool isJson = result.kind == SettingDescription::Kind::Json;
    result.enabled = options.exists;
    result.isDefault = [read = options.read, id = setting.id] { return !read || !read().contains(id); };
    result.reset = [write = options.write, id = setting.id] {
        if (write) write(id, QJsonValue::Undefined);
    };
    if (isJson) {
        result.read = [registry, read = options.read, id = setting.id] {
            return registry ? QVariant(jsonText(registry->value(id, read ? read() : QJsonObject()))) : QVariant();
        };
        result.problem = [registry, id = setting.id](const QString& text) {
            QString error;
            if (!registry || registry->accepts(id, fromJsonText(text), &error)) return QString();
            return error.isEmpty() ? QCoreApplication::translate("WindowSystem", "This is not valid.") : error;
        };
    } else {
        result.read = [registry, read = options.read, id = setting.id] {
            return registry ? registry->value(id, read ? read() : QJsonObject()).toVariant() : QVariant();
        };
    }
    result.write = [registry, write = options.write, id = setting.id, isJson](const QVariant& value) {
        if (!registry || !write) return false;
        const QJsonValue next = isJson ? fromJsonText(value.toString()) : QJsonValue::fromVariant(value);
        if (!registry->accepts(id, next)) return false;
        // Returning to the global value clears the override so this item follows global changes again.
        return write(id, next == registry->value(id) ? QJsonValue(QJsonValue::Undefined) : next);
    };
    return result;
}

} // namespace

QVector<SettingCategory> settingCategories(WindowManager* manager)
{
    QVector<SettingCategory> result;
    const auto page = [&](const QString& id, const QString& title, const QString& symbol, const QColor& color) {
        result.append({.id = id, .title = title, .symbol = symbol, .color = color});
    };
    const QColor gray(0x8e8e93), blue(0x3b86f3);
    page(QStringLiteral("application"), QCoreApplication::translate("WindowSystem", "General"), QStringLiteral("settings"), gray);
    const auto& declared = manager->settings().definitions();
    if (InterfaceAppearanceController::applicationInstance() || std::ranges::find(declared, QStringLiteral("interface"), &SettingDefinition::category) != declared.end())
        page(QStringLiteral("interface"), QCoreApplication::translate("WindowSystem", "Appearance"), QStringLiteral("appearance"), blue);
    result += manager->settings().categories();
    page(QStringLiteral("tabs"), QCoreApplication::translate("WindowSystem", "Tabs"), QStringLiteral("tabs"), QColor(0xaf52de));
    result.append({.id = QStringLiteral("tabs/content"), .title = QCoreApplication::translate("WindowSystem", "Content")});
    result.append({.id = QStringLiteral("tabs/rows"), .title = QCoreApplication::translate("WindowSystem", "Rows")});
    result.append({.id = QStringLiteral("tabs/titles"), .title = QCoreApplication::translate("WindowSystem", "Long titles")});
    result.append({.id = QStringLiteral("tabs/sticky"), .title = QCoreApplication::translate("WindowSystem", "Sticky tabs")});
    page(QStringLiteral("window"), QCoreApplication::translate("WindowSystem", "Windows"), QStringLiteral("window"), blue);
    result.append({.id = QStringLiteral("window/drag"), .title = QCoreApplication::translate("WindowSystem", "Dragging")});
    result.append({.id = QStringLiteral("window/bars"), .title = QCoreApplication::translate("WindowSystem", "Shown in this window"),
        .description = QCoreApplication::translate("WindowSystem", "Saved with the layout. Zen mode hides all of them for as long as it lasts.")});
    result.append({.id = QStringLiteral("window/display"), .title = QCoreApplication::translate("WindowSystem", "Visibility")});
    return result;
}

QVector<SettingDescription> describeSettings(WindowManager* manager, const std::function<WindowId()>& currentWindow)
{
    const QPointer<WindowManager> owner(manager);
    QVector<SettingDescription> result;
    using Kind = SettingDescription::Kind;

    if (const QPointer<TranslationManager> translations = TranslationManager::applicationInstance()) {
        SettingDescription language{QStringLiteral("application"), QStringLiteral("workbench.language"), QCoreApplication::translate("WindowSystem", "Display language"),
            QCoreApplication::translate("WindowSystem", "Restart the application to apply. This setting is independent of the window layout."), Kind::Choice};
        for (const auto value : supportedUiLanguages()) language.choices.append({uiLanguageName(value), uiLanguageId(value)});
        language.defaultValue = uiLanguageId(UiLanguage::System);
        language.read = [translations] { return translations ? QVariant(uiLanguageId(translations->requestedLanguage())) : QVariant(); };
        language.write = [translations](const QVariant& value) {
            if (!translations) return false;
            translations->setRequestedLanguage(uiLanguageFromId(value.toString()));
            return true;
        };
        result.append(std::move(language));
    }

    if (const QPointer<InterfaceAppearanceController> appearance = InterfaceAppearanceController::applicationInstance()) {
        const auto change = [appearance](auto apply) {
            return [appearance, apply](const QVariant& value) {
                if (!appearance) return false;
                auto next = appearance->appearance();
                apply(next, value);
                return appearance->setAppearance(next);
            };
        };
        const InterfaceAppearance usual;
        SettingDescription family{QStringLiteral("interface"), QStringLiteral("workbench.fontFamily"), QCoreApplication::translate("WindowSystem", "Interface font"),
            QCoreApplication::translate("WindowSystem", "Font names, separated by commas. Missing characters use the next font in the list. Leave empty to use the default fonts."), Kind::Text};
        family.defaultValue = usual.fontFamily;
        family.maximumLength = InterfaceAppearance::maximumFamilyText;
        family.placeholder = QStringLiteral("Segoe UI, Microsoft YaHei, sans-serif");
        family.read = [appearance] { return appearance ? QVariant(appearance->appearance().fontFamily) : QVariant(); };
        family.write = change([](InterfaceAppearance& next, const QVariant& value) { next.fontFamily = value.toString(); });
        result.append(std::move(family));

        SettingDescription size{QStringLiteral("interface"), QStringLiteral("workbench.fontSize"), QCoreApplication::translate("WindowSystem", "Interface font size"),
            QCoreApplication::translate("WindowSystem", "Text size before interface scaling. Terminal and editor fonts have their own settings."), Kind::Integer};
        size.defaultValue = usual.fontSize;
        size.minimum = InterfaceAppearance::minimumFontSize;
        size.maximum = InterfaceAppearance::maximumFontSize;
        size.suffix = QStringLiteral(" px");
        size.read = [appearance] { return appearance ? QVariant(appearance->appearance().fontSize) : QVariant(); };
        size.write = change([](InterfaceAppearance& next, const QVariant& value) { next.fontSize = value.toInt(); });
        result.append(std::move(size));

        SettingDescription zoom{QStringLiteral("interface"), QStringLiteral("window.zoomLevel"), QCoreApplication::translate("WindowSystem", "Interface scale"),
            QCoreApplication::translate("WindowSystem", "Resize text, icons and controls in all windows. Changes take effect immediately."), Kind::Real};
        zoom.defaultValue = interfaceScaleForZoom(usual.zoomLevel) * 100;
        zoom.minimum = interfaceScaleForZoom(InterfaceAppearance::minimumZoomLevel) * 100;
        zoom.maximum = interfaceScaleForZoom(InterfaceAppearance::maximumZoomLevel) * 100;
        zoom.step = 10;
        zoom.decimals = 1;
        zoom.suffix = QStringLiteral(" %");
        zoom.read = [appearance] { return appearance ? QVariant(interfaceScaleForZoom(appearance->appearance().zoomLevel) * 100) : QVariant(); };
        zoom.write = change([](InterfaceAppearance& next, const QVariant& value) {
            next.zoomLevel = std::clamp(std::log(value.toDouble() / 100) / std::log(1.2),
                                        InterfaceAppearance::minimumZoomLevel, InterfaceAppearance::maximumZoomLevel);
        });
        result.append(std::move(zoom));
    }

    for (const auto& setting : manager->settings().definitions()) {
        if (isShortcutChoiceSetting(setting.id)) continue;
        auto row = described(setting, &manager->settings());
        describeTabControl(row, manager);
        if (setting.id == "window.revealDelayMs") {
            row.step = 100;
            row.enabled = [owner] { return owner->behavior().revealDuringDrag; };
        }
        result.append(std::move(row));
    }
    for (const auto& action : manager->settings().actions()) {
        SettingDescription row{action.category, action.id, action.title, action.description(), Kind::Action};
        row.read = action.description;
        row.button = action.button;
        row.run = action.run;
        row.enabled = action.enabled;
        result.append(std::move(row));
    }
    result += describeViewSettings(manager, currentWindow);
    return result;
}

QVector<SettingCategory> contentSettingCategories(WindowManager* manager,
                                                  const std::function<bool(const SettingDefinition&)>& includes)
{
    QSet<QString> used;
    for (const auto& setting : manager->settings().definitions()) {
        if (!setting.perContent || (includes && !includes(setting))) continue;
        used.insert(setting.category);
        used.insert(setting.category.section(QLatin1Char('/'), 0, 0));
    }
    QVector<SettingCategory> result;
    for (const auto& category : settingCategories(manager))
        if (used.contains(category.id)) result.append(category);
    return result;
}

QVector<SettingDescription> describeContentSettings(WindowManager* manager, const ContentSettingsOptions& options)
{
    QVector<SettingDescription> result;
    for (const auto& setting : manager->settings().definitions()) {
        if (!setting.perContent || (options.includes && !options.includes(setting))) continue;
        result.append(describedForContent(setting, &manager->settings(), options));
    }
    return result;
}

} // namespace window_system
