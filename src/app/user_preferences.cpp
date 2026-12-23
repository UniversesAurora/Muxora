// SPDX-License-Identifier: MIT
#include "user_preferences.hpp"

#include "common/json_file.hpp"
#include <jsonc/jsonc.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>

#include <algorithm>

namespace muxora {
namespace {
constexpr qsizetype maximumRules = 4096;
using window_system::CommandBinding;
using Bindings = QVector<CommandBinding>;

bool supportedLanguage(const QString& id)
{
    return id == QStringLiteral("system") || id == QStringLiteral("zh_CN") || id == QStringLiteral("en");
}

QString ruleCommand(const QJsonValue& rule)
{
    const auto command = rule.toObject().value(QStringLiteral("command")).toString();
    return command.startsWith(QLatin1Char('-')) ? command.sliced(1) : command;
}

// The text with its rules changed to the new ones. Order matters among the
// rules of one command only, so a command keeps those it begins with and the
// others stay where they are.
QString withRules(QString text, const QJsonArray& before, const QJsonArray& after)
{
    QHash<QString, QJsonArray> wanted;
    for (const auto& rule : after) wanted[ruleCommand(rule)].append(rule);
    QHash<QString, qsizetype> kept;
    QSet<QString> changed;
    QList<qsizetype> removed;
    for (qsizetype index = 0; index < before.size(); ++index) {
        const auto id = ruleCommand(before.at(index));
        auto& count = kept[id];
        const auto rules = wanted.value(id);
        if (!changed.contains(id) && count < rules.size() && rules.at(count) == before.at(index)) { ++count; continue; }
        changed.insert(id);
        removed.prepend(index);
    }
    for (const auto index : std::as_const(removed)) text = *jsonc::remove(text, {index});
    QHash<QString, qsizetype> seen;
    for (const auto& rule : after) {
        const auto id = ruleCommand(rule);
        if (seen[id]++ >= kept.value(id)) text = *jsonc::append(text, {}, rule);
    }
    return text;
}

QString keybindingsTemplate()
{
    auto lines = QCoreApplication::translate("WindowSystem", "Keyboard shortcuts. The rules here change the default ones as soon as this file is saved.\nA \"-\" before the command takes that shortcut away from it.\nExample:").split(QLatin1Char('\n'));
    lines.append(QStringLiteral(R"({ "key": "ctrl+k ctrl+t", "command": "terminal.new", "when": "!terminalFocus" })"));
    return QStringLiteral("// ") + lines.join(QStringLiteral("\n// ")) + QStringLiteral("\n[\n]\n");
}

QKeySequence parseSequence(const QString& value)
{
    auto input = value.trimmed();
    if (input.count(QRegularExpression(QStringLiteral("(?<!\\+),"))) >= 4) return {};
    // VS Code separates strokes with spaces; Qt's portable representation uses
    // commas. Keep an actual comma key ("ctrl+,") intact.
    if (!input.contains(QStringLiteral(", ")) && input.contains(QRegularExpression(QStringLiteral("\\s")))) {
        const auto strokes = input.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        if (strokes.size() > 4) return {};
        input = strokes.join(QStringLiteral(", "));
    }
    input.replace(QRegularExpression(QStringLiteral("\\b(?:cmd|win)\\+"), QRegularExpression::CaseInsensitiveOption), QStringLiteral("Meta+"));
    const auto sequence = QKeySequence::fromString(input, QKeySequence::PortableText);
    if (sequence.isEmpty()) return {};
    for (int index = 0; index < sequence.count(); ++index) {
        const auto key = sequence[index].key();
        if (key == Qt::Key_unknown || key == Qt::Key_Control || key == Qt::Key_Shift ||
            key == Qt::Key_Alt || key == Qt::Key_Meta || key == 0) return {};
    }
    return sequence;
}

QString portableSequence(const QKeySequence& sequence)
{
    QStringList strokes;
    for (int index = 0; index < sequence.count(); ++index)
        strokes.append(QKeySequence(sequence[index]).toString(QKeySequence::PortableText).toLower());
    return strokes.join(QLatin1Char(' '));
}

bool sameBinding(const CommandBinding& left, const CommandBinding& right)
{
    return left.sequence == right.sequence && left.args == right.args && left.when == right.when;
}

bool sameBindings(const Bindings& left, const Bindings& right)
{
    return left.size() == right.size() && std::equal(left.cbegin(), left.cend(), right.cbegin(), sameBinding);
}
}

QString resolveUserDirectory(const QString& explicitStateDirectory, const QString& executableDirectory)
{
    if (!explicitStateDirectory.isEmpty()) return QDir(explicitStateDirectory).filePath(QStringLiteral("User"));
    const auto portable = QDir(executableDirectory).filePath(QStringLiteral("data"));
    if (QFileInfo(portable).isDir()) return QDir(portable).filePath(QStringLiteral("User"));
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)).filePath(QStringLiteral("User"));
}

