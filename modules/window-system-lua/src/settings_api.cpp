// SPDX-License-Identifier: MIT
#include <QCoreApplication>
#include "script_host_p.hpp"
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <algorithm>

namespace window_system_lua {
using namespace window_system;
namespace {
[[noreturn]] void refuse(const QString &message) { throw std::runtime_error(message.toUtf8().constData()); }

double real(const QVariant &value) {
    const auto number = QJsonValue::fromVariant(value);
    if (!number.isDouble())
        refuse(QCoreApplication::translate("WindowSystem", "Expected a number"));
    return number.toDouble();
}

// A Lua table without content could be either; it arrives as an object.
QJsonValue jsonFor(const SettingDefinition &setting, const QVariant &value) {
    const auto json = QJsonValue::fromVariant(value);
    const bool list = setting.kind == SettingDefinition::Kind::StringList || setting.defaultValue.isArray();
    return list && json.isObject() && json.toObject().isEmpty() ? QJsonArray() : json;
}

// What the IDs of a script's settings start with: the name of its file, or of
// the folder of a module that is one.
QString nameOfScript(const QString &chunk) {
    const QFileInfo file(chunk.startsWith(QLatin1Char('@')) ? chunk.sliced(1) : chunk);
    const auto name = file.completeBaseName();
    return name == QLatin1String("init") ? QFileInfo(file.path()).fileName() : name;
}

SettingDefinition readDefinition(const QVariantMap &spec) {
    using Kind = SettingDefinition::Kind;
    static const QHash<QString, Kind> kinds{{"boolean", Kind::Toggle}, {"integer", Kind::Integer}, {"number", Kind::Real},
                                            {"string", Kind::Text},    {"stringList", Kind::StringList}, {"object", Kind::Json}};
    static const QSet<QString> fields{"id", "type", "default", "title", "description", "enum", "minimum", "maximum"};
    for (const auto &field : spec.keys())
        if (!fields.contains(field))
            refuse(QCoreApplication::translate("WindowSystem", "Unsupported setting field: %1").arg(field));
    const auto type = text({spec.value("type")}, 0);
    if (!kinds.contains(type))
        refuse(QCoreApplication::translate("WindowSystem", "Unsupported setting type: %1").arg(type));
    SettingDefinition setting{.category = "application", .id = text({spec.value("id")}, 0)};
    setting.title = text({spec.value("title")}, 0, setting.id);
    setting.description = text({spec.value("description")}, 0);
    setting.kind = kinds.value(type);
    setting.minimum = spec.contains("minimum") ? real(spec["minimum"]) : -1e9;
    setting.maximum = spec.contains("maximum") ? real(spec["maximum"]) : 1e9;
    if (setting.kind == Kind::Real)
        setting.decimals = 2;
    if (setting.kind == Kind::Text && spec.contains("enum")) {
        setting.kind = Kind::Choice;
        for (const auto &choice : spec["enum"].toList())
            setting.choices.append({text({choice}, 0), text({choice}, 0)});
    }
    setting.defaultValue = jsonFor(setting, spec.value("default"));
    return setting;
}
} // namespace

void ScriptHost::Private::installSettingsApi() {
    handlers["settings.get"] = [this](const Args &a, const Context &) {
        const auto values = manager->settingValues();
        const auto id = text(a, 0);
        if (id.isNull())
            return result(values.toVariantMap());
        if (!values.contains(id))
            refuse(QCoreApplication::translate("WindowSystem", "Unknown setting"));
        return result(values.value(id).toVariant());
    };
    handlers["settings.update"] = [this](const Args &a, const Context &) {
        QJsonObject values;
        const auto given = object(a, 0);
        for (auto it = given.cbegin(); it != given.cend(); ++it) {
            const auto *setting = manager->settings().find(it.key());
            values.insert(it.key(), setting ? jsonFor(*setting, *it) : QJsonValue::fromVariant(*it));
        }
        QString error;
        if (!manager->changeSettings(values, &error))
            refuse(error);
        return result(true);
    };
    handlers["settings.register"] = [this](const Args &a, const Context &) {
        const auto setting = readDefinition(object(a, 0));
        auto &registry = manager->settings();
        const auto prefix = setting.id.section(QLatin1Char('.'), 0, 0);
        const bool taken = std::ranges::any_of(registry.definitions(), [&](const auto &other) {
            return other.id == setting.id || (other.id.startsWith(prefix + QLatin1Char('.')) && !ownedSettings.contains(other.id));
        });
        if (taken || !setting.id.contains(QLatin1Char('.')) || (prefix != QLatin1String("user") && prefix != nameOfScript(text(a, 1))))
            refuse(QCoreApplication::translate("WindowSystem", "Invalid or duplicate setting ID"));
        if (!SettingsRegistry::valid(setting, setting.defaultValue))
            refuse(QCoreApplication::translate("WindowSystem", "Invalid setting value"));
        registry.add(setting);
        ownedSettings.insert(setting.id);
        return result(true);
    };
}
} // namespace window_system_lua
