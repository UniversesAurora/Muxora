// SPDX-License-Identifier: MIT
#include "setting_description.hpp"
#include <window_system/interface_appearance.hpp>
#include <window_system/localization.hpp>
#include <window_system/window_manager.hpp>
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <algorithm>
#include <cmath>

namespace window_system {
namespace {

SettingDescription described(const SettingDefinition& setting, QPointer<SettingsRegistry> registry)
{
    using Kind = SettingDescription::Kind;
    static constexpr Kind kinds[] = {Kind::Toggle, Kind::Choice, Kind::Integer, Kind::Real, Kind::Text, Kind::Json};
    SettingDescription result{setting.category, setting.id, setting.title, setting.description, kinds[int(setting.kind)]};
    for (const auto& choice : setting.choices) result.choices.append({choice.label, choice.value.toVariant()});
    if (result.kind == Kind::Choice) result.defaultValue = setting.defaultValue.toVariant();
    if (result.kind == Kind::Toggle) result.checkLabel = QCoreApplication::translate("WindowSystem", "On");
    result.minimum = setting.minimum;
    result.maximum = setting.maximum;
    result.decimals = setting.decimals;
    result.suffix = setting.suffix;
    result.placeholder = setting.placeholder;
    if (result.kind == Kind::Json) {
        result.applyLabel = QCoreApplication::translate("WindowSystem", "Apply");
        result.read = [registry, id = setting.id]() -> QVariant {
            if (!registry) return {};
            const auto value = registry->value(id);
            const auto document = value.isArray() ? QJsonDocument(value.toArray()) : QJsonDocument(value.toObject());
            return QString::fromUtf8(document.toJson()).trimmed();
        };
        result.apply = [registry, id = setting.id](const QString& text, QString& message) {
            const auto document = QJsonDocument::fromJson(text.toUtf8());
            const auto value = document.isArray() ? QJsonValue(document.array()) : QJsonValue(document.object());
            message.clear();
            const bool done = !document.isNull() && registry && registry->setValue(id, value, &message);
            if (done) message = QCoreApplication::translate("WindowSystem", "Applied.");
            else if (message.isEmpty()) message = QCoreApplication::translate("WindowSystem", "Not changed: this is not valid.");
            return done;
        };
        return result;
    }
    result.read = [registry, id = setting.id] { return registry ? registry->value(id).toVariant() : QVariant(); };
    result.write = [registry, id = setting.id](const QVariant& value) {
        return registry && registry->setValue(id, QJsonValue::fromVariant(value));
    };
    return result;
}

} // namespace

QVector<SettingCategory> settingCategories(WindowManager* manager)
{
    QVector<SettingCategory> result;
    if (TranslationManager::applicationInstance()) result.append({QStringLiteral("application"), QCoreApplication::translate("WindowSystem", "Application")});
    if (InterfaceAppearanceController::applicationInstance()) result.append({QStringLiteral("interface"), QCoreApplication::translate("WindowSystem", "Interface")});
    result += manager->settings().categories();
    result.append({QStringLiteral("window"), QCoreApplication::translate("WindowSystem", "Window")});
    result.append({QStringLiteral("window/drag"), QCoreApplication::translate("WindowSystem", "Dragging")});
    result.append({QStringLiteral("window/display"), QCoreApplication::translate("WindowSystem", "Visibility")});
    result.append({QStringLiteral("window/tabs"), QCoreApplication::translate("WindowSystem", "Tab appearance")});
    result.append({QStringLiteral("window/tabs/sticky"), QCoreApplication::translate("WindowSystem", "Sticky tabs")});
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
        SettingDescription family{QStringLiteral("interface"), QStringLiteral("workbench.fontFamily"), QCoreApplication::translate("WindowSystem", "Interface font"),
            QCoreApplication::translate("WindowSystem", "Font names, separated by commas. Missing characters use the next font in the list. Leave empty to use the default fonts."), Kind::Text};
        family.maximumLength = InterfaceAppearance::maximumFamilyText;
        family.placeholder = QStringLiteral("Segoe UI, Microsoft YaHei, sans-serif");
        family.read = [appearance] { return appearance ? QVariant(appearance->appearance().fontFamily) : QVariant(); };
        family.write = change([](InterfaceAppearance& next, const QVariant& value) { next.fontFamily = value.toString(); });
        result.append(std::move(family));

        SettingDescription size{QStringLiteral("interface"), QStringLiteral("workbench.fontSize"), QCoreApplication::translate("WindowSystem", "Interface font size"),
            QCoreApplication::translate("WindowSystem", "Text size before interface scaling. Terminal and editor fonts have their own settings."), Kind::Integer};
        size.minimum = InterfaceAppearance::minimumFontSize;
        size.maximum = InterfaceAppearance::maximumFontSize;
        size.suffix = QStringLiteral(" px");
        size.read = [appearance] { return appearance ? QVariant(appearance->appearance().fontSize) : QVariant(); };
        size.write = change([](InterfaceAppearance& next, const QVariant& value) { next.fontSize = value.toInt(); });
        result.append(std::move(size));

        SettingDescription zoom{QStringLiteral("interface"), QStringLiteral("window.zoomLevel"), QCoreApplication::translate("WindowSystem", "Interface scale"),
            QCoreApplication::translate("WindowSystem", "Resize text, icons and controls in all windows. Changes take effect immediately."), Kind::Real};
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

    QVector<SettingDescription> window;
    for (const auto& setting : manager->settings().definitions()) {
        auto row = described(setting, &manager->settings());
        if (!setting.category.startsWith("window")) {
            result.append(std::move(row));
            continue;
        }
        if (setting.id.startsWith("tabs.")) {
            row.checkLabel = row.title;
            describeTabControl(row, manager);
        }
        if (setting.id == "window.revealDelayMs") {
            row.step = 100;
            row.enabled = [owner] { return owner->behavior().revealDuringDrag; };
        }
        if (setting.id == "window.revealDuringDrag") row.checkLabel = QCoreApplication::translate("WindowSystem", "Bring an obscured target window forward on hover");
        if (setting.id == "window.hideSingleTabWorkbench") row.checkLabel = QCoreApplication::translate("WindowSystem", "Hide the tab bar when a workbench window has one tab");
        if (setting.id == "window.hideSingleTabFloating") row.checkLabel = QCoreApplication::translate("WindowSystem", "Hide the tab bar when a floating window has one tab");
        if (setting.id == "window.hideToolbarOptionsWhenLocked") row.checkLabel = QCoreApplication::translate("WindowSystem", "Hide toolbar options when locked with no overflow");
        window.append(std::move(row));
        if (setting.id == "window.zenFullscreenMode") window += describeViewSettings(manager, currentWindow);
    }
    result += window;
    return result;
}

} // namespace window_system
