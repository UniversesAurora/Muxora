#include "ai_access.hpp"

#include "mcp/app_link.hpp"
#include "mcp/tool_catalog.hpp"

#include <window_system/settings_registry.hpp>

#include <QBuffer>
#include <QCoreApplication>
#include <QImage>
#include <QJsonDocument>
#include <QLocalSocket>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

const auto accessSetting = u"ai.access"_s;
const auto off = u"off"_s;
const auto readOnly = u"read"_s;
const auto full = u"full"_s;

QJsonObject textContent(const QString& text)
{
    return {{u"type"_s, u"text"_s}, {u"text"_s, text}};
}

} // namespace

void AiAnswer::give(const QJsonObject& facts, const QString& text)
{
    QJsonArray content{textContent(QString::fromUtf8(QJsonDocument(facts).toJson(QJsonDocument::Compact)))};
    if (!text.isEmpty())
        content.append(textContent(text));
    finish(content, false);
}

void AiAnswer::give(const QString& text)
{
    finish({textContent(text)}, false);
}

void AiAnswer::give(const QImage& picture)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    picture.save(&buffer, "PNG");
    finish({QJsonObject{{u"type"_s, u"image"_s}, {u"mimeType"_s, u"image/png"_s}, {u"data"_s, QString::fromLatin1(bytes.toBase64())}}}, false);
}

void AiAnswer::fail(const QString& text)
{
    finish({textContent(text)}, true);
}

void AiAnswer::finish(const QJsonArray& content, bool isError)
{
    std::exchange(send_, [](const auto&, bool) { Q_ASSERT_X(false, "AiAnswer", "given twice"); })(content, isError);
    deleteLater();
}

void AiAccess::declareSettings(SettingsRegistry& settings)
{
    const auto category = u"ai"_s;
    settings.addCategory({.id = category, .title = QCoreApplication::translate("Muxora", "AI"), .symbol = u"sparkle"_s, .color = QColor(0xaf52de)});
    settings.add({.category = category,
                  .id = accessSetting,
                  .title = QCoreApplication::translate("Muxora", "AI programs may"),
                  .description = QCoreApplication::translate("Muxora", "For AI programs on this computer that are connected with muxora-mcp, such as Claude Code or Codex. What they read goes to the AI service they use. With full control they can run any command in your terminals, also on servers, without asking."),
                  .kind = SettingDefinition::Kind::Choice,
                  .defaultValue = off,
                  .choices = {{QCoreApplication::translate("Muxora", "Do nothing"), off, {}},
                              {QCoreApplication::translate("Muxora", "Only look"), readOnly, {}},
                              {QCoreApplication::translate("Muxora", "Control everything"), full, {}}},
                  .userOnly = true});
}

AiAccess::AiAccess(SettingsRegistry& settings, QObject* parent) : QObject(parent), settings_(settings)
{
    server_.setSocketOptions(QLocalServer::UserAccessOption);
    connect(&server_, &QLocalServer::newConnection, this, &AiAccess::accept);
    connect(&settings_, &SettingsRegistry::changed, this, [this](const QStringList& ids) {
        if (ids.contains(accessSetting))
            apply();
    });
    apply();
}

void AiAccess::addTool(const QString& name, AiTool tool)
{
    Q_ASSERT(!mcpTool(name).isEmpty() && !tools_.contains(name));
    tools_.insert(name, std::move(tool));
}

void AiAccess::apply()
{
    if (settings_.value(accessSetting) == off) {
        server_.close();
        qDeleteAll(server_.findChildren<QLocalSocket*>());
    } else if (!server_.isListening()) {
        server_.listen(aiPipeName(QCoreApplication::applicationPid()));
    }
}

void AiAccess::accept()
{
    while (QLocalSocket* socket = server_.nextPendingConnection()) {
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QLocalSocket::readyRead, this, [this, socket] { receive(socket); });
        receive(socket);
    }
}

void AiAccess::receive(QLocalSocket* socket)
{
    while (socket->canReadLine()) {
        const QJsonObject message = QJsonDocument::fromJson(socket->readLine()).object();
        if (message.contains("cancel"_L1))
            delete socket->findChild<AiAnswer*>(QString::number(message["cancel"_L1].toInteger()), Qt::FindDirectChildrenOnly);
        else
            call(socket, message);
    }
}

void AiAccess::call(QLocalSocket* socket, const QJsonObject& message)
{
    const qint64 id = message["id"_L1].toInteger();
    auto* answer = new AiAnswer([socket, id](const QJsonArray& content, bool isError) {
        const QJsonObject result{{u"id"_s, id}, {u"content"_s, content}, {u"isError"_s, isError}};
        socket->write(QJsonDocument(result).toJson(QJsonDocument::Compact) + '\n');
    }, socket);
    answer->setObjectName(QString::number(id));

    const QString name = message["tool"_L1].toString();
    const QJsonObject tool = mcpTool(name);
    const auto run = tools_.constFind(name);
    if (run == tools_.cend())
        return answer->fail(u"This version of Muxora has no tool \"%1\"."_s.arg(name));
    if (settings_.value(accessSetting) == readOnly && !onlyReads(tool))
        return answer->fail(u"The user lets AI programs only look. They can change that in the settings of Muxora, on the page \"AI\"."_s);
    const AiCall call{message["arguments"_L1].toObject(), message["client"_L1].toString(), PaneId(message["terminal"_L1].toString())};
    if (const QString wrong = wrongArguments(tool, call.arguments); !wrong.isEmpty())
        return answer->fail(wrong);
    try {
        (*run)(call, *answer);
    } catch (const AiError& error) {
        answer->fail(error.text);
    }
}

} // namespace muxora
