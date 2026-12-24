#include "agent.hpp"

#include "common/json_file.hpp"
#include "common/system_notifications.hpp"
#include "common/user_directory.hpp"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QTranslator>
#include <QtEndian>
#include <windows.h>

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

constexpr int maximumRequest = 256 * 1024; // As in OpenSSH.

// The user should know when another program logs in somewhere.
void tell(KeyVault& vault, const KeyVault::Entry& key, QString program)
{
    if (const QString error = vault.recordUse(key.id, {program, QDateTime::currentDateTimeUtc()}); !error.isEmpty())
        qWarning().noquote() << error;
    if (program.isEmpty())
        program = QCoreApplication::translate("Muxora", "A program");
    // One at a time for each key: some programs log in again and again.
    showSystemNotification({.title = QCoreApplication::translate("Muxora", "%1 used the key “%2”").arg(program, key.name),
                            .text = QCoreApplication::translate("Muxora", "Muxora signed a login with it."), .window = {}, .pane = key.id}, [] {});
}

void installLanguage(QCoreApplication& app, const QString& userDirectory)
{
    JsonFile settings;
    QString error; // The application tells of it.
    const QString language = settings.read(userDirectory + u"/settings.json"_s, &error)
        ? settings.value.toObject()["workbench.language"_L1].toString() : QString();
    auto* translator = new QTranslator(&app);
    const bool system = language.isEmpty() || language == "system"_L1;
    if (translator->load(system ? QLocale() : QLocale(language), u"muxora"_s, u"_"_s, u":/muxora/i18n"_s))
        app.installTranslator(translator);
}

void serve(QLocalSocket* socket, KeyVault& vault)
{
    socket->setReadBufferSize(maximumRequest + 4);
    QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
    const auto receive = [socket, &vault] {
        while (socket->bytesAvailable() >= 4) {
            const auto size = qFromBigEndian<quint32>(socket->peek(4).constData());
            if (size > maximumRequest) {
                socket->abort();
                return;
            }
            if (socket->bytesAvailable() < size + 4)
                return;
            socket->skip(4);
            std::optional<KeyVault::Entry> key;
            const QByteArray reply = agentReply(vault, socket->read(size), &key);
            const QString program = key ? agentClient(socket->socketDescriptor()) : QString(); // While it waits.
            const quint32 length = qToBigEndian(quint32(reply.size()));
            socket->write(reinterpret_cast<const char*>(&length), 4);
            socket->write(reply);
            if (key)
                tell(vault, *key, program);
        }
    };
    QObject::connect(socket, &QLocalSocket::readyRead, socket, receive);
    receive();
}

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
    const QString name = parser.isSet(u"pipe-name"_s) ? parser.value(u"pipe-name"_s) : agentPipeName();
    const QString control = name + u"-quit"_s;
    if (parser.isSet(u"quit"_s)) {
        QLocalSocket socket;
        socket.connectToServer(control);
        return socket.waitForConnected() || socket.error() == QLocalSocket::ServerNotFoundError ? 0 : 1;
    }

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

    // Windows allows several servers to listen on the same pipe.
    if (!CreateMutexW(nullptr, FALSE, prefix.toStdWString().c_str()))
        return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS)
        return 0;

    const QString userDirectory = parser.isSet(u"user-directory"_s) ? parser.value(u"user-directory"_s)
                                                                    : resolveUserDirectory({}, app.applicationDirPath());
    installLanguage(app, userDirectory);
    KeyVault vault(userDirectory);
    QLocalServer server, quit;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    quit.setSocketOptions(QLocalServer::UserAccessOption);
    QObject::connect(&server, &QLocalServer::newConnection, &server, [&] { serve(server.nextPendingConnection(), vault); });
    QObject::connect(&quit, &QLocalServer::newConnection, &app, &QCoreApplication::quit);
    if (!server.listen(name) || !quit.listen(control) || !SetEvent(ready))
        return 1;
    return app.exec();
}
