#include "mcp/tool_catalog.hpp"

#include <QFile>
#include <QJsonDocument>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

bool hasType(const QJsonValue& value, const QString& type)
{
    if (type == "integer"_L1)
        return value.isDouble() && value.toInteger() == value.toDouble();
    return type == (value.isString() ? "string"_L1 : value.isDouble() ? "number"_L1 : value.isBool() ? "boolean"_L1
                        : value.isArray() ? "array"_L1 : value.isObject() ? "object"_L1 : "null"_L1);
}

QString wrongValue(const QJsonValue& schema, const QJsonValue& value, const QString& name)
{
    if (const QString type = schema["type"_L1].toString(); !type.isEmpty() && !hasType(value, type))
        return u"The argument \"%1\" has to be of type %2."_s.arg(name, type);
    if (const QJsonArray values = schema["enum"_L1].toArray(); !values.isEmpty() && !values.contains(value)) {
        QStringList names;
        for (const QJsonValue& each : values)
            names << each.toString();
        return u"The argument \"%1\" has to be one of: %2."_s.arg(name, names.join(", "_L1));
    }
    const auto least = schema["minimum"_L1];
    const auto most = schema["maximum"_L1];
    if (!least.isUndefined() && value.toDouble() < least.toDouble())
        return u"The argument \"%1\" has to be at least %2."_s.arg(name).arg(least.toDouble());
    if (!most.isUndefined() && value.toDouble() > most.toDouble())
        return u"The argument \"%1\" has to be at most %2."_s.arg(name).arg(most.toDouble());
    if ((value.isString() && value.toString().size() < schema["minLength"_L1].toInteger())
        || (value.isArray() && value.toArray().size() < schema["minItems"_L1].toInteger()))
        return u"The argument \"%1\" cannot be empty."_s.arg(name);
    if (value.isArray() && schema["items"_L1].isObject()) {
        const QJsonArray items = value.toArray();
        const QJsonValue itemSchema = schema["items"_L1];
        for (qsizetype i = 0; i < items.size(); ++i) {
            if (const QString wrong = wrongValue(itemSchema, items[i], u"%1[%2]"_s.arg(name).arg(i)); !wrong.isEmpty())
                return wrong;
        }
    }
    if (value.isObject()) {
        const QJsonObject object = value.toObject();
        const QJsonObject known = schema["properties"_L1].toObject();
        for (const QJsonValue& required : schema["required"_L1].toArray()) {
            const QString field = required.toString();
            if (!object.contains(field))
                return name.isEmpty() ? u"The argument \"%1\" is missing."_s.arg(field)
                                      : u"\"%1.%2\" is missing."_s.arg(name, field);
        }
        const bool closed = !schema["additionalProperties"_L1].toBool(true);
        if (!known.isEmpty() || closed) {
            for (auto entry = object.begin(); entry != object.end(); ++entry) {
                const QJsonValue wanted = known[entry.key()];
                if (wanted.isUndefined()) {
                    if (closed) {
                        return name.isEmpty()
                                   ? u"There is no argument \"%1\". Known: %2."_s.arg(entry.key(), known.keys().join(", "_L1))
                                   : u"There is no \"%1\" in \"%2\". Known: %3."_s.arg(entry.key(), name, known.keys().join(", "_L1));
                    }
                    continue;
                }
                const QString child = name.isEmpty() ? entry.key() : u"%1.%2"_s.arg(name, entry.key());
                if (const QString wrong = wrongValue(wanted, entry.value(), child); !wrong.isEmpty())
                    return wrong;
            }
        }
    }
    return {};
}

} // namespace

const QJsonArray& mcpTools()
{
    static const QJsonArray tools = [] {
        QFile file(u":/muxora/mcp/tools.json"_s);
        [[maybe_unused]] const bool opened = file.open(QIODevice::ReadOnly);
        QJsonParseError error;
        const QJsonArray read = QJsonDocument::fromJson(file.readAll(), &error).array();
        Q_ASSERT_X(opened && !read.isEmpty(), "tools.json", qPrintable(error.errorString()));
        return read;
    }();
    return tools;
}

QJsonObject mcpTool(const QString& name)
{
    for (const QJsonValue& tool : mcpTools()) {
        if (tool["name"_L1].toString() == name)
            return tool.toObject();
    }
    return {};
}

bool onlyReads(const QJsonObject& tool)
{
    return tool["annotations"_L1]["readOnlyHint"_L1].toBool();
}

QString wrongArguments(const QJsonObject& tool, const QJsonObject& arguments)
{
    return wrongValue(tool["inputSchema"_L1], arguments, {});
}

QString aiPipeName(qint64 process)
{
    return u"muxora-ai-%1"_s.arg(process);
}

} // namespace muxora
