#include "mcp/app_link.hpp"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QProcess>
#include <QTimer>

#ifdef Q_OS_WIN
#include "platform/windows/desktop_start.hpp"
#endif

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;

namespace muxora {
namespace {

constexpr int connectMs = 2000;
constexpr auto startTime = 30s;
const auto refused = u"The user has not let AI programs in. Ask them to choose what you may do in its settings, on the page \"AI\". If Muxora has only just started, try again in a few seconds."_s;

QJsonObject said(const QString& text, bool isError)
{
    return {{u"content"_s, QJsonArray{QJsonObject{{u"type"_s, u"text"_s}, {u"text"_s, text}}}}, {u"isError"_s, isError}};
}

} // namespace

QString aiPipeName(qint64 process)
{
    return u"muxora-ai-%1"_s.arg(process);
}

AppLink::AppLink(QString stateDirectory, QString explicitStateDirectory, QObject* parent)
    : QObject(parent), stateDirectory_(std::move(stateDirectory)), explicitStateDirectory_(std::move(explicitStateDirectory))
{
    connect(&socket_, &QLocalSocket::readyRead, this, &AppLink::receive);
    connect(&socket_, &QLocalSocket::disconnected, this, [this] {
        for (const McpServer::Finish& finish : std::exchange(waiting_, {}))
            finish(said(u"Muxora was closed, or the user has stopped letting AI programs in."_s, true));
    });
}

AppLink::~AppLink()
{
    socket_.disconnect(this); // It says that it disconnects while it is destroyed.
}

std::function<void()> AppLink::call(const McpCall& call, const McpServer::Finish& finish)
{
    const State state = reach();
    if (call.tool == "app_start"_L1 && state == State::NotRunning) {
        start(finish);
        return [] {};
    }
    if (state == State::NotRunning) {
        finish(said(u"Muxora is not running. app_start opens it."_s, true));
        return [] {};
    }
    if (state == State::Refuses) {
        finish(said(u"Muxora is running. "_s + refused, true));
        return [] {};
    }
    if (call.tool == "app_start"_L1) {
        finish(said(u"Muxora is running."_s, false));
        return [] {};
    }
    const qint64 id = ++lastId_;
    waiting_.insert(id, finish);
    const auto send = [this](const QJsonObject& message) { socket_.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n'); };
    send({{u"id"_s, id}, {u"tool"_s, call.tool}, {u"arguments"_s, call.arguments}, {u"client"_s, call.client},
          {u"terminal"_s, qEnvironmentVariable(terminalVariable)}});
    return [this, send, id] {
        if (waiting_.remove(id))
            send({{u"cancel"_s, id}});
    };
}

AppLink::State AppLink::reach()
{
    if (socket_.state() == QLocalSocket::ConnectedState)
        return State::Connected;
    QLockFile lock(stateDirectory_ + u"/running.lock"_s); // See RunningInstance.
    lock.setStaleLockTime(0);
    if (lock.tryLock(0) || lock.error() != QLockFile::LockFailedError)
        return State::NotRunning;
    qint64 process = 0;
    if (!lock.getLockInfo(&process, nullptr, nullptr))
        return State::NotRunning;
    socket_.connectToServer(aiPipeName(process));
    return socket_.waitForConnected(connectMs) ? State::Connected : State::Refuses;
}

void AppLink::start(const McpServer::Finish& finish)
{
    QProcess program;
    program.setProgram(QCoreApplication::applicationDirPath() + "/muxora"_L1);
    if (!explicitStateDirectory_.isEmpty())
        program.setArguments({u"--state-dir"_s, explicitStateDirectory_});
#ifdef Q_OS_WIN
    const bool started = startFromDesktop(program);
#else
    const bool started = program.startDetached();
#endif
    if (!started)
        return finish(said(u"Muxora could not be started: %1"_s.arg(program.errorString()), true));
    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, [this, timer, finish, deadline = QDeadlineTimer(startTime)] {
        const State state = reach();
        if (state != State::Connected && !deadline.hasExpired())
            return;
        timer->deleteLater();
        timer->stop();
        finish(state == State::Connected ? said(u"Muxora was started."_s, false)
                   : state == State::Refuses ? said(u"Muxora was started. "_s + refused, true)
                                             : said(u"Muxora was started, but does not run. Ask the user to start it."_s, true));
    });
    timer->start(200ms);
}

void AppLink::receive()
{
    while (socket_.canReadLine()) {
        const QJsonObject message = QJsonDocument::fromJson(socket_.readLine()).object();
        if (const auto finish = waiting_.take(message["id"_L1].toInteger()))
            finish({{u"content"_s, message["content"_L1]}, {u"isError"_s, message["isError"_L1]}});
    }
}

} // namespace muxora
