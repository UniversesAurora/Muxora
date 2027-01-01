// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QString>
#include <QVariant>
#include <QVector>
#include <window_system/layout_model.hpp>
#include <window_system/settings_registry.hpp>
#include <functional>

namespace window_system {
class WindowManager;
struct TabAppearance;

// One built-in setting as a settings page lists it, independent of the
// presentation. The control follows the kind (settings design §3): a switch,
// a pop-up button, a number box with an optional unit, a text field, a slider
// over the common part of a number's range next to a number box for all of
// it, a button that opens a JSON text, a row of colors, or a button that does
// something.
struct SettingDescription {
    enum class Kind { Toggle, Choice, Integer, Real, Text, IntegerSlider, Json, Color, Action };
    struct Choice {
        QString label;
        QVariant value;
        QColor color; // Color
    };
    QString category; // The ID of a page or section.
    QString id;       // The setting's stable ID.
    QString title;
    QString description;
    Kind kind = Kind::Toggle;
    QVector<Choice> choices; // Choice and Color
    QVariant defaultValue;
    double minimum = 0, maximum = 0, step = 1;
    int decimals = 0;        // Real
    QString suffix;          // Number boxes: a unit such as " px".
    int sliderMaximum = 0;   // IntegerSlider: the slider covers 0 to this.
    int maximumLength = 0;   // Text: 0 for no limit.
    QString placeholder;     // Text
    QString button;          // Action: its text. read gives what the row explains.
    std::function<void()> run; // Action
    std::function<QVariant()> read;
    // Applies a value from the control; false leaves the setting as it was.
    std::function<bool(const QVariant&)> write;
    // Whether the control can be edited now; always when unset.
    std::function<bool()> enabled;
    // Unset compares the current value with defaultValue.
    std::function<bool()> isDefault;
    // Unset writes defaultValue.
    std::function<void()> reset;
    // Json: read gives the text and write takes one; what is wrong with it.
    std::function<QString(const QString& text)> problem;
};

// The categories and settings the Quick settings page shows, in page order.
[[nodiscard]] QVector<SettingCategory> settingCategories(WindowManager* manager);
// Resolve the page's current window when reading or editing visibility, so a
// page moved to another window follows that window without being recreated.
[[nodiscard]] QVector<SettingDescription> describeSettings(WindowManager* manager,
    const std::function<WindowId()>& currentWindow);
[[nodiscard]] QVector<SettingCategory> contentSettingCategories(WindowManager* manager,
    const std::function<bool(const SettingDefinition&)>& includes);
[[nodiscard]] QVector<SettingDescription> describeContentSettings(WindowManager* manager,
    const ContentSettingsOptions& options);

[[nodiscard]] QVector<SettingDescription> describeViewSettings(WindowManager* manager,
    const std::function<WindowId()>& currentWindow);
struct WindowBehavior;
void declareWindowBehavior(SettingsRegistry& settings);
void declareTabAppearance(SettingsRegistry& settings);
void readWindowBehavior(const SettingsRegistry& settings, WindowBehavior& value);
void readTabAppearance(const SettingsRegistry& settings, TabAppearance& value);
void describeTabControl(SettingDescription& setting, WindowManager* owner);

} // namespace window_system
