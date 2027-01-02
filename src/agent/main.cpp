#include "agent.hpp"
#include "approval_dialog.hpp"
#include "key_approvals.hpp"

#include "common/json_file.hpp"
#include "common/session_lock.hpp"
#include "common/system_notifications.hpp"
#include "common/user_directory.hpp"
#include "common/watched_files.hpp"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QTranslator>
#include <QtEndian>
#include <deque>
#include <windows.h>

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

constexpr int maximumRequest = 256 * 1024; // As in OpenSSH.

// Nothing when it cannot be read; the application tells of that.
std::optional<QJsonObject> readSettings(const QString& path)
{
    JsonFile file;
    QString error;
    return file.read(path, &error) ? std::optional(file.value.toObject()) : std::nullopt;
}

bool isEnabled(const QJsonObject& settings)
{
    return settings["ssh.agent.enabled"_L1].toBool();
}

void installLanguage(QCoreApplication& app, const QString& language)
{
    auto* translator = new QTranslator(&app);
    const bool system = language.isEmpty() || language == "system"_L1;
    if (translator->load(system ? QLocale() : QLocale(language), u"muxora"_s, u"_"_s, u":/muxora/i18n"_s))
        app.installTranslator(translator);
}

QString purposeText(AgentConnection::Purpose purpose)
{
    using enum AgentConnection::Purpose;
    return purpose == Login ? QCoreApplication::translate("Muxora", "To log in to a server.")
        : purpose == Git    ? QCoreApplication::translate("Muxora", "To sign a commit or a tag in Git.")
                            : QCoreApplication::translate("Muxora", "To sign a file or other data.");
}

// Signs what other programs ask for, once the user has agreed.
class Agent : public QObject {
public:
    explicit Agent(const QString& userDirectory) : vault_(userDirectory) {}

    void follow(const QJsonObject& settings)
    {
        if (!approvals_.follow(settings))
            return;
        dialog_.reset(); // It asks by the old rules.
        settle({});
    }
    void setKnowsLock(bool knows) { approvals_.setKnowsLock(knows); }
    void locked() { approvals_.locked(); }

    void serve(QLocalSocket* socket)
    {
        socket->setReadBufferSize(maximumRequest + 4);
        const auto connection = std::make_shared<AgentConnection>(vault_);
        connect(socket, &QLocalSocket::disconnected, this, [this, socket] {
            // Nobody waits for the answer any more.
            const bool asked = dialog_ && waiting_.front().socket == socket;
            std::erase_if(waiting_, [&](const Request& request) { return request.socket == socket; });
            if (asked) {
                dialog_.reset();
                askNext();
            }
            socket->deleteLater();
        });
        connect(socket, &QLocalSocket::readyRead, this, [this, socket, connection] { receive(socket, connection); });
        receive(socket, connection);
    }

private:
    struct Request {
        QLocalSocket* socket;
        std::shared_ptr<AgentConnection> connection;
        AgentConnection::Wish wish;
        AgentClient client;

        [[nodiscard]] KeyApprovals::Use use() const
        {
            return {wish.key.id, client.applicationPath, wish.server};
        }
    };

    void receive(QLocalSocket* socket, const std::shared_ptr<AgentConnection>& connection)
    {
        // Answers go out in the order of the requests.
        while (std::ranges::find(waiting_, socket, &Request::socket) == waiting_.end() && socket->bytesAvailable() >= 4) {
            const auto size = qFromBigEndian<quint32>(socket->peek(4).constData());
            if (size > maximumRequest) {
                socket->abort();
                return;
            }
            if (socket->bytesAvailable() < size + 4)
                return;
            socket->skip(4);
            auto result = connection->take(socket->read(size));
            if (const auto* reply = std::get_if<QByteArray>(&result)) {
                send(socket, *reply);
                continue;
            }
            const Request request{socket, connection, std::get<AgentConnection::Wish>(std::move(result)), agentClient(socket->socketDescriptor())};
            if (approvals_.allows(request.use(), QDateTime::currentDateTimeUtc())) {
                sign(request);
            } else {
                waiting_.push_back(request);
                askNext();
            }
        }
    }

