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

// The pipe of a running application that lets AI programs in. Each side sends
// JSON objects, one to a line:
//   {"id", "tool", "arguments", "client", "terminal"}  A call. "terminal" is
//       the pane whose program started the AI program, if there is one.
//   {"cancel"}  The id of a call that nobody waits for any more.
//   {"id", "content", "isError"}  The result of a call.
[[nodiscard]] QString aiPipeName(qint64 process);

} // namespace muxora
