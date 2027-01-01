#include "common/state_paths.hpp"
#include "mcp/app_link.hpp"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QJsonDocument>

#include <iostream>
#include <string>
#include <thread>

#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#endif

using namespace Qt::StringLiterals;

int main(int argc, char* argv[])
{
#ifdef Q_OS_WIN
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    QCoreApplication app(argc, argv);
    // Those of the application: they lead to its directories.
    QCoreApplication::setApplicationName(u"Muxora"_s);
    QCoreApplication::setOrganizationName(u"Muxora"_s);
    QCoreApplication::setApplicationVersion(QStringLiteral(MUXORA_VERSION));
    QCommandLineParser parser;
    parser.setApplicationDescription(u"Lets AI programs operate Muxora with the Model Context Protocol. They start this program themselves and talk to it on standard input and output."_s);
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption directoryOption(u"state-dir"_s, u"Operate the Muxora that was started with this directory."_s, u"directory"_s);
    parser.addOption(directoryOption);
    parser.process(app);
    const QString directory = parser.value(directoryOption);

    muxora::AppLink link(muxora::resolveStateDirectory(directory, QCoreApplication::applicationDirPath()), directory);
    muxora::McpServer server(QCoreApplication::applicationVersion(), {
        .send = [](const QJsonObject& message) {
            const QByteArray line = QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n';
            std::fwrite(line.constData(), 1, size_t(line.size()), stdout);
            std::fflush(stdout);
        },
        .call = [&link](const muxora::McpCall& call, const muxora::McpServer::Finish& finish) { return link.call(call, finish); },
    });
    // Qt cannot wait for a pipe on Windows.
    std::thread reader([&] {
        for (std::string line; std::getline(std::cin, line);) {
            if (!line.empty() && line != "\r")
                QMetaObject::invokeMethod(&app, [&server, line = QByteArray::fromStdString(line)] { server.take(line); }, Qt::QueuedConnection);
        }
        QMetaObject::invokeMethod(&app, &QCoreApplication::quit, Qt::QueuedConnection);
    });
    const int result = QCoreApplication::exec();
    reader.join();
    return result;
}
