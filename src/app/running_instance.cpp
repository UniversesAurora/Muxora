#include "running_instance.hpp"

#include "common/foreground.hpp"

#include <QCoreApplication>
#include <QDataStream>
#include <QDeadlineTimer>
#include <QDir>
#include <QLocalSocket>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

constexpr int lockWaitMs = 100;

QString nameOf(qint64 process)
{
    return u"muxora-%1"_s.arg(process);
}

bool handOver(qint64 process, const QStringList& arguments, const QDeadlineTimer& deadline)
{
    const auto left = [&] { return int(deadline.remainingTime()); };
    QLocalSocket socket;
    socket.connectToServer(nameOf(process));
    if (!socket.waitForConnected(left()))
        return false;
    letComeToFront(process);
    QDataStream stream(&socket);
    stream << arguments << QDir::currentPath();
    return socket.waitForReadyRead(left()); // It has read all.
}

} // namespace

RunningInstance::RunningInstance(const QString& stateDirectory)
    : lock_(stateDirectory + u"/running.lock"_s)
{
    QDir().mkpath(stateDirectory);
    lock_.setStaleLockTime(0); // Only once its process is gone, however long that takes.
    server_.setSocketOptions(QLocalServer::UserAccessOption);
}

RunningInstance::Start RunningInstance::start(const QStringList& arguments, int milliseconds)
{
    const QDeadlineTimer deadline(milliseconds);
    do {
        if (lock_.tryLock(lockWaitMs)) {
            const QString name = nameOf(QCoreApplication::applicationPid());
            QLocalServer::removeServer(name);
            server_.listen(name);
            return Start::First;
        }
        if (lock_.error() != QLockFile::LockFailedError)
            return Start::First; // Nobody can write there, so there is nothing to overwrite.
        qint64 process = 0;
        if (lock_.getLockInfo(&process, nullptr, nullptr) && handOver(process, arguments, deadline))
            return Start::HandedOver;
    } while (!deadline.hasExpired());
    return Start::NoAnswer;
}

void RunningInstance::serve(Handler handler)
{
    handler_ = std::move(handler);
    const auto take = [this] {
        while (QLocalSocket* socket = server_.nextPendingConnection()) {
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QLocalSocket::readyRead, this, [this, socket] { answer(socket); });
            answer(socket);
        }
    };
    connect(&server_, &QLocalServer::newConnection, this, take);
    take();
}

void RunningInstance::answer(QLocalSocket* socket)
{
    QDataStream stream(socket);
    stream.startTransaction();
    QStringList arguments;
    QString workingDirectory;
    stream >> arguments >> workingDirectory;
    if (!stream.commitTransaction())
        return;
    socket->write("+");
    socket->disconnectFromServer(); // Once that is written.
    handler_(arguments, workingDirectory);
}

} // namespace muxora
