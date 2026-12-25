// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QVector>
#include <memory>

namespace window_system {

enum class ColorThemeType { Light, Dark, HighContrastDark, HighContrastLight };

class ColorId {
public:
    constexpr ColorId() noexcept = default;
    [[nodiscard]] constexpr int index() const noexcept { return index_; }
    [[nodiscard]] constexpr bool isValid() const noexcept { return index_ >= 0; }
    constexpr bool operator==(const ColorId&) const noexcept = default;

private:
    friend class ColorRegistry;
    explicit constexpr ColorId(int index) noexcept : index_(index) {}
    int index_ = -1;
};

// Each is an expression: #rrggbb, #rrggbbaa, none, ref(id), transparent(id, share),
// lighten(id, share), darken(id, share) or mix(id, id, share of the first).
// The functions also take another expression in place of an ID.
struct ColorDefaults {
    QString light;
    QString dark;
    QString hcDark;
    QString hcLight;
};

class ResolvedColors {
public:
    ResolvedColors() = default;
    [[nodiscard]] QColor color(ColorId id) const;
    [[nodiscard]] ColorThemeType type() const noexcept { return type_; }

private:
    friend class ColorRegistry;
    ResolvedColors(ColorThemeType type, QVector<QColor> colors)
        : type_(type), colors_(std::move(colors)) {}
    ColorThemeType type_ = ColorThemeType::Light;
    QVector<QColor> colors_;
};

// The names of colors with their defaults. instance() is shared by all windows
// and only changes on the GUI thread. Nothing is ever removed, so a ColorId
// stays what it is.
class ColorRegistry {
public:
    ColorRegistry();
    ~ColorRegistry();
    ColorRegistry(const ColorRegistry&) = delete;
    ColorRegistry& operator=(const ColorRegistry&) = delete;

    static ColorRegistry& instance();

    ColorId registerColor(QString id, const ColorDefaults& defaults, QString description = {});
    [[nodiscard]] ColorId find(QStringView id) const;
    [[nodiscard]] QString idOf(ColorId color) const;
    [[nodiscard]] int count() const noexcept;

    [[nodiscard]] ResolvedColors resolve(ColorThemeType type,
                                         const QHash<QString, QColor>& explicitColors,
                                         QStringList& diagnostics) const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace window_system