UserPreferences::UserPreferences(QString directory) : directory_(std::move(directory))
{
    readSettings();
    connect(&settingsFile_, &WatchedFiles::changed, this, [this] {
        readSettings();
        emit settingsRead();
    });
}

QString UserPreferences::settingsPath() const { return QDir(directory_).filePath(QStringLiteral("settings.json")); }

void UserPreferences::keep(window_system::SettingsRegistry& settings)
{
    registry_ = &settings;
    connect(&settings, &window_system::SettingsRegistry::changed, this, &UserPreferences::saveSettings);
    readSettings();
}

// Of a file that is not valid nothing is taken, and what it had before stays.
void UserPreferences::readSettings()
{
    settingsFile_.watch({settingsPath()});
    settingsDiagnostic_.clear();
    JsonFile file;
    if (!file.read(settingsPath(), &settingsDiagnostic_)) return;
    if (!file.value.isUndefined() && !file.value.isObject()) {
        settingsDiagnostic_ = QCoreApplication::translate("WindowSystem", "settings.json must contain a JSON object."); return;
    }
    settings_ = file.value.toObject();
    QStringList problems;
    window_system::InterfaceAppearance appearance;
    const auto family = settings_.value(QStringLiteral("workbench.fontFamily"));
    const auto size = settings_.value(QStringLiteral("workbench.fontSize"));
    const auto zoom = settings_.value(QStringLiteral("window.zoomLevel"));
    appearance.fontFamily = family.toString();
    appearance.fontSize = size.toInt(appearance.fontSize);
    appearance.zoomLevel = zoom.toDouble(appearance.zoomLevel);
    if ((family.isUndefined() || family.isString()) && (size.isUndefined() || size.toDouble() == size.toInt(-1)) && (zoom.isUndefined() || zoom.isDouble())
        && window_system::validInterfaceAppearance(appearance)) interfaceAppearance_ = appearance;
    else problems << QCoreApplication::translate("WindowSystem", "Invalid interface font or zoom setting.");
    const auto language = settings_.value(QStringLiteral("workbench.language"));
    if (language.isUndefined() || supportedLanguage(language.toString())) language_ = language.toString(QStringLiteral("system"));
    else problems << QCoreApplication::translate("WindowSystem", "workbench.language supports only system, zh_CN, or en.");
    if (registry_) {
        if (const auto invalid = registry_->load(settings_); !invalid.isEmpty())
            problems << QCoreApplication::translate("WindowSystem", "Not valid in settings.json, and not changed: %1").arg(invalid.join(QStringLiteral(", ")));
    }
    settingsDiagnostic_ = problems.join(QLatin1Char('\n'));
}

// A value that came from the file is not written back.
void UserPreferences::saveSettings(const QStringList& ids)
{
    QList<QPair<QString, QJsonValue>> changes;
    for (const auto& id : ids) {
        const auto value = registry_->value(id), usual = registry_->find(id)->defaultValue;
        if (value != settings_.value(id)) changes.append({id, value == usual ? QJsonValue(QJsonValue::Undefined) : value});
    }
    if (!writeSettings(changes)) emit settingsRead();
}