    void askNext()
    {
        if (dialog_ || waiting_.empty())
            return;
        const Request& request = waiting_.front();
        const QString program = request.client.applicationName.isEmpty() ? QCoreApplication::translate("Muxora", "A program") : request.client.applicationName;
        const QString name = request.wish.key.name;
        QStringList text{purposeText(request.wish.purpose)};
        if (!request.wish.server.isEmpty())
            text.prepend(QCoreApplication::translate("Muxora", "The server that %1 is connected to asks for it, as ForwardAgent is on for this server.").arg(request.client.name));
        if (!request.client.applicationPath.isEmpty())
            text << request.client.applicationPath;
        text << approvals_.meaning(request.use());
        text.removeAll(QString());
        dialog_ = std::make_unique<ApprovalDialog>(
            request.wish.server.isEmpty() ? QCoreApplication::translate("Muxora", "Allow %1 to use the key “%2”?").arg(program, name)
                                          : QCoreApplication::translate("Muxora", "Allow a server to use the key “%1”?").arg(name),
            text.join(u"\n\n"_s), approvals_.offer(request.use()), [this](bool allowed, bool allPrograms) { answered(allowed, allPrograms); });
    }

    void answered(bool allowed, bool allPrograms)
    {
        dialog_.reset();
        const Request request = waiting_.front();
        waiting_.pop_front();
        if (allowed) {
            approvals_.allow(request.use(), QDateTime::currentDateTimeUtc(), allPrograms);
            sign(request);
        } else {
            send(request.socket, AgentConnection::failure());
        }
        settle({request});
    }

    // Goes on with those that are answered, and all that are allowed now.
    void settle(std::vector<Request> settled)
    {
        const auto now = QDateTime::currentDateTimeUtc();
        const auto allowed = std::ranges::stable_partition(waiting_, [&](const Request& request) { return !approvals_.allows(request.use(), now); });
        for (const Request& request : allowed) {
            sign(request);
            settled.push_back(request);
        }
        waiting_.erase(allowed.begin(), allowed.end());
        for (const Request& request : settled)
            receive(request.socket, request.connection);
        askNext();
    }

    void sign(const Request& request)
    {
        const QByteArray reply = request.connection->sign(request.wish);
        send(request.socket, reply);
        if (reply == AgentConnection::failure())
            return;
        const KeyVault::Entry& key = request.wish.key;
        if (const QString error = vault_.recordUse(key.id, {request.client.name, QDateTime::currentDateTimeUtc()}); !error.isEmpty())
            qWarning().noquote() << error;
        if (approvals_.asks())
            return;
        // Who is not asked should at least know what others do with a key.
        const QString program = request.client.name.isEmpty() ? QCoreApplication::translate("Muxora", "A program") : request.client.name;
        QString title = QCoreApplication::translate("Muxora", "%1 used the key “%2”").arg(program, key.name);
        QString text = purposeText(request.wish.purpose);
        if (!request.wish.server.isEmpty()) {
            title = QCoreApplication::translate("Muxora", "A server used the key “%1”").arg(key.name);
            text.prepend(QCoreApplication::translate("Muxora", "%1 lets it do so, as ForwardAgent is on for this server.").arg(program) + u'\n');
        }
        // One at a time for each key: some programs log in again and again.
        showSystemNotification({.title = title, .text = text, .window = {}, .pane = key.id}, [] {});
    }

    static void send(QLocalSocket* socket, const QByteArray& reply)
    {
        const quint32 length = qToBigEndian(quint32(reply.size()));
        socket->write(reinterpret_cast<const char*>(&length), 4);
        socket->write(reply);
    }

