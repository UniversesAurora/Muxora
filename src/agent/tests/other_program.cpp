// SPDX-License-Identifier: MIT
// A program with windows, as far as the agent can tell: sends the agent the
// request it is given and ends with the type of the answer.
#include <QCoreApplication>
#include <QLocalSocket>

int main(int argc, char* argv[])
{
    const QCoreApplication application(argc, argv);
    const QStringList arguments = application.arguments();
    QLocalSocket socket;
    socket.connectToServer(arguments.at(1));
    socket.write(QByteArray::fromHex(arguments.at(2).toLatin1()));
    while (socket.bytesAvailable() < 5) {
        if (!socket.waitForReadyRead(-1))
            return -1;
    }
    return socket.read(5).back();
}