// Changes these settings and nothing else in the file. An undefined one goes.
bool UserPreferences::writeSettings(const QList<QPair<QString, QJsonValue>>& changes)
{
    settingsDiagnostic_.clear();
    JsonFile file;
    if (!file.read(settingsPath(), &settingsDiagnostic_)) return false;
    if (!file.value.isUndefined() && !file.value.isObject()) {
        settingsDiagnostic_ = QCoreApplication::translate("WindowSystem", "settings.json must contain a JSON object."); return false;
    }
    const auto before = file.value.isUndefined() ? QStringLiteral("{}\n") : file.text;
    auto text = before;
    for (const auto& [id, value] : changes) {
        if (!value.isUndefined()) text = *jsonc::setValue(text, {id}, value);
        else if (file.value.toObject().contains(id)) text = *jsonc::remove(text, {id});
    }
    if (text != before && !JsonFile::write(settingsPath(), text.toUtf8(), &settingsDiagnostic_)) return false;
    settingsFile_.watch({settingsPath()});
    for (const auto& [id, value] : changes) {
        if (value.isUndefined()) settings_.remove(id);
        else settings_.insert(id, value);
    }
    return true;
}

QString UserPreferences::language() const { return language_; }
bool UserPreferences::saveInterfaceAppearance(const window_system::InterfaceAppearance& value)
{
    if (!window_system::validInterfaceAppearance(value)) return false;
    if (value == interfaceAppearance_) return true;
    if (!writeSettings({{QStringLiteral("workbench.fontFamily"), value.fontFamily}, {QStringLiteral("workbench.fontSize"), value.fontSize},
                        {QStringLiteral("window.zoomLevel"), value.zoomLevel}})) return false;
    interfaceAppearance_ = value;
    return true;
}
QString UserPreferences::diagnostic() const
{
    QStringList errors;
    if (!settingsDiagnostic_.isEmpty()) errors.append(settingsDiagnostic_);
    if (!keybindingsDiagnostic_.isEmpty()) errors.append(keybindingsDiagnostic_);
    return errors.join(QLatin1Char('\n'));
}

bool UserPreferences::saveLanguage(const QString& language)
{
    if (!supportedLanguage(language)) { settingsDiagnostic_ = QCoreApplication::translate("WindowSystem", "Unsupported display language."); return false; }
    if (language == language_) return true;
    if (!writeSettings({{QStringLiteral("workbench.language"), language}})) return false;
    language_ = language;
    return true;
}

