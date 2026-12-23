// SPDX-License-Identifier: MIT
#include <window_system/settings_registry.hpp>

#include <algorithm>
#include <cmath>

namespace window_system {
namespace {

bool valid(const SettingDefinition& setting, const QJsonValue& value)
{
    using enum SettingDefinition::Kind;
    const auto inRange = [&] { return value.isDouble() && value.toDouble() >= setting.minimum && value.toDouble() <= setting.maximum; };
    switch (setting.kind) {
    case Choice:
        return (setting.otherText && value.isString())
            || std::ranges::find(setting.choices, value, &SettingDefinition::Choice::value) != setting.choices.end();
    case Integer: return inRange() && std::trunc(value.toDouble()) == value.toDouble();
    case Real: return inRange();
    case Toggle:
    case Text:
    case Json: return value.type() == setting.defaultValue.type();
    }
    Q_UNREACHABLE_RETURN(false);
}

} // namespace

void SettingsRegistry::add(const SettingDefinition& definition)
{
    Q_ASSERT(!find(definition.id) && valid(definition, definition.defaultValue));
    definitions_ << definition;
    values_.insert(definition.id, definition.defaultValue);
}

void SettingsRegistry::setChoices(const QString& id, const QVector<SettingDefinition::Choice>& choices)
{
    const auto setting = std::ranges::find(definitions_, id, &SettingDefinition::id);
    Q_ASSERT(setting != definitions_.end());
    setting->choices = choices;
}

const SettingDefinition* SettingsRegistry::find(const QString& id) const
{
    const auto setting = std::ranges::find(definitions_, id, &SettingDefinition::id);
    return setting == definitions_.end() ? nullptr : &*setting;
}

QJsonValue SettingsRegistry::value(const QString& id) const
{
    Q_ASSERT(find(id));
    return values_.value(id);
}

QJsonValue SettingsRegistry::value(const QString& id, const QJsonObject& own) const
{
    const auto* setting = find(id);
    Q_ASSERT(setting);
    const auto found = own.constFind(id);
    return found != own.constEnd() && setting->perContent && valid(*setting, *found) ? *found : values_.value(id);
}

QStringList SettingsRegistry::invalid(const QJsonObject& own) const
{
    QStringList result;
    for (auto it = own.begin(); it != own.end(); ++it) {
        const auto* setting = find(it.key());
        if (setting && !(setting->perContent && valid(*setting, *it))) result << it.key();
    }
    return result;
}

bool SettingsRegistry::setValue(const QString& id, const QJsonValue& value)
{
    const auto* setting = find(id);
    if (!setting || !valid(*setting, value)) return false;
    if (values_.value(id) == value) return true;
    values_.insert(id, value);
    emit changed({id});
    return true;
}

QStringList SettingsRegistry::load(const QJsonObject& values)
{
    QStringList different, invalid;
    for (const auto& setting : std::as_const(definitions_)) {
        const auto value = values.contains(setting.id) ? values.value(setting.id) : setting.defaultValue;
        if (values_.value(setting.id) == value) continue;
        if (!valid(setting, value)) {
            invalid << setting.id;
            continue;
        }
        values_.insert(setting.id, value);
        different << setting.id;
    }
    if (!different.isEmpty()) emit changed(different);
    return invalid;
}

} // namespace window_system
