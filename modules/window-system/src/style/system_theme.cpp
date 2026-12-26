// SPDX-License-Identifier: MIT
#include <window_system/system_theme.hpp>

#include "platform/system_accent.hpp"
#include <window_system/theme.hpp>
#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QEvent>
#include <QGuiApplication>
#include <QStyleHints>

namespace window_system {
namespace {

const auto accentSetting = QStringLiteral("workbench.accentColor");

// Those of macOS 27, which has some lighter in the dark.
struct Accent {
    const char* id;
    const char* label;
    QRgb light, dark;
};
constexpr Accent accents[] = {
    {"blue", QT_TRANSLATE_NOOP("WindowSystem", "Blue"), 0xff007aff, 0xff007aff},
    {"purple", QT_TRANSLATE_NOOP("WindowSystem", "Purple"), 0xff953d96, 0xffa550a7},
    {"pink", QT_TRANSLATE_NOOP("WindowSystem", "Pink"), 0xfff74f9e, 0xfff74f9e},
    {"red", QT_TRANSLATE_NOOP("WindowSystem", "Red"), 0xffe0383e, 0xffff5257},
    {"orange", QT_TRANSLATE_NOOP("WindowSystem", "Orange"), 0xfff7821b, 0xfff7821b},
    {"yellow", QT_TRANSLATE_NOOP("WindowSystem", "Yellow"), 0xffffc726, 0xffffc600},
    {"green", QT_TRANSLATE_NOOP("WindowSystem", "Green"), 0xff62ba46, 0xff62ba46},
    {"graphite", QT_TRANSLATE_NOOP("WindowSystem", "Graphite"), 0xff989898, 0xff8c8c8c},
};

bool isDark() { return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark; }

QVector<SettingDefinition::Choice> accentChoices()
{
    QVector<SettingDefinition::Choice> result{
        {QCoreApplication::translate("WindowSystem", "The color chosen in the system"), QStringLiteral("system"), systemAccentColor()}};
    for (const auto& accent : accents)
        result.append({QCoreApplication::translate("WindowSystem", accent.label), QLatin1String(accent.id), QColor(isDark() ? accent.dark : accent.light)});
    return result;
}

class SystemTheme final : public QObject {
public:
    explicit SystemTheme(WindowManager& manager) : QObject(&manager), manager_(manager)
    {
        manager.settings().add({.category = QStringLiteral("interface"), .id = accentSetting,
            .title = QCoreApplication::translate("WindowSystem", "Accent color"),
            .description = QCoreApplication::translate("WindowSystem", "The color of selections, buttons and switches."),
            .kind = SettingDefinition::Kind::Color, .defaultValue = QStringLiteral("system"), .choices = accentChoices()});
        connect(&manager.settings(), &SettingsRegistry::changed, this, [this](const QStringList& ids) {
            if (ids.contains(accentSetting)) apply();
        });
        connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] { refresh(); });
        qGuiApp->installEventFilter(this);
        apply();
    }

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == qGuiApp && event->type() == QEvent::ApplicationPaletteChange) refresh();
        return false;
    }

private:
    void refresh()
    {
        manager_.settings().setChoices(accentSetting, accentChoices());
        apply();
    }

    void apply()
    {
        const auto& setting = *manager_.settings().find(accentSetting);
        const auto value = manager_.settings().value(accentSetting);
        const auto choice = std::ranges::find(setting.choices, value, &SettingDefinition::Choice::value);
        const QColor accent = choice != setting.choices.end() ? choice->color : QColor(value.toString());
        const auto theme = withAccent(isDark() ? darkTheme() : defaultTheme(), accent);
        if (theme.name != manager_.theme().name || theme.accent != manager_.theme().accent) manager_.setTheme(theme);
    }

    WindowManager& manager_;
};

} // namespace

void followSystemTheme(WindowManager& manager) { new SystemTheme(manager); }

} // namespace window_system
