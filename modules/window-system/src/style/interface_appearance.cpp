// SPDX-License-Identifier: MIT
#include <window_system/interface_appearance.hpp>
#include "platform/font_families.hpp"

#include <QGuiApplication>
#include <QFontDatabase>
#include <QPointer>
#include <algorithm>
#include <cmath>
#include <utility>

namespace window_system {
namespace {
QPointer<InterfaceAppearanceController> instance;
constexpr auto styleHint = QFont::SansSerif;
struct PreparedFont {
    QStringList requested;
    QFont::StyleHint hint;
    QStringList families;
    void prepare()
    {
        families = resolvePlatformFontFamilies(requested);
        prefillFontFallbacks(families, hint);
    }
};
QList<PreparedFont> preparedFonts; // Beside the interface's.

QStringList defaults()
{
#ifdef Q_OS_WIN
    return {QStringLiteral("Segoe UI"), QStringLiteral("Microsoft YaHei"), QStringLiteral("sans-serif")};
#else
    return QFontDatabase::systemFont(QFontDatabase::GeneralFont).families();
#endif
}
}

QStringList interfaceFontFamilies(const QString& value)
{
    QStringList families;
    QString family; QChar quote;
    const auto append = [&] { const auto name = family.trimmed(); if (!name.isEmpty() && !families.contains(name, Qt::CaseInsensitive)) families.append(name); family.clear(); };
    for (const auto ch : value) {
        if (!quote.isNull()) { if (ch == quote) quote = {}; else family += ch; }
        else if (ch == '\'' || ch == '"') quote = ch;
        else if (ch == ',') append();
        else family += ch;
    }
    if (!quote.isNull()) return {};
    append();
    return families;
}

QFont prepareFont(QFont font)
{
    auto known = std::ranges::find_if(preparedFonts, [&](const PreparedFont& other) {
        return other.requested == font.families() && other.hint == font.styleHint();
    });
    if (known == preparedFonts.end()) {
        preparedFonts.append({font.families(), font.styleHint(), {}});
        known = std::prev(preparedFonts.end());
        known->prepare();
    }
    font.setFamilies(known->families);
    return font;
}

bool validInterfaceAppearance(const InterfaceAppearance& value)
{
    if (value.fontSize < InterfaceAppearance::minimumFontSize || value.fontSize > InterfaceAppearance::maximumFontSize || !std::isfinite(value.zoomLevel)
        || value.zoomLevel < InterfaceAppearance::minimumZoomLevel || value.zoomLevel > InterfaceAppearance::maximumZoomLevel
        || value.fontFamily.size() > InterfaceAppearance::maximumFamilyText) return false;
    const auto families = interfaceFontFamilies(value.fontFamily);
    return value.fontFamily.trimmed().isEmpty() || (!families.isEmpty() && families.size() <= 32);
}
double interfaceScaleForZoom(double level) { return std::pow(1.2, level); }

struct InterfaceAppearanceController::Private {
    InterfaceAppearance value;
    QFont originalFont;
    QStringList families;
};

InterfaceAppearanceController::InterfaceAppearanceController(QObject* parent)
    : QObject(parent), d(std::make_unique<Private>())
{
    Q_ASSERT(qGuiApp && !instance);
    d->originalFont = QGuiApplication::font();
    d->families = resolvePlatformFontFamilies(defaults());
    prefillFontFallbacks(d->families, styleHint);
    instance = this;
    QGuiApplication::setFont(font());
    connect(qGuiApp, &QGuiApplication::fontDatabaseChanged, this, [this] {
        const auto names = resolvePlatformFontFamilies(d->value.fontFamily.trimmed().isEmpty()
            ? defaults() : interfaceFontFamilies(d->value.fontFamily));
        // Qt drops its fallback lists with the database.
        prefillFontFallbacks(names, styleHint);
        for (auto& other : preparedFonts) other.prepare();
        if (names == d->families) return;
        d->families = names; applyAppearance();
    });
}
InterfaceAppearanceController::~InterfaceAppearanceController()
{
    disconnect(qGuiApp, nullptr, this, nullptr);
    instance.clear(); detail::interfaceScaleValue = 1;
    QGuiApplication::setFont(d->originalFont);
}
InterfaceAppearanceController* InterfaceAppearanceController::applicationInstance() { return instance; }
InterfaceAppearance InterfaceAppearanceController::appearance() const { return d->value; }
QFont InterfaceAppearanceController::font() const
{
    auto font = d->originalFont;
    font.setFamilies(d->families);
    font.setStyleHint(styleHint);
#ifdef Q_OS_WIN
    // Qt's default hinting uses asymmetric DirectWrite rendering at small
    // logical sizes, even on high-DPI displays. Natural symmetric coverage
    // preserves fine strokes without snapping their vertical shape to rows.
    // This keeps system ClearType/grayscale policy and native DPR rendering.
    font.setHintingPreference(QFont::PreferNoHinting);
#endif
    font.setPointSizeF(d->value.fontSize * interfaceScale() * 72.0 / 96.0);
    return font;
}
bool InterfaceAppearanceController::setAppearance(const InterfaceAppearance& value)
{
    if (!validInterfaceAppearance(value)) return false;
    if (value == d->value) return true;
    if (value.fontFamily != d->value.fontFamily) {
        d->families = resolvePlatformFontFamilies(value.fontFamily.trimmed().isEmpty() ? defaults() : interfaceFontFamilies(value.fontFamily));
        prefillFontFallbacks(d->families, styleHint);
    }
    d->value = value; detail::interfaceScaleValue = interfaceScaleForZoom(value.zoomLevel);
    applyAppearance();
    return true;
}
void InterfaceAppearanceController::applyAppearance()
{
    QGuiApplication::setFont(font());
    emit appearanceChanged();
}
} // namespace window_system
