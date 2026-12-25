#pragma once

#include "common/socket.hpp"

class QEventLoop;
class QIODevice;
class QTcpSocket;
class QThread;

namespace muxora {

// Takes care that what comes from either goes to the other while the loop runs.
void join(QTcpSocket& socket, QIODevice& other, QEventLoop& loop);
// What has come from one so far goes to the other.
void pass(QIODevice& from, QIODevice& to);
constexpr qint64 mostOnTheWay = 256 * 1024; // In each direction.
// It goes away by itself once it is over, whoever starts it.
void startAlone(QThread* thread);

// Connects to a program of this computer: to its named pipe, or its socket in
// the file system. None when nobody is there. Waits.
[[nodiscard]] Socket connectLocal(const QString& path);

} // namespace muxora
