// SPDX-License-Identifier: MIT
#include <QCoreApplication>
#include "tab_appearance_p.hpp"

#include <QJsonArray>
#include <QSet>
#include <array>

namespace window_system {
namespace {

QJsonObject colorsToJson(const TabVisualColors& colors)
{
    if (!colors.background.isValid() || !colors.text.isValid() || !colors.line.isValid() || !colors.icon.isValid()) return {};
    return {{"background", colors.background.name(QColor::HexArgb)}, {"text", colors.text.name(QColor::HexArgb)},
        {"line", colors.line.name(QColor::HexArgb)}, {"icon", colors.icon.name(QColor::HexArgb)}};
}

bool validColor(const QJsonValue& value)
{
    if (!value.isString()) return false;
    const auto text = value.toString();
    if ((text.size() != 7 && text.size() != 9) || !text.startsWith(QLatin1Char('#'))) return false;
    for (qsizetype index = 1; index < text.size(); ++index) {
        const auto digit = text.at(index).toLower();
        if (!(digit >= QLatin1Char('0') && digit <= QLatin1Char('9'))
            && !(digit >= QLatin1Char('a') && digit <= QLatin1Char('f'))) return false;
    }
    return true;
}

bool validColors(const QJsonValue& value)
{
    if (!value.isObject()) return false;
    const auto object = value.toObject();
    return object.size() == 4 && validColor(object.value("background"))
        && validColor(object.value("text")) && validColor(object.value("line"))
        && validColor(object.value("icon"));
}

constexpr std::array placementNames{std::pair{TabBarPlacement::Top, "top"}, std::pair{TabBarPlacement::Bottom, "bottom"},
    std::pair{TabBarPlacement::Left, "left"}, std::pair{TabBarPlacement::Right, "right"}};
constexpr std::array expansionNames{std::pair{TabRowExpansion::Push, "push"}, std::pair{TabRowExpansion::Overlay, "overlay"}};

template <typename Value, std::size_t Size>
QStringList enumNames(const std::array<std::pair<Value, const char*>, Size>& names)
{
    QStringList result;
    for (const auto& entry : names) result.append(QString::fromLatin1(entry.second));
    return result;
}

} // namespace

const QStringList& tabBarPlacementNames()
{
    static const auto names = enumNames(placementNames);
    return names;
}
const QStringList& tabRowExpansionNames()
{
    static const auto names = enumNames(expansionNames);
    return names;
}

namespace {

// The stored names are English sources; the display name is translated only
// while a built-in preset still has its own ID and name.
//
// One tonal scale per hue (tab strip design 9): a pastel for a resting tab,
// a near-white tint for the active tab (it still reads as joined to the
// white content), a dark text of the same hue, and a vivid line color that
// tab folders and auto-hide rails use. The pastels share one lightness, so
// no color shouts over another, and differ in hue from the violet strip.
struct Seed { const char* id; const char* name; const char* line; const char* resting; const char* active;
              const char* text; const char* icon; };
constexpr Seed paletteSeeds[] = {
    {"gray", QT_TRANSLATE_NOOP("WindowSystem", "Gray"), "#6b7280", "#d9dce1", "#f3f4f6", "#1f2329", "#4b5260"},
    {"blue", QT_TRANSLATE_NOOP("WindowSystem", "Blue"), "#2f6fde", "#c9dafa", "#edf3fe", "#0f2a5c", "#2559b8"},
    {"red", QT_TRANSLATE_NOOP("WindowSystem", "Red"), "#d0393a", "#f6cdcc", "#fdeeee", "#5c1314", "#a92b2c"},
    {"yellow", QT_TRANSLATE_NOOP("WindowSystem", "Gold"), "#b8860b", "#f3e0a8", "#fdf7e4", "#4a3600", "#8a6408"},
    {"green", QT_TRANSLATE_NOOP("WindowSystem", "Green"), "#2e9a57", "#c8ead4", "#edf8f1", "#0f3d21", "#237544"},
    {"pink", QT_TRANSLATE_NOOP("WindowSystem", "Pink"), "#cc3f8f", "#f5cde3", "#fdeef6", "#561339", "#a3306f"},
    {"purple", QT_TRANSLATE_NOOP("WindowSystem", "Purple"), "#8a4fd1", "#d6c1f3", "#f6f0fd", "#351766", "#6d3bb0"},
    {"cyan", QT_TRANSLATE_NOOP("WindowSystem", "Cyan"), "#1a9aa6", "#c4e9ec", "#ecf8f9", "#0b3c41", "#147880"},
    {"orange", QT_TRANSLATE_NOOP("WindowSystem", "Orange"), "#db7419", "#f8d9bb", "#fef2e7", "#5a2c05", "#b05b10"}};

} // namespace

QVector<TabColorPreset> defaultTabColorPresets()
{
    QVector<TabColorPreset> colors;
    colors.reserve(std::size(paletteSeeds));
    for (const auto& seed : paletteSeeds) {
        const QColor line(seed.line), text(seed.text), icon(seed.icon);
        const TabVisualColors active{QColor(seed.active), text, line, icon};
        const TabVisualColors resting{QColor(seed.resting), text, line, icon};
        // Auto-hide rails stand on their own over the content edge: the
        // vivid color with white text, and the pastel while expanded.
        const TabVisualColors railResting{line, QColor("#ffffff"), line, QColor("#ffffff")};
        colors.append({QString::fromLatin1(seed.id), QString::fromLatin1(seed.name),
            active, resting, resting, railResting});
    }
    return colors;
}

QString tabColorDisplayName(const TabColorPreset& preset)
{
    for (const auto& seed : paletteSeeds) {
        if (preset.id == QLatin1String(seed.id) && preset.name == QLatin1String(seed.name))
            return QCoreApplication::translate("WindowSystem", seed.name);
    }
    return preset.name;
}

QJsonArray tabColorsToJson(const QVector<TabColorPreset>& presets)
{
    QJsonArray colors;
    for (const auto& preset : presets) colors.append(QJsonObject{
        {"id", preset.id}, {"name", preset.name}, {"groupActive", colorsToJson(preset.groupActive)},
        {"groupInactive", colorsToJson(preset.groupInactive)}, {"autoHideActive", colorsToJson(preset.autoHideActive)},
        {"autoHideInactive", colorsToJson(preset.autoHideInactive)}});
    return colors;
}

QString tabColorsError(const QJsonValue& palette)
{
    if (palette.toArray().size() > 128) return QCoreApplication::translate("WindowSystem", "Invalid tab color list");
    QSet<QString> ids;
    for (const auto& color : palette.toArray()) {
        if (!color.isObject()) return QCoreApplication::translate("WindowSystem", "Invalid tab color definition");
        const auto definition = color.toObject();
        const auto id = definition.value("id").toString(), name = definition.value("name").toString();
        if (definition.size() != 6 || !definition.value("id").isString() || !definition.value("name").isString()
            || !validColors(definition.value("groupActive")) || !validColors(definition.value("groupInactive"))
            || !validColors(definition.value("autoHideActive")) || !validColors(definition.value("autoHideInactive")))
            return QCoreApplication::translate("WindowSystem", "Tab colors require an ID, name, and four complete states, using #RRGGBB or #AARRGGBB");
        if (id.isEmpty() || id.size() > 128 || name.isEmpty() || name.size() > 256 || ids.contains(id))
            return QCoreApplication::translate("WindowSystem", "Tab appearance contains invalid colors or duplicate IDs");
        ids.insert(id);
    }
    return {};
}

QVector<TabColorPreset> tabColorsFromJson(const QJsonArray& palette)
{
    const auto state = [](const QJsonValue& value) -> TabVisualColors {
        return {QColor(value["background"].toString()), QColor(value["text"].toString()),
            QColor(value["line"].toString()), QColor(value["icon"].toString())};
    };
    QVector<TabColorPreset> colors;
    for (const QJsonValue color : palette)
        colors.append({color["id"].toString(), color["name"].toString(), state(color["groupActive"]),
            state(color["groupInactive"]), state(color["autoHideActive"]), state(color["autoHideInactive"])});
    return colors;
}

} // namespace window_system