bool UserPreferences::loadKeybindings(window_system::CommandRegistry& commands)
{
    if (!defaultsCaptured_) captureDefaultBindings(commands);
    keybindingsDiagnostic_.clear();
    keybindingsWritable_ = false;
    JsonFile file;
    // Remembered first: a file that is not valid need not be read again.
    const bool read = file.read(keybindingsPath(), &keybindingsDiagnostic_);
    keybindingsBytes_ = file.bytes;
    if (!read) return false;
    const auto rules = file.value.toArray();
    if (!file.value.isUndefined() && (!file.value.isArray() || rules.size() > maximumRules)) {
        keybindingsDiagnostic_ = QCoreApplication::translate("WindowSystem", "keybindings.json must contain a JSON array with at most 4096 entries."); return false;
    }
    QMap<QString, Bindings> bindings;
    for (const auto& command : commands.commands()) {
        if (!defaults_.contains(command.id)) defaults_.insert(command.id, command.bindings);
        bindings.insert(command.id, defaults_.value(command.id, command.bindings));
    }
    int index = 0;
    for (const auto& value : rules) {
        ++index;
        const auto reject = [this, index](const QString& reason) {
            keybindingsDiagnostic_ = QCoreApplication::translate("WindowSystem", "Keybinding rule %1: %2").arg(index).arg(reason); return false;
        };
        if (!value.isObject()) return reject(QCoreApplication::translate("WindowSystem", "The rule must be an object."));
        const auto rule = value.toObject();
        for (const auto& key : rule.keys()) if (key != QStringLiteral("key") && key != QStringLiteral("command") && key != QStringLiteral("args") && key != QStringLiteral("when"))
            return reject(QCoreApplication::translate("WindowSystem", "Unsupported field: %1").arg(key));
        if (!rule.value(QStringLiteral("command")).isString() || !rule.value(QStringLiteral("key")).isString())
            return reject(QCoreApplication::translate("WindowSystem", "command and key must be strings."));
        auto command = rule.value(QStringLiteral("command")).toString();
        const auto key = rule.value(QStringLiteral("key")).toString();
        const bool remove = command.startsWith(QLatin1Char('-'));
        if (remove) command.remove(0, 1);
        const auto sequence = parseSequence(key);
        if (command.isEmpty() || command.size() > 256 || key.size() > 256 || sequence.isEmpty())
            return reject(QCoreApplication::translate("WindowSystem", "Invalid command ID or shortcut."));
        if (rule.contains(QStringLiteral("args")) && !rule.value(QStringLiteral("args")).isObject())
            return reject(QCoreApplication::translate("WindowSystem", "args must be an object."));
        if (rule.contains(QStringLiteral("when")) && !rule.value(QStringLiteral("when")).isString())
            return reject(QCoreApplication::translate("WindowSystem", "when must be a string."));
        QString problem;
        const auto when = window_system::normalizedWhen(rule.value(QStringLiteral("when")).toString(), &problem);
        if (!when) return reject(problem);
        if (!commands.find(command)) continue;
        if (remove) {
            auto& values = bindings[command];
            const bool matchArguments = rule.contains(QStringLiteral("args"));
            const auto arguments = rule.value(QStringLiteral("args")).toObject().toVariantMap();
            values.erase(std::remove_if(values.begin(), values.end(), [&](const CommandBinding& binding) {
                return binding.sequence == sequence && (!matchArguments || binding.args == arguments)
                    && (!rule.contains(QStringLiteral("when")) || binding.when == *when);
            }), values.end());
        } else {
            CommandBinding binding{sequence, rule.value(QStringLiteral("args")).toObject().toVariantMap(), *when};
            // Editing one of a command's bindings saves all of them, so a rule
            // that repeats a default is still that default.
            const auto defaults = defaults_.value(command);
            if (std::none_of(defaults.cbegin(), defaults.cend(), [&](const CommandBinding& item) { return sameBinding(item, binding); }))
                binding.source = window_system::BindingSource::User;
            auto& values = bindings[command];
            if (std::none_of(values.cbegin(), values.cend(), [&binding](const CommandBinding& existing) { return sameBinding(existing, binding); }))
                values.append(binding);
        }
    }
    // Validate and commit the entire batch atomically. A rejected binding never
    // exposes partially imported values to registry observers.
    QHash<QString, Bindings> batch;
    for (auto it = bindings.cbegin(); it != bindings.cend(); ++it) batch.insert(it.key(), it.value());
    if (!commands.setBindingsBatch(std::move(batch))) {
        keybindingsDiagnostic_ = QCoreApplication::translate("WindowSystem", "The keybinding rules exceed command binding limits. Existing bindings were kept."); return false;
    }
    userRules_ = rules;
    persistedRules_ = rules;
    observedBindings_ = std::move(bindings);
    keybindingsWritable_ = true;
    return true;
}

bool UserPreferences::restoreDefaultBindings(window_system::CommandRegistry& commands) const
{
    if (!defaultsCaptured_) return true;
    QHash<QString, Bindings> batch;
    for (auto it = defaults_.cbegin(); it != defaults_.cend(); ++it)
        if (commands.find(it.key())) batch.insert(it.key(), it.value());
    return commands.setBindingsBatch(std::move(batch));
}

void UserPreferences::captureDefaultBindings(const window_system::CommandRegistry& commands)
{
    defaults_.clear(); observedBindings_.clear();
    for (const auto& command : commands.commands()) {
        defaults_.insert(command.id, command.bindings);
        observedBindings_.insert(command.id, command.bindings);
    }
    defaultsCaptured_ = true;
}

