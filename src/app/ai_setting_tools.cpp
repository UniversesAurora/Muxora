#include "ai_setting_tools.hpp"

#include "ai_search.hpp"

#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QMap>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

constexpr qsizetype mostSettings = 40;

QString typeOf(const SettingDefinition& setting)
{
    using Kind = SettingDefinition::Kind;
    switch (setting.kind) {
    case Kind::Toggle: return u"true or false"_s;
    case Kind::Choice: return setting.otherText ? u"one of choices or another text"_s : u"one of choices"_s;
    case Kind::Integer: return u"integer"_s;
    case Kind::Real: return u"number"_s;
    case Kind::Text: return u"text"_s;
    case Kind::StringList: return u"list of texts"_s;
    case Kind::Json: return setting.defaultValue.isArray() ? u"JSON list"_s : u"JSON object"_s;
    case Kind::Color: return u"one of choices or \"#rrggbb\""_s;
    }
    Q_UNREACHABLE_RETURN({});
}

QJsonObject describe(const SettingDefinition& setting, const QJsonValue& value)
{
    QJsonObject shown{{u"id"_s, setting.id}, {u"title"_s, setting.title}, {u"value"_s, value}, {u"type"_s, typeOf(setting)}};
    if (value != setting.defaultValue)
        shown.insert("default"_L1, setting.defaultValue);
    if (!setting.description.isEmpty())
        shown.insert("description"_L1, setting.description);
    if (setting.kind == SettingDefinition::Kind::Integer || setting.kind == SettingDefinition::Kind::Real) {
        shown.insert("minimum"_L1, setting.minimum);
        shown.insert("maximum"_L1, setting.maximum);
        if (!setting.suffix.isEmpty())
            shown.insert("unit"_L1, setting.suffix.trimmed());
    }
    QJsonArray choices;
    for (const auto& choice : setting.choices)
        choices.append(QJsonObject{{u"value"_s, choice.value}, {u"title"_s, choice.label}});
    if (!choices.isEmpty())
        shown.insert("choices"_L1, choices);
    return shown;
}

QJsonObject readSettings(const AiCall& call, WindowManager& windows)
{
    const QJsonObject values = windows.settingValues();
    const QStringList words = searchWords(call.arguments["query"_L1].toString());
    if (words.isEmpty()) {
        QMap<QString, int> counts;
        for (const QString& id : values.keys())
            ++counts[id.section(u'.', 0, 0)];
        QJsonObject groups;
        for (const auto& [group, count] : counts.asKeyValueRange())
            groups.insert(group, count);
        return {{u"groups"_s, groups}};
    }
    const SettingsRegistry& settings = windows.settings();
    const auto found = bestMatches(QList<QString>(values.keys()), words, [&](const QString& id) {
        const SettingDefinition* setting = settings.find(id);
        return setting ? id + u' ' + setting->title : id;
    });
    QJsonArray shown;
    for (const QString& id : found.items.first(std::min(found.items.size(), mostSettings))) {
        const SettingDefinition* setting = settings.find(id);
        shown.append(setting ? describe(*setting, values[id]) : QJsonObject{{u"id"_s, id}, {u"value"_s, values[id]}});
    }
    QJsonObject result{{u"settings"_s, shown}};
    if (!found.all)
        result.insert("note"_L1, notAllWords);
    if (found.items.size() > mostSettings)
        result.insert("more"_L1, u"%1 others match. Use more words."_s.arg(found.items.size() - mostSettings));
    return result;
}

QJsonObject writeSettings(const AiCall& call, WindowManager& windows)
{
    const QJsonObject changes = call.arguments["values"_L1].toObject();
    if (QString error; !windows.changeSettings(changes, &error))
        throw AiError{u"Nothing was changed. %1"_s.arg(error)};
    const QJsonObject values = windows.settingValues();
    QJsonObject now;
    for (const QString& id : changes.keys())
        now.insert(id, values[id]);
    return {{u"values"_s, now}};
}

QString forUser(const SettingDefinition& setting, const QJsonValue& value)
{
    if (value.isNull())
        return QCoreApplication::translate("Muxora", "Default");
    if (value.isBool())
        return value.toBool() ? QCoreApplication::translate("Muxora", "On") : QCoreApplication::translate("Muxora", "Off");
    const auto choice = std::ranges::find(setting.choices, value, &SettingDefinition::Choice::value);
    return choice != setting.choices.end() ? choice->label : aiArgumentText(value);
}

// The names and values as the settings page has them. The id too, as several
// can have the same name.
void describeChanges(QJsonObject& arguments, const SettingsRegistry& settings)
{
    const QJsonObject changes = arguments.take("values"_L1).toObject();
    for (const QString& id : changes.keys()) {
        if (const SettingDefinition* setting = settings.find(id))
            arguments.insert(u"%1 (%2)"_s.arg(setting->title, id), forUser(*setting, changes[id]));
        else
            arguments.insert(id, changes[id]);
    }
}

} // namespace

void addSettingTools(AiAccess& access, WindowManager& windows)
{
    access.addTool(u"setting_read"_s, [&windows](const AiCall& call, AiAnswer& answer) { answer.give(readSettings(call, windows)); });
    access.addTool(u"setting_write"_s, AiPermission::ChangeSettings, QCoreApplication::translate("Muxora", "change settings"),
                   [&windows](const AiCall& call, AiAnswer& answer) { answer.give(writeSettings(call, windows)); },
                   [&windows](QJsonObject& arguments) { describeChanges(arguments, windows.settings()); });
}

} // namespace muxora
