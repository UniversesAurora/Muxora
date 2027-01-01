#include "ai_access.hpp"

#include "ai_targets.hpp"

#include "mcp/app_link.hpp"
#include "mcp/tool_catalog.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/settings_registry.hpp>
#include <window_system/window_manager.hpp>

#include <QBuffer>
#include <QCoreApplication>
#include <QImage>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QQuickWindow>
#include <QTimer>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

const auto accessSetting = u"ai.access"_s;
const auto off = u"off"_s;
const auto readOnly = u"read"_s;
const auto askFirst = u"ask"_s;
const auto full = u"full"_s;
const auto pausedStatus = u"ai.paused"_s;
const auto offText = u"The user no longer lets AI programs in."_s;
const auto pausedText = u"The user has paused AI programs. Ask them before you go on."_s;
constexpr auto allowedProperty = "allowed"; // Of a connection: what the user is not asked about again.

QJsonObject textContent(const QString& text)
{
    return {{u"type"_s, u"text"_s}, {u"text"_s, text}};
}

// For the user to read.
QString asText(const QJsonValue& value)
{
    if (value.isString())
        return value.toString();
    if (value.isObject())
        return QString::fromUtf8(QJsonDocument(value.toObject()).toJson()).trimmed();
    return value.isArray() ? QString::fromUtf8(QJsonDocument(value.toArray()).toJson()).trimmed() : value.toVariant().toString();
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
    setParent(nullptr); // Of those that wait.
    deleteLater();
}

void AiAccess::declareSettings(SettingsRegistry& settings)
{
    const auto category = u"ai"_s;
    settings.addCategory({.id = category, .title = QCoreApplication::translate("Muxora", "AI"), .symbol = u"sparkle"_s, .color = QColor(0xaf52de)});
    settings.add({.category = category,
                  .id = accessSetting,
                  .title = QCoreApplication::translate("Muxora", "AI programs may"),
                  .description = QCoreApplication::translate("Muxora", "For AI programs on this computer that are connected with muxora-mcp, such as Claude Code or Codex. What they read goes to the AI service they use. With full control they can do all that you can, without asking: run commands in your terminals, also on servers, answer every window, type passwords and change any setting."),
                  .kind = SettingDefinition::Kind::Choice,
                  .defaultValue = off,
                  .choices = {{QCoreApplication::translate("Muxora", "Do nothing"), off, {}},
                              {QCoreApplication::translate("Muxora", "Only look"), readOnly, {}},
                              {QCoreApplication::translate("Muxora", "Control, asking first"), askFirst, {}},
                              {QCoreApplication::translate("Muxora", "Control everything"), full, {}}}});
}

AiAccess::AiAccess(WindowManager& windows, const QuickWorkspace& workspace, QObject* parent)
    : QObject(parent), windows_(windows), workspace_(workspace), settings_(windows.settings())
{
    const QPointer<AiAccess> self(this);
    windows_.registerStatusItem({pausedStatus, {}, QCoreApplication::translate("Muxora", "Click to let AI programs go on"), u"ai.pause"_s});
    windows_.commands().add({.id = u"ai.pause"_s,
                             .title = QCoreApplication::translate("Muxora", "Pause AI programs, or let them go on"),
                             .category = u"tools"_s,
                             .enabled = [self](const CommandContext&) { return self && self->server_.isListening(); },
                             .execute = [self](const CommandContext&) {
                                 if (!self)
                                     return false;
                                 self->pause(!self->paused_);
                                 return true;
                             }});
    server_.setSocketOptions(QLocalServer::UserAccessOption);
    connect(&server_, &QLocalServer::newConnection, this, &AiAccess::accept);
    connect(&settings_, &SettingsRegistry::changed, this, [this](const QStringList& ids) {
        if (!ids.contains(accessSetting))
            return;
        if (settings_.value(accessSetting) == off) // An AI program can do that, and its call has to end first.
            QMetaObject::invokeMethod(this, &AiAccess::apply, Qt::QueuedConnection);
        else
            apply();
    });
    apply();
}

void AiAccess::addTool(const QString& name, const QString& action, AiTool tool, std::function<void(QJsonObject&)> describe)
{
    Q_ASSERT(!mcpTool(name).isEmpty() && !tools_.contains(name) && onlyReads(mcpTool(name)) == action.isEmpty());
    tools_.insert(name, {action, std::move(tool), std::move(describe)});
}

void AiAccess::apply()
{
    if (settings_.value(accessSetting) == off) {
        server_.close();
        for (QLocalSocket* socket : server_.findChildren<QLocalSocket*>()) {
            disconnect(socket, &QLocalSocket::readyRead, this, nullptr);
            qDeleteAll(socket->findChildren<AiAnswer*>());
            socket->disconnectFromServer(); // Once what was answered is written.
        }
        pause(false);
    } else if (!server_.isListening()) {
        server_.listen(aiPipeName(QCoreApplication::applicationPid()));
    }
}

void AiAccess::pause(bool paused)
{
    paused_ = paused;
    windows_.setStatusItemText(pausedStatus, paused ? QCoreApplication::translate("Muxora", "AI paused") : QString());
    if (!paused)
        return;
    // An AI program can do that too, and its call has to end first.
    QMetaObject::invokeMethod(this, [this] {
        for (AiAnswer* answer : paused_ ? server_.findChildren<AiAnswer*>() : QList<AiAnswer*>()) {
            answer->fail(pausedText);
            delete answer; // So that what it waited for cannot give another.
        }
    }, Qt::QueuedConnection);
}

