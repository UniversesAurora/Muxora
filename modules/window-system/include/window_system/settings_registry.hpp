// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QStringList>
#include <QVector>
#include <functional>

namespace window_system {

// A page of the settings, or with "page/section" as its ID a group on one.
struct SettingCategory {
    QString id;
    QString title;
    QString description; // Section: shown under the title.
    QString symbol = QStringLiteral("settings"); // Page: its icon, a name in GlassUi's SymbolSet, on a tile of this color.
    QColor color = QColor(0x8e8e93);
    friend bool operator==(const SettingCategory&, const SettingCategory&) = default;
};

// A setting that the host declares, with values as they stand in JSON.
struct SettingDefinition {
    enum class Kind {
        Toggle,
        Choice, // One of `choices`.
        Integer,
        Real,
        Text,
        StringList,
        Json, // An object or an array, as the default is.
        Color, // One of `choices`, or "#rrggbb".
    };
    struct Choice {
        QString label;
        QJsonValue value;
        QColor color; // Color
    };
    QString category;
    QString id;
    QString title;
    QString description;
    Kind kind = Kind::Toggle;
    QJsonValue defaultValue;
    QVector<Choice> choices;
    bool otherText = false; // Choice: a text that is not among them now is valid too.
    double minimum = 0, maximum = 0; // Integer and Real.
    int decimals = 0;                // Real
    QString suffix;                  // Integer and Real: a unit such as " px".
    QString placeholder;             // Text
    QString (*jsonError)(const QJsonValue&) = nullptr; // Json: what is wrong with it, or empty.
    bool perContent = false;         // One content can have a value of its own, for `own` below.
    std::function<bool()> enabled = {}; // Whether it has an effect now; always when unset. Read again whenever a setting changes.
};

// A row of the settings page that does something instead of having a value.
struct SettingAction {
    QString category;
    QString id;
    QString title;
    std::function<QString()> description; // Read again whenever a setting changes, and after run().
    QString button;
    std::function<void()> run;
    std::function<bool()> enabled = {};
};

// The settings of the host and their values. The settings page lists them,
// and whoever uses one follows changed(). It reads and writes no files.
class SettingsRegistry final : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    void addCategory(const SettingCategory& category) { categories_ << category; }
    // The id is new, and the default valid.
    void add(const SettingDefinition& definition);
    // Its value is kept for when it is declared again.
    void remove(const QString& id);
    // The id is new among the settings and actions. It comes after the settings of its category.
    void addAction(const SettingAction& action);
    void removeAction(const QString& id);
    // What an action shows or whether it can run has changed by itself.
    void refreshActions() { emit actionsChanged(); }
    // For choices that come and go.
    void setChoices(const QString& id, const QVector<SettingDefinition::Choice>& choices);

    [[nodiscard]] const QVector<SettingCategory>& categories() const { return categories_; }
    [[nodiscard]] const QVector<SettingDefinition>& definitions() const { return definitions_; }
    [[nodiscard]] const QVector<SettingAction>& actions() const { return actions_; }
    // Null when nobody declared it.
    [[nodiscard]] const SettingDefinition* find(const QString& id) const;

    [[nodiscard]] QJsonValue value(const QString& id) const;
    // For a content with values of its own, by ID; the common value where it
    // has none that is valid.
    [[nodiscard]] QJsonValue value(const QString& id, const QJsonObject& own) const;
    // Those that are not valid, or not for one content alone. Ids that nobody
    // declared are not looked at.
    [[nodiscard]] QStringList invalid(const QJsonObject& own) const;
    // Whether the setting can have this value.
    [[nodiscard]] static bool valid(const SettingDefinition& setting, const QJsonValue& value, QString* error = nullptr);
    [[nodiscard]] bool accepts(const QString& id, const QJsonValue& value, QString* error = nullptr) const;
    // False when it cannot.
    bool setValue(const QString& id, const QJsonValue& value, QString* error = nullptr);
    // All of them, or none when one is not valid.
    bool setValues(const QJsonObject& changes, QString* error = nullptr);
    // Takes all values from what the user wrote; one that is left out goes
    // back to its default. Returns those that are not valid and stay as they
    // were. Ids that nobody declared are not looked at.
    QStringList load(const QJsonObject& values);

signals:
    void definitionsChanged();
    // After all of them have their new values.
    void changed(const QStringList& ids);
    void actionsChanged();

private:
    QVector<SettingCategory> categories_;
    QVector<SettingDefinition> definitions_;
    QVector<SettingAction> actions_;
    QJsonObject values_; // Of all definitions.
    QJsonObject undeclared_; // Values of settings that may be declared later.
};

/// What a per-content settings page reads and writes on behalf of one session,
/// host or profile. Writing a value equal to the global setting clears the
/// override so the item follows global settings again.
struct ContentSettingsOptions {
    std::function<QJsonObject()> read;
    /// Undefined removes the override for `id`.
    std::function<bool(const QString& id, const QJsonValue& value)> write;
    /// Filters `perContent` definitions; unset includes all of them.
    std::function<bool(const SettingDefinition&)> includes = {};
    /// Unset means always editable; false disables every control.
    std::function<bool()> exists = {};
};

} // namespace window_system
