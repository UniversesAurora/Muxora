// SPDX-License-Identifier: MIT
#include "startup_options.hpp"

#include <QCommandLineParser>
#include <QCoreApplication>

namespace muxora {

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

StartupOptions parseStartupOptions(const QCoreApplication& app)
{
    QCommandLineParser parser;
    parser.setApplicationDescription(QCoreApplication::translate("Muxora", "Muxora window system preview"));
    parser.addHelpOption(); parser.addVersionOption();
    parser.addOption({"fresh", QCoreApplication::translate("Muxora", "Use the initial layout without loading saved state")});
    parser.addOption({"smoke", QCoreApplication::translate("Muxora", "Exit automatically after the startup check")});
    parser.addOption({"screenshot", QCoreApplication::translate("Muxora", "Save a window screenshot after startup"), "path"});
    parser.addOption({"command", QCoreApplication::translate("Muxora", "Run a registered command after startup"), "id"});
    parser.addOption({"state-dir", QCoreApplication::translate("Muxora", "Use a separate layout state directory"), "path"});
    parser.process(app);
    return {parser.isSet("fresh"), parser.isSet("smoke"), parser.value("screenshot"), parser.value("command")};
}

} // namespace muxora
