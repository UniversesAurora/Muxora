#pragma once

#include <QString>
#include <QtGlobal>
#include <functional>
#include <stop_token>
#include <utility>
#include <vector>

class QHostAddress;

namespace muxora {

// Owns a socket of the system.
class Socket {
public:
    using Handle = quintptr;
    static constexpr Handle none = ~Handle(0);

    Socket() = default;
    explicit Socket(Handle handle) : handle_(handle) {}
    Socket(Socket&& other) noexcept : handle_(other.release()) {}
    Socket& operator=(Socket&& other) noexcept
    {
        std::swap(handle_, other.handle_);
        return *this;
    }
    ~Socket();

    [[nodiscard]] Handle get() const { return handle_; }
    [[nodiscard]] explicit operator bool() const { return handle_ != none; }
    [[nodiscard]] Handle release() { return std::exchange(handle_, none); }

private:
    Handle handle_ = none;
};

// Two sockets connected to each other, none of them blocking.
[[nodiscard]] std::pair<Socket, Socket> socketPair();

struct TcpOptions {
    enum class Family { Any, V4, V6 };
    Family family = Family::Any;
    int timeoutSeconds = 15; // For each address.
    QString bindAddress; // Of this computer; empty: whichever fits.
    std::function<bool(const QHostAddress&)> allows; // Unset: all addresses.
};

// What the resolver calls a host in the end, behind its aliases; null when it
// does not know the host. Waits.
[[nodiscard]] QString canonicalName(const QString& host);

// Tries the addresses of a host, each a little after the one before, until one
// answers: where IPv6 does not work, waiting for it would take long. Waits, but
// not for long once stopped.
[[nodiscard]] Socket connectTcp(const QString& host, int port, const TcpOptions& options, const std::stop_token& stop,
                                QString* error);

// Whether the other side of a connection is on this computer.
[[nodiscard]] bool isLocal(Socket::Handle connected);

// Waits for others to connect. Empty: only from this computer; "*": from
// everywhere. None, with an error, when it cannot at all addresses.
[[nodiscard]] std::vector<Socket> listenAt(const QString& address, int port, QString* error);
// None when nobody is waiting.
[[nodiscard]] Socket acceptFrom(Socket::Handle listening);

// What went through a socket that does not block.
struct Moved {
    int bytes = 0;     // None: not now.
    bool over = false; // The other side has ended this direction, or all is lost.
};
[[nodiscard]] Moved readSocket(Socket::Handle socket, char* bytes, int size);
[[nodiscard]] Moved writeSocket(Socket::Handle socket, const char* bytes, int size);
// Lets as much be under way as the line can take now. To be called now and then
// while a lot is written.
void fitSendBuffer(Socket::Handle socket);
// Nothing more is going to be written.
void endWriting(Socket::Handle socket);
// Whoever waits for it, on any thread, sees that it is over.
void endSocket(Socket::Handle socket);

// A second handle of the same socket, which goes on until both are closed.
[[nodiscard]] Socket sameSocket(Socket::Handle socket);
// Whether the connection broke, and was not ended by one of both sides. To be
// asked once there is nothing more to read.
[[nodiscard]] bool isBroken(Socket::Handle socket);

// Whether the other side has ended its direction, even if there is still
// something to read.
[[nodiscard]] bool endedByOther(Socket::Handle socket);

// Waits until the socket can be read, or also written.
void waitForSocket(Socket::Handle socket, bool write, int milliseconds);

} // namespace muxora
