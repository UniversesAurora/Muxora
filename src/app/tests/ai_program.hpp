#pragma once

#include <window_system/layout_model.hpp>

#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTest>

using namespace Qt::StringLiterals;

// As an AI program has it: muxora-mcp on a pipe.
class AiProgram {
public:
    explicit AiProgram(const QString& stateDirectory, window_system::PaneId terminal = {})
    {
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(u"MUXORA_TERMINAL"_s, terminal.isNull() ? QString() : terminal.toString(QUuid::WithoutBraces));
        process_.setProcessEnvironment(environment);
        process_.start(QStringLiteral(MUXORA_MCP_PATH), {u"--state-dir"_s, stateDirectory});
        send({{u"id"_s, 0}, {u"method"_s, u"initialize"_s},
              {u"params"_s, QJsonObject{{u"protocolVersion"_s, u"2025-11-25"_s},
                                        {u"capabilities"_s, QJsonObject()},
                                        {u"clientInfo"_s, QJsonObject{{u"name"_s, u"test"_s}, {u"version"_s, u"1.0"_s}}}}}});
        send({{u"method"_s, u"notifications/initialized"_s}});
    }
    ~AiProgram()
    {
        process_.closeWriteChannel(); // It ends by that.
        [this] { QTRY_COMPARE(process_.state(), QProcess::NotRunning); }();
    }

    // What a tool has answered: facts or an error, and text as it is.
    struct Reply {
        QStringList texts;
        bool ok = false;
        QImage picture = {};

        [[nodiscard]] QJsonObject facts() const { return QJsonDocument::fromJson(texts.value(0).toUtf8()).object(); }
        [[nodiscard]] QString text() const { return texts.value(1); }
    };
    int start(const QString& tool, const QJsonObject& arguments = {})
    {
        const int id = ++lastId_;
        send({{u"id"_s, id}, {u"method"_s, u"tools/call"_s}, {u"params"_s, QJsonObject{{u"name"_s, tool}, {u"arguments"_s, arguments}}}});
        return id;
    }
    [[nodiscard]] bool hasReply(int id)
    {
        receive();
        return results_.contains(id);
    }
    Reply reply(int id)
    {
        // The application is this process, so events have to go on.
        [&] { QTRY_VERIFY_WITH_TIMEOUT(hasReply(id), 10000); }();
        const QJsonObject result = results_.take(id);
        Reply reply{.ok = !result.isEmpty() && !result["isError"_L1].toBool()};
        for (const QJsonValue& content : result["content"_L1].toArray()) {
            if (content["type"_L1] == "image"_L1)
                reply.picture.loadFromData(QByteArray::fromBase64(content["data"_L1].toString().toLatin1()));
            else
                reply.texts << content["text"_L1].toString();
        }
        return reply;
    }
    Reply ask(const QString& tool, const QJsonObject& arguments = {}) { return reply(start(tool, arguments)); }
    std::pair<QString, bool> call(const QString& tool, const QJsonObject& arguments = {})
    {
        const Reply reply = ask(tool, arguments);
        return {reply.texts.value(0), reply.ok};
    }
    QJsonObject read(const QString& tool, const QJsonObject& arguments = {})
    {
        const auto [text, ok] = call(tool, arguments);
        if (!ok)
            qWarning().noquote() << tool << "failed:" << text;
        return ok ? QJsonDocument::fromJson(text.toUtf8()).object() : QJsonObject();
    }

private:
    void send(QJsonObject message)
    {
        message.insert("jsonrpc"_L1, u"2.0"_s);
        process_.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
    }
    void receive()
    {
        while (process_.canReadLine()) {
            const QJsonObject message = QJsonDocument::fromJson(process_.readLine()).object();
            results_.insert(message["id"_L1].toInt(), message["result"_L1].toObject());
        }
    }

    QProcess process_;
    QHash<int, QJsonObject> results_;
    int lastId_ = 0;
};
