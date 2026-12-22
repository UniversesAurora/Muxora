// SPDX-License-Identifier: MIT
#include "user_preferences.hpp"

#include <jsonc/jsonc.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringDecoder>

#include <algorithm>

namespace muxora {
namespace {
constexpr qint64 maximumFileBytes = 1024 * 1024;
constexpr qsizetype maximumRules = 4096;
using window_system::CommandBinding;
using Bindings = QVector<CommandBinding>;



bool supportedLanguage(const QString& id)
{
    return id == QStringLiteral("system") || id == QStringLiteral("zh_CN") || id == QStringLiteral("en");
}

// What a user file holds. One that does not exist has no bytes and an undefined value.
struct UserFile {
    QByteArray bytes;
    QString text;
    QJsonValue value{QJsonValue::Undefined};
};

bool readFile(const QString& path, UserFile& result, QString& error)
{
    if (!QFileInfo::exists(path)) return true;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) { error = file.errorString(); return false; }
    result.bytes = file.read(maximumFileBytes + 1);
    if (result.bytes.size() > maximumFileBytes) { error = QCoreApplication::translate("WindowSystem", "The configuration file exceeds the 1 MiB limit."); return false; }
    QStringDecoder decode(QStringDecoder::Utf8);
    result.text = decode(result.bytes);
    if (decode.hasError()) { error = QCoreApplication::translate("WindowSystem", "The configuration file is not UTF-8 text."); return false; }
    const auto parsed = jsonc::parse(result.text);
    if (!parsed.ok()) {
        error = QCoreApplication::translate("WindowSystem", "Invalid JSON at line %1, column %2.").arg(parsed.errorLine).arg(parsed.errorColumn);
        return false;
    }
    result.value = parsed.value;
    return true;
}

bool writeFile(const QString& path, const QByteArray& bytes, QString& error)
{
    if (bytes.size() > maximumFileBytes) { error = QCoreApplication::translate("WindowSystem", "The configuration file exceeds the 1 MiB limit."); return false; }
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        error = QCoreApplication::translate("WindowSystem", "Cannot create the user configuration directory."); return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        error = file.errorString(); return false;
    }
    return true;
}

// Changes these settings and nothing else in the file.
bool saveSettings(const QString& path, const QList<QPair<QString, QJsonValue>>& settings, QString& error)
{
    UserFile file;
    if (!readFile(path, file, error)) return false;
    if (!file.value.isUndefined() && !file.value.isObject()) {
        error = QCoreApplication::translate("WindowSystem", "settings.json must contain a JSON object."); return false;
    }
    auto text = file.value.isUndefined() ? QStringLiteral("{}\n") : file.text;
    for (const auto& [id, value] : settings) text = *jsonc::setValue(text, {id}, value);
    return writeFile(path, text.toUtf8(), error);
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
    UserFile file;
    if (!readFile(QDir(directory_).filePath(QStringLiteral("settings.json")), file, settingsDiagnostic_)) return;
    if (file.value.isUndefined()) return;
    if (!file.value.isObject()) { settingsDiagnostic_ = QCoreApplication::translate("WindowSystem", "settings.json must contain a JSON object."); return; }
    const auto settings = file.value.toObject();
    auto appearance = interfaceAppearance_;
    const auto family = settings.value(QStringLiteral("workbench.fontFamily"));
    const auto size = settings.value(QStringLiteral("workbench.fontSize"));
    const auto zoom = settings.value(QStringLiteral("window.zoomLevel"));
    if ((!family.isUndefined() && !family.isString()) || (!size.isUndefined() && (!size.isDouble() || size.toDouble() != size.toInt()))
        || (!zoom.isUndefined() && !zoom.isDouble())) {
        settingsDiagnostic_ = QCoreApplication::translate("WindowSystem", "Invalid interface font or zoom setting.");
    } else {
        if (!family.isUndefined()) appearance.fontFamily = family.toString();
        if (!size.isUndefined()) appearance.fontSize = size.toInt();
        if (!zoom.isUndefined()) appearance.zoomLevel = zoom.toDouble();
        if (window_system::validInterfaceAppearance(appearance)) interfaceAppearance_ = appearance;
        else settingsDiagnostic_ = QCoreApplication::translate("WindowSystem", "Invalid interface font or zoom setting.");
    }
    const auto value = settings.value(QStringLiteral("workbench.language"));
    if (value.isUndefined()) return;
    if (!value.isString() || !supportedLanguage(value.toString())) {
        settingsDiagnostic_ = QCoreApplication::translate("WindowSystem", "workbench.language supports only system, zh_CN, or en."); return;
    }
    language_ = value.toString();
}

QString UserPreferences::language() const { return language_; }
bool UserPreferences::saveInterfaceAppearance(const window_system::InterfaceAppearance& value)
{
    if (!window_system::validInterfaceAppearance(value)) return false;
    settingsDiagnostic_.clear();
    if (!saveSettings(QDir(directory_).filePath(QStringLiteral("settings.json")),
                      {{QStringLiteral("workbench.fontFamily"), value.fontFamily}, {QStringLiteral("workbench.fontSize"), value.fontSize},
                       {QStringLiteral("window.zoomLevel"), value.zoomLevel}}, settingsDiagnostic_)) return false;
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
    settingsDiagnostic_.clear();
    if (!saveSettings(QDir(directory_).filePath(QStringLiteral("settings.json")), {{QStringLiteral("workbench.language"), language}}, settingsDiagnostic_)) return false;
    language_ = language;
    return true;
}

bool UserPreferences::loadKeybindings(window_system::CommandRegistry& commands)
{
    if (!defaultsCaptured_) captureDefaultBindings(commands);
    keybindingsDiagnostic_.clear();
    keybindingsWritable_ = false;
    UserFile file;
    // Remembered first: a file that is not valid need not be read again.
    const bool read = readFile(keybindingsPath(), file, keybindingsDiagnostic_);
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
    if (!writeFile(keybindingsPath(), bytes, keybindingsDiagnostic_)) return false;
    keybindingsBytes_ = bytes;
    userRules_ = persistedRules_ = jsonc::parse(text).value.toArray();
    return true;
}

QString UserPreferences::keybindingsPath() const { return QDir(directory_).filePath(QStringLiteral("keybindings.json")); }

bool UserPreferences::keybindingsFileChanged() const
{
    QFile file(keybindingsPath());
    if (!file.open(QIODevice::ReadOnly)) return file.exists() || !keybindingsBytes_.isEmpty();
    return file.read(maximumFileBytes + 1) != keybindingsBytes_;
}

} // namespace muxora
