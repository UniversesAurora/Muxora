#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>
#include <functional>

namespace muxora {

// What an AI program wants done.
struct McpCall {
    QString tool;
    QJsonObject arguments;
    QString client; // What the AI program calls itself.
};

// The server's side of the Model Context Protocol, for the tools of
// mcpTools(). Programs of 2026-07-28 and later say their version with every
// request; older ones agree on one with "initialize" first.
class McpServer {
public:
    // Result of tools/call: content and isError.
    using Finish = std::function<void(const QJsonObject& result)>;
    struct Host {
        std::function<void(const QJsonObject& message)> send;
        // May finish at once or later, but only once. Returns what cancels it.
        std::function<std::function<void()>(const McpCall& call, Finish finish)> call;
    };

    McpServer(QString version, Host host);

    void take(const QByteArray& line); // One message.

private:
    struct Running {
        quint64 number = 0; // A program may use the id of a call again after that.
        QJsonValue request;
        std::function<void()> cancel;
    };

    void answer(const QJsonValue& request, const QJsonObject& result);
    void refuse(const QJsonValue& request, int code, const QString& message, const QJsonObject& data = {});
    void initialize(const QJsonValue& request, const QJsonObject& parameters);
    void call(const QJsonValue& request, const QJsonObject& parameters, const QString& client);
    void cancel(const QJsonValue& request);

    QString version_;
    Host host_;
    bool agreed_ = false; // On an older version, with "initialize".
    QString client_;      // Also from there.
    QList<Running> running_;
    quint64 lastCall_ = 0;
};

} // namespace muxora