bool UserPreferences::stageKeybindings(const window_system::CommandRegistry& commands)
{
    if (!defaultsCaptured_ || !keybindingsWritable_) return false;
    QMap<QString, Bindings> current;
    for (const auto& command : commands.commands()) current.insert(command.id, command.bindings);
    if (current == observedBindings_) return true;
    // The rules of a command stay as they were written until its bindings
    // change, also when an unloaded extension takes the command away.
    const auto changed = [&](const QString& id) {
        return current.contains(id) && observedBindings_.contains(id) && current.value(id) != observedBindings_.value(id);
    };
    QJsonArray rules;
    for (const auto& value : userRules_)
        if (!changed(ruleCommand(value))) rules.append(value);
    const auto appendRules = [&rules](const QString& id, const Bindings& defaults, const Bindings& effective) {
        if (sameBindings(defaults, effective)) return;
        for (const auto& binding : defaults)
            rules.append(QJsonObject{{QStringLiteral("key"), portableSequence(binding.sequence)},
                {QStringLiteral("command"), QLatin1Char('-') + id}});
        for (const auto& binding : effective) {
            QJsonObject rule{{QStringLiteral("key"), portableSequence(binding.sequence)}, {QStringLiteral("command"), id}};
            if (!binding.when.isEmpty()) rule.insert(QStringLiteral("when"), binding.when);
            if (!binding.args.isEmpty()) rule.insert(QStringLiteral("args"), QJsonObject::fromVariantMap(binding.args));
            rules.append(rule);
        }
    };
    for (auto it = current.cbegin(); it != current.cend(); ++it) {
        if (!defaults_.contains(it.key())) defaults_.insert(it.key(), it.value());
        if (changed(it.key())) appendRules(it.key(), defaults_.value(it.key()), it.value());
    }
    if (rules.size() > maximumRules) {
        keybindingsDiagnostic_ = QCoreApplication::translate("WindowSystem", "The keybinding rules exceed the 4096-entry limit.");
        return false;
    }
    for (auto it = defaults_.begin(); it != defaults_.end();)
        if (!current.contains(it.key())) it = defaults_.erase(it); else ++it;
    observedBindings_ = std::move(current);
    userRules_ = std::move(rules);
    return true;
}

bool UserPreferences::saveKeybindings(const window_system::CommandRegistry& commands)
{
    if (!defaultsCaptured_ || !keybindingsWritable_) {
        if (keybindingsDiagnostic_.isEmpty()) keybindingsDiagnostic_ = QCoreApplication::translate("WindowSystem", "The keybindings file has not been read successfully. The original file was kept.");
        return false;
    }
    if (!stageKeybindings(commands)) return false;
    if (keybindingsFileChanged()) {
        keybindingsDiagnostic_ = QCoreApplication::translate("WindowSystem", "The keybindings file changed externally and was not overwritten.");
        return false;
    }
    keybindingsDiagnostic_.clear();
    const auto text = withRules(keybindingsBytes_.isEmpty() ? keybindingsTemplate() : QString::fromUtf8(keybindingsBytes_), persistedRules_, userRules_);
    const auto bytes = text.toUtf8();
    if (!JsonFile::write(keybindingsPath(), bytes, &keybindingsDiagnostic_)) return false;
    keybindingsBytes_ = bytes;
    userRules_ = persistedRules_ = jsonc::parse(text).value.toArray();
    return true;
}

QString UserPreferences::keybindingsPath() const { return QDir(directory_).filePath(QStringLiteral("keybindings.json")); }

bool UserPreferences::keybindingsFileChanged() const
{
    QFile file(keybindingsPath());
    if (!file.open(QIODevice::ReadOnly)) return file.exists() || !keybindingsBytes_.isEmpty();
    return file.read(JsonFile::maximumBytes + 1) != keybindingsBytes_;
}

} // namespace muxora
