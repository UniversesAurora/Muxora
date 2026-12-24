#include "local_socket.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QLocalSocket>
#include <QTcpSocket>
#include <QThread>
#include <future>

namespace muxora {
namespace {

constexpr int connectMs = 2000;

} // namespace

void pass(QIODevice& from, QIODevice& to)
{
    while (from.bytesAvailable() > 0 && to.bytesToWrite() < mostOnTheWay)
        to.write(from.read(mostOnTheWay));
}

void join(QTcpSocket& socket, QIODevice& other, QEventLoop& loop)
{
    socket.setReadBufferSize(mostOnTheWay);
    const auto in = [&] { pass(socket, other); };
    const auto out = [&] { pass(other, socket); };
    QObject::connect(&socket, &QTcpSocket::readyRead, &loop, in);
    QObject::connect(&other, &QIODevice::bytesWritten, &loop, in);
    QObject::connect(&other, &QIODevice::readyRead, &loop, out);
    QObject::connect(&socket, &QTcpSocket::bytesWritten, &loop, out);
    QObject::connect(&socket, &QTcpSocket::disconnected, &loop, &QEventLoop::quit);
}

void startAlone(QThread* thread)
{
    // One that logs in has no loop to delete it in, and is over long before.
    thread->moveToThread(QCoreApplication::instance()->thread());
    QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

Socket connectLocal(const QString& path)
{
    std::promise<Socket> connected;
    std::future<Socket> result = connected.get_future();
    startAlone(QThread::create([path, connected = std::move(connected)]() mutable {
        QLocalSocket local;
        local.setReadBufferSize(mostOnTheWay);
        local.connectToServer(QDir::toNativeSeparators(path));
        if (!local.waitForConnected(connectMs)) {
            connected.set_value({});
            return;
        }
        auto [ours, theirs] = socketPair();
        QTcpSocket socket;
        socket.setSocketDescriptor(qintptr(theirs.release()));
        QEventLoop loop;
        join(socket, local, loop);
        QObject::connect(&local, &QLocalSocket::disconnected, &loop, &QEventLoop::quit);
        connected.set_value(std::move(ours));
        loop.exec();
        pass(local, socket);
        socket.disconnectFromHost();
        if (socket.state() != QAbstractSocket::UnconnectedState)
            socket.waitForDisconnected(connectMs);
    }));
    return result.get();
}

} // namespace muxora
