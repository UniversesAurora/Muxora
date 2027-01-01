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
    const QJsonValue schema = tool["inputSchema"_L1];
    const QJsonObject known = schema["properties"_L1].toObject();
    for (const QJsonValue& name : schema["required"_L1].toArray()) {
        if (!arguments.contains(name.toString()))
            return u"The argument \"%1\" is missing."_s.arg(name.toString());
    }
    for (auto argument = arguments.begin(); argument != arguments.end(); ++argument) {
        const QJsonValue wanted = known[argument.key()];
        if (wanted.isUndefined())
            return u"There is no argument \"%1\". Known: %2."_s.arg(argument.key(), known.keys().join(", "_L1));
        if (!hasType(argument.value(), wanted["type"_L1].toString()))
            return u"The argument \"%1\" has to be of type %2."_s.arg(argument.key(), wanted["type"_L1].toString());
        if (const QJsonArray values = wanted["enum"_L1].toArray(); !values.isEmpty() && !values.contains(argument.value())) {
            QStringList names;
            for (const QJsonValue& value : values)
                names << value.toString();
            return u"The argument \"%1\" has to be one of: %2."_s.arg(argument.key(), names.join(", "_L1));
        }
    }
    return {};
}

} // namespace muxora
