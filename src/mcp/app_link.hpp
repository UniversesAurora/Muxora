#pragma once

#include "mcp/mcp_server.hpp"

#include <QHash>
#include <QLocalSocket>
#include <QObject>

namespace muxora {

// The pipe of a running application that lets AI programs in. Each side sends
// JSON objects, one to a line:
//   {"id", "tool", "arguments", "client", "terminal"}  A call. "terminal" is
//       the pane whose program started the AI program, if there is one.
//   {"cancel"}  The id of a call that nobody waits for any more.
//   {"id", "content", "isError"}  The result of a call.
[[nodiscard]] QString aiPipeName(qint64 process);
// Set for the programs in a terminal: its pane.
inline constexpr auto terminalVariable = "MUXORA_TERMINAL";

// Passes calls on to the application that works with a state directory.
class AppLink final : public QObject {
    Q_OBJECT

public:
    // `explicitStateDirectory` is for starting the application; empty when it
    // finds the directory by itself.
    AppLink(QString stateDirectory, QString explicitStateDirectory, QObject* parent = nullptr);
    ~AppLink() override;

    std::function<void()> call(const McpCall& call, const McpServer::Finish& finish);

private:
    enum class State { Connected, Refuses, NotRunning };

    [[nodiscard]] State reach();
    void start(const McpServer::Finish& finish);
    void receive();

    QString stateDirectory_;
    QString explicitStateDirectory_;
    QLocalSocket socket_;
    qint64 lastId_ = 0;
    QHash<qint64, McpServer::Finish> waiting_;
};

} // namespace muxora
