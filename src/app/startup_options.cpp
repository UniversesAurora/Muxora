// SPDX-License-Identifier: MIT
#include "startup_options.hpp"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

void describe(QCommandLineParser& parser)
{
    parser.setApplicationDescription(QCoreApplication::translate("Muxora", "Muxora window system preview"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOptions({
        {"ssh", QCoreApplication::translate("Muxora", "Open a terminal on a server: a session, a host of the OpenSSH configuration, or user@host:port. Can be repeated"), "server"},
        {"profile", QCoreApplication::translate("Muxora", "Open a terminal on this computer with this profile, by its name or ID. Can be repeated"), "profile"},
        {{"d", "directory"}, QCoreApplication::translate("Muxora", "Where terminals start; opens one with the usual profile unless --profile or --ssh is given"), "path"},
        {"run-script", QCoreApplication::translate("Muxora", "Run a Lua script once all is open. Can be repeated"), "file"},
        {"command", QCoreApplication::translate("Muxora", "Run a registered command after startup"), "id"},
        {"new-window", QCoreApplication::translate("Muxora", "Open in a new window instead of the one used last")},
        {"restore", QCoreApplication::translate("Muxora", "Open the windows of the last time, whatever the settings say")},
        {"fresh", QCoreApplication::translate("Muxora", "Use the initial layout without loading saved state")},
        {"restore-sessions", QCoreApplication::translate("Muxora", "The same as --restore or --fresh"), "true|false"},
        {"state-dir", QCoreApplication::translate("Muxora", "Use a separate layout state directory"), "path"},
        {"screenshot", QCoreApplication::translate("Muxora", "Save a window screenshot after startup"), "path"},
        {"smoke", QCoreApplication::translate("Muxora", "Exit automatically after the startup check")},
    });
}

} // namespace

QString stateDirectoryArgument(const QStringList& arguments)
{
    QString directory;
    for (int i = 1; i < arguments.size(); ++i) {
        if (arguments[i] == "--") break;
        if (arguments[i].startsWith("--state-dir=")) directory = arguments[i].mid(12);
        else if (arguments[i] == "--state-dir" && i + 1 < arguments.size()) directory = arguments[++i];
        else if (arguments[i].startsWith("-state-dir=")) directory = arguments[i].mid(11);
        else if (arguments[i] == "-state-dir" && i + 1 < arguments.size()) directory = arguments[++i];
    }
    return directory;
}

bool StartupOptions::opens() const
{
    return std::ranges::any_of(requests, [](const Request& request) { return request.kind != Request::Kind::Script; });
}

std::optional<StartupOptions> readStartupOptions(const QStringList& arguments, const QString& workingDirectory, QString* error)
{
    QCommandLineParser parser;
    describe(parser);
    if (!parser.parse(arguments)) {
        *error = parser.errorText();
        return {};
    }
    if (!parser.positionalArguments().isEmpty()) {
        *error = QCoreApplication::translate("Muxora", "This belongs to no option: %1").arg(parser.positionalArguments().join(u' '));
        return {};
    }

    StartupOptions options;
    options.smoke = parser.isSet("smoke");
    options.screenshot = parser.value("screenshot");
    options.command = parser.value("command");
    options.newWindow = parser.isSet("new-window");

    QStringList restore = parser.values("restore-sessions");
    if (parser.isSet("restore")) restore << "true";
    if (parser.isSet("fresh")) restore << "false";
    for (const QString& value : std::as_const(restore)) {
        if (value != "true"_L1 && value != "false"_L1) {
            *error = QCoreApplication::translate("Muxora", "--restore-sessions takes true or false, not \"%1\".").arg(value);
            return {};
        }
        if (value != restore.first()) {
            *error = QCoreApplication::translate("Muxora", "The options contradict each other about whether to open the windows of the last time.");
            return {};
        }
        options.restore = value == "true"_L1;
    }

    const QDir base(workingDirectory);
    using Kind = StartupOptions::Request::Kind;
    QHash<QString, qsizetype> seen;
    const QStringList names = parser.optionNames(); // With each repetition, in order.
    for (const QString& name : names) {
        const auto value = [&] { return parser.values(name).at(seen[name]++); };
        if (name == "ssh"_L1)
            options.requests.append({Kind::Server, value()});
        else if (name == "profile"_L1)
            options.requests.append({Kind::Terminal, value()});
        else if (name == "run-script"_L1)
            options.requests.append({Kind::Script, base.absoluteFilePath(value())});
    }
    if (parser.isSet("directory")) {
        const QString raw = parser.value("directory");
        if (!parser.isSet("profile") && !parser.isSet("ssh"))
            options.requests.append({Kind::Terminal, {}});
        const bool hasLocal = std::ranges::any_of(options.requests, [](const StartupOptions::Request& request) { return request.kind == Kind::Terminal; });
        const bool hasRemote = std::ranges::any_of(options.requests, [](const StartupOptions::Request& request) { return request.kind == Kind::Server; });
        if (hasLocal) {
            options.directory = QDir::cleanPath(base.absoluteFilePath(raw));
            if (!QFileInfo(options.directory).isDir()) {
                *error = QCoreApplication::translate("Muxora", "There is no such directory: %1").arg(QDir::toNativeSeparators(options.directory));
                return {};
            }
        }
        if (hasRemote) {
            options.remoteDirectory = raw;
            if (options.remoteDirectory.isEmpty()) {
                *error = QCoreApplication::translate("Muxora", "There is no such directory: %1").arg(raw);
                return {};
            }
        }
    }
    return options;
}

StartupOptions parseStartupOptions(const QCoreApplication& app)
{
    QCommandLineParser parser;
    describe(parser);
    parser.process(app);
    QString error;
    const auto options = readStartupOptions(app.arguments(), QDir::currentPath(), &error);
    if (!options)
        QCommandLineParser::showMessageAndExit(QCommandLineParser::MessageType::Error, error + u'\n', EXIT_FAILURE);
    return *options;
}

} // namespace muxora