// Empty if it may. Calls may still come in after the setting has changed, and
// what the user was asked about may have to end.
QString AiAccess::whyNot(bool acts) const
{
    const QString access = settings_.value(accessSetting).toString();
    if (access == off)
        return offText;
    if (acts && paused_)
        return pausedText;
    if (acts && access == readOnly)
        return u"The user lets AI programs only look. They can change that in the settings of Muxora, on the page \"AI\"."_s;
    return {};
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
    const bool acts = !run->action.isEmpty();
    if (const QString reason = whyNot(acts); !reason.isEmpty())
        return answer->fail(reason);
    const AiCall call{message["arguments"_L1].toObject(), message["client"_L1].toString(), PaneId(message["terminal"_L1].toString()),
                      windows_.context().pane};
    if (const QString wrong = wrongArguments(tool, call.arguments); !wrong.isEmpty())
        return answer->fail(wrong);
    if (acts && settings_.value(accessSetting) == askFirst)
        this->run([this, socket, name](const AiCall& call, AiAnswer& answer) { ask(socket, name, call, answer); }, call, *answer);
    else
        this->run(run->run, call, *answer);
}

void AiAccess::run(const AiTool& tool, const AiCall& call, AiAnswer& answer)
{
    try {
        tool(call, answer);
    } catch (const AiError& error) {
        answer.fail(error.text);
    }
}

void AiAccess::ask(QLocalSocket* socket, const QString& name, const AiCall& call, AiAnswer& answer)
{
    const Tool& tool = tools_[name];
    const bool inTerminal = name.startsWith("terminal_"_L1);
    const bool somewhere = mcpTool(name)["inputSchema"_L1]["properties"_L1].toObject().contains("target"_L1);
    const CommandContext target = somewhere ? targetOf(call, windows_) : windows_.context();
    // Once the user trusts it with a terminal, that is for typing too.
    const QString asked = inTerminal ? target.pane.toString() : name;
    if (socket->property(allowedProperty).toStringList().contains(asked))
        return run(tool.run, call, answer);
    // What the user allows is for this one, whatever is in front by then.
    AiCall allowed = call;
    if (!call.arguments["target"_L1].toString().isEmpty() && !target.pane.isNull())
        allowed.arguments.insert("target"_L1, target.pane.toString(QUuid::WithoutBraces));

    QJsonObject arguments = call.arguments;
    if (tool.describe)
        tool.describe(arguments);
    QStringList given;
    for (const QString& argument : arguments.keys()) {
        if (argument != "target"_L1)
            given << argument + u": "_s + asText(arguments[argument]);
    }
    DialogRequest request;
    request.name = u"AiRequest"_s;
    request.title = QCoreApplication::translate("Muxora", "Let “%1” do this?").arg(call.client);
    request.fields = {{.id = u"action"_s, .label = QCoreApplication::translate("Muxora", "It wants to"), .kind = DialogField::Kind::Info, .value = tool.action}};
    if (somewhere)
        request.fields << DialogField{.id = u"target"_s, .label = QCoreApplication::translate("Muxora", "Where"), .kind = DialogField::Kind::Info, .value = windows_.paneOptions(target.pane).title};
    request.fields << DialogField{.id = u"arguments"_s, .label = QCoreApplication::translate("Muxora", "Details"), .kind = DialogField::Kind::Lines, .value = given.join(u'\n'), .readOnly = true};
    request.text = QCoreApplication::translate("Muxora", "What you always allow is allowed until it disconnects.");
    request.unexpected = true;
    request.acceptText = QCoreApplication::translate("Muxora", "Allow once");
    request.discardText = inTerminal ? QCoreApplication::translate("Muxora", "Always in this terminal") : QCoreApplication::translate("Muxora", "Always allow this");
    request.cancelText = QCoreApplication::translate("Muxora", "Don't allow");
    const auto undecided = std::make_shared<bool>(true);
    const auto allow = [this, undecided, answer = QPointer(&answer), run = tool.run, allowed] {
        if (!std::exchange(*undecided, false) || !answer)
            return;
        if (const QString reason = whyNot(true); !reason.isEmpty())
            return answer->fail(reason);
        this->run(run, allowed, *answer);
    };
    request.accepted = [allow](const QVariantMap&) { allow(); };
    request.discarded = [allow, asked, socket = QPointer(socket)] {
        if (socket)
            socket->setProperty(allowedProperty, socket->property(allowedProperty).toStringList() << asked);
        allow();
    };
    const auto refuse = [undecided, answer = QPointer(&answer)](const QString& why) {
        if (std::exchange(*undecided, false) && answer)
            answer->fail(why);
    };
    request.finished = [refuse] { refuse(u"The user does not allow this. Ask them what to do instead."_s); };
    const quint64 dialog = windows_.openDialog(target.window, std::move(request));
    if (dialog == 0)
        return refuse(u"The user cannot be asked now: no window of Muxora is open."_s);
    connect(&answer, &QObject::destroyed, this, [this, dialog] { windows_.closeDialog(dialog); });
    QTimer::singleShot(mostAiTime, &answer, [refuse] { refuse(u"The user was asked to allow this, but has not answered. Tell them, and try again when they are there."_s); });
    workspace_.window(target.window)->alert(0); // Nothing if it is the active one.
}

} // namespace muxora
