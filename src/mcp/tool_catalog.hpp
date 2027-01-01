#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

namespace muxora {

// The tools as tools/list gives them, always in the same order. The one place
// for their names, what they take and whether they only read.
[[nodiscard]] const QJsonArray& mcpTools();
[[nodiscard]] QJsonObject mcpTool(const QString& name); // Empty when there is none.
[[nodiscard]] bool onlyReads(const QJsonObject& tool);
// What is wrong with them for the AI to correct, or empty.
[[nodiscard]] QString wrongArguments(const QJsonObject& tool, const QJsonObject& arguments);

} // namespace muxora