    KeyVault vault_;
    KeyApprovals approvals_;
    std::deque<Request> waiting_; // For the user; the first is what the dialog asks.
    std::unique_ptr<ApprovalDialog> dialog_;
};

} // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(u"Muxora"_s);
    app.setOrganizationName(u"Muxora"_s);
    QCommandLineParser parser;
    parser.addOptions({QCommandLineOption(u"ensure-running"_s), QCommandLineOption(u"quit"_s),
                       {u"pipe-name"_s, {}, u"name"_s}, {u"user-directory"_s, {}, u"path"_s}});
    if (!parser.parse(app.arguments()) || !parser.positionalArguments().isEmpty())
        return 1;
    const QString userDirectory = parser.isSet(u"user-directory"_s) ? parser.value(u"user-directory"_s)
                                                                    : resolveUserDirectory({}, app.applicationDirPath());
    const QString name = parser.isSet(u"pipe-name"_s) ? parser.value(u"pipe-name"_s) : agentPipeName(userDirectory);
    const QString control = name + u"-quit"_s;
    if (parser.isSet(u"quit"_s)) {
        QLocalSocket socket;
        socket.connectToServer(control);
        return socket.waitForConnected() || socket.error() == QLocalSocket::ServerNotFoundError ? 0 : 1;
    }

    // Before the first look, so that no change is missed.
    const QString settingsFile = userDirectory + u"/settings.json"_s;
    WatchedFiles watched;
    watched.watch({settingsFile});
    const QJsonObject settings = readSettings(settingsFile).value_or(QJsonObject());
    if (!isEnabled(settings))
        return 1; // An old configuration of ssh may still start it.

    const auto prefix = u"Global\\"_s + name;
    const HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, (prefix + u"-ready"_s).toStdWString().c_str());
    if (!ready)
        return 1;
    if (parser.isSet(u"ensure-running"_s)) {
        if (WaitForSingleObject(ready, 0) == WAIT_OBJECT_0)
            return 0;
        auto arguments = app.arguments().mid(1);
        arguments.removeAll(u"--ensure-running"_s);
        QProcess child;
        child.setProgram(app.applicationFilePath());
        child.setArguments(arguments);
        // Keeping ssh's output handles open makes callers wait for the agent to exit.
        child.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
            args->inheritHandles = false;
            args->startupInfo->dwFlags &= ~STARTF_USESTDHANDLES;
        });
        return child.startDetached() && WaitForSingleObject(ready, 10000) == WAIT_OBJECT_0 ? 0 : 1;
    }

    // Windows allows several servers to listen on the same pipe. Whoever serves
    // has the mutex until it ends; one that is about to end is not ready.
    const HANDLE serving = CreateMutexW(nullptr, FALSE, prefix.toStdWString().c_str());
    const HANDLE either[] = {serving, ready};
    if (!serving || WaitForMultipleObjects(2, either, FALSE, INFINITE) == WAIT_OBJECT_0 + 1)
        return serving ? 0 : 1;

    installLanguage(app, settings["workbench.language"_L1].toString());
    Agent agent(userDirectory);
    agent.follow(settings);
    agent.setKnowsLock(callWhenLocked([&agent] { agent.locked(); }));
    QLocalServer server, quit;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    quit.setSocketOptions(QLocalServer::UserAccessOption);
    QObject::connect(&server, &QLocalServer::newConnection, &server, [&] { agent.serve(server.nextPendingConnection()); });
    const auto end = [ready] {
        ResetEvent(ready);
        QCoreApplication::quit();
    };
    QObject::connect(&quit, &QLocalServer::newConnection, &app, end);
    QObject::connect(&watched, &WatchedFiles::changed, &app, [&] {
        watched.watch({settingsFile});
        // Who starts one from here on waits for this look at the settings.
        ResetEvent(ready);
        const auto now = readSettings(settingsFile);
        if (now)
            agent.follow(*now);
        !now || isEnabled(*now) ? void(SetEvent(ready)) : end();
    });
    if (!server.listen(name) || !quit.listen(control) || !SetEvent(ready))
        return 1;
    return app.exec();
}
