#include "common/socket.hpp"

#include <QDeadlineTimer>
#include <QHostAddress>
#include <QStringList>
#include <algorithm>
#include <deque>
#include <winsock2.h>
#include <ws2tcpip.h>

#include <mstcpip.h>

namespace muxora {
namespace {

constexpr int stopCheckMs = 100;
constexpr int headStartMs = 250; // Of one address before the next, as RFC 8305 advises.

struct WinsockUser {
    WinsockUser()
    {
        WSADATA data;
        WSAStartup(MAKEWORD(2, 2), &data);
    }
};

void startWinsock()
{
    static const WinsockUser user; // Until the process ends.
}

QString systemMessage(int code)
{
    return qt_error_string(code);
}

void dontBlock(SOCKET socket)
{
    u_long on = 1;
    ioctlsocket(socket, FIONBIO, &on);
}

void sendAtOnce(SOCKET socket)
{
    const BOOL on = TRUE;
    setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof(on));
}

// Finds out about a server that vanished, and keeps routers from forgetting a
// quiet connection.
void probeWhenQuiet(SOCKET socket)
{
    tcp_keepalive probes{1, 60'000, 10'000};
    DWORD size = 0;
    WSAIoctl(socket, SIO_KEEPALIVE_VALS, &probes, sizeof(probes), nullptr, 0, &size, nullptr, nullptr);
}

using Addresses = std::unique_ptr<addrinfoW, decltype(&FreeAddrInfoW)>;

Addresses lookUp(const QString& host, int port, const addrinfoW& hints, QString* error)
{
    addrinfoW* addresses = nullptr;
    const std::wstring name = host.toStdWString();
    if (const int code = GetAddrInfoW(name.c_str(), std::to_wstring(port).c_str(), &hints, &addresses))
        *error = systemMessage(code);
    return {addresses, &FreeAddrInfoW};
}

} // namespace

QString canonicalName(const QString& host)
{
    startWinsock();
    addrinfoW hints{};
    hints.ai_flags = AI_CANONNAME;
    hints.ai_socktype = SOCK_STREAM;
    QString error;
    const auto found = lookUp(host, 0, hints, &error);
    return found ? QString::fromWCharArray(found->ai_canonname) : QString();
}

Socket::~Socket()
{
    if (handle_ != none)
        closesocket(handle_);
}

std::pair<Socket, Socket> socketPair()
{
    startWinsock();
    Socket listener(socket(AF_INET, SOCK_STREAM, 0));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int size = sizeof(address);
    auto* name = reinterpret_cast<sockaddr*>(&address);
    if (bind(listener.get(), name, size) != 0 || listen(listener.get(), 1) != 0
        || getsockname(listener.get(), name, &size) != 0)
        return {};
    Socket first(socket(AF_INET, SOCK_STREAM, 0));
    if (connect(first.get(), name, size) != 0)
        return {};
    sockaddr_in own{};
    size = sizeof(own);
    getsockname(first.get(), reinterpret_cast<sockaddr*>(&own), &size);
    // Another program may have been faster to connect.
    for (;;) {
        sockaddr_in peer{};
        size = sizeof(peer);
        Socket second(accept(listener.get(), reinterpret_cast<sockaddr*>(&peer), &size));
        if (!second)
            return {};
        if (peer.sin_port != own.sin_port)
            continue;
        for (const Socket* socket : {&first, &second}) {
            dontBlock(socket->get());
            sendAtOnce(socket->get());
        }
        return {std::move(first), std::move(second)};
    }
}

bool isLocal(Socket::Handle connected)
{
    sockaddr_storage peer{};
    int size = sizeof(peer);
    return getpeername(connected, reinterpret_cast<sockaddr*>(&peer), &size) == 0
        && QHostAddress(reinterpret_cast<const sockaddr*>(&peer)).isLoopback();
}

Socket connectTcp(const QString& host, int port, const TcpOptions& options, const std::stop_token& stop, QString* error)
{
    startWinsock();
    addrinfoW hints{};
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_family = options.family == TcpOptions::Family::V4 ? AF_INET
                    : options.family == TcpOptions::Family::V6 ? AF_INET6 : AF_UNSPEC;
    const Addresses found = lookUp(host, port, hints, error);
    // The kinds take turns, beginning with the one the system prefers.
    std::deque<const addrinfoW*> kinds[2];
    for (const addrinfoW* address = found.get(); address; address = address->ai_next) {
        if (!options.allows || options.allows(QHostAddress(address->ai_addr)))
            kinds[address->ai_family != found->ai_family].push_back(address);
    }
    const auto start = [&](const addrinfoW& address) -> Socket {
        Socket candidate(socket(address.ai_family, address.ai_socktype, address.ai_protocol));
        if (candidate && !options.bindAddress.isEmpty()) {
            hints.ai_family = address.ai_family;
            const Addresses own = lookUp(options.bindAddress, 0, hints, error);
            if (!own)
                return {};
            if (bind(candidate.get(), own->ai_addr, int(own->ai_addrlen)) != 0) {
                *error = systemMessage(WSAGetLastError());
                return {};
            }
        }
        if (candidate)
            dontBlock(candidate.get());
        if (candidate && (connect(candidate.get(), address.ai_addr, int(address.ai_addrlen)) == 0
                          || WSAGetLastError() == WSAEWOULDBLOCK))
            return candidate;
        *error = systemMessage(WSAGetLastError());
        return {};
    };

    struct Attempt {
        Socket socket;
        QDeadlineTimer deadline;
    };
    std::vector<Attempt> attempts;
    QDeadlineTimer next(0);
    for (bool second = false; !stop.stop_requested();) {
        const bool more = !kinds[0].empty() || !kinds[1].empty();
        if (more && (attempts.empty() || next.hasExpired())) {
            auto& addresses = kinds[kinds[second].empty() ? !second : second];
            if (Socket candidate = start(*addresses.front()))
                attempts.push_back({std::move(candidate), QDeadlineTimer(options.timeoutSeconds * 1000)});
            addresses.pop_front();
            second = !second;
            next.setRemainingTime(headStartMs);
            continue;
        }
        if (attempts.empty())
            return {};
        std::vector<WSAPOLLFD> states;
        for (const Attempt& attempt : attempts)
            states.push_back({attempt.socket.get(), POLLOUT, 0});
        WSAPoll(states.data(), ULONG(states.size()), more ? std::min(stopCheckMs, int(next.remainingTime())) : stopCheckMs);
        for (size_t i = attempts.size(); i-- > 0;) {
            int code = 0;
            int size = sizeof(code);
            getsockopt(attempts[i].socket.get(), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&code), &size);
            if (code == 0 && (states[i].revents & POLLOUT)) {
                sendAtOnce(attempts[i].socket.get());
                probeWhenQuiet(attempts[i].socket.get());
                return std::move(attempts[i].socket);
            }
            if (code == 0 && !states[i].revents && !attempts[i].deadline.hasExpired())
                continue;
            *error = systemMessage(code ? code : WSAETIMEDOUT);
            attempts.erase(attempts.begin() + qsizetype(i));
            next.setRemainingTime(0);
        }
    }
    return {};
}

std::vector<Socket> listenAt(const QString& address, int port, QString* error)
{
    startWinsock();
    addrinfoW hints{};
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;
    std::vector<Socket> sockets;
    const QStringList names = address.isEmpty() || address == QLatin1StringView("localhost")
        ? QStringList{QStringLiteral("127.0.0.1"), QStringLiteral("::1")}
        : address == u'*'                       ? QStringList{QStringLiteral("0.0.0.0"), QStringLiteral("::")}
                                                : QStringList{address};
    for (const QString& name : names) {
        const Addresses addresses = lookUp(name, port, hints, error);
        for (const addrinfoW* found = addresses.get(); found; found = found->ai_next) {
            Socket listening(socket(found->ai_family, found->ai_socktype, found->ai_protocol));
            // Not shared with another program, which Windows would allow.
            const BOOL on = TRUE;
            setsockopt(listening.get(), SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&on), sizeof(on));
            if (listening && bind(listening.get(), found->ai_addr, int(found->ai_addrlen)) == 0
                && listen(listening.get(), SOMAXCONN) == 0) {
                dontBlock(listening.get());
                sockets.push_back(std::move(listening));
                continue;
            }
            const int code = WSAGetLastError();
            if (code == WSAEAFNOSUPPORT || code == WSAEADDRNOTAVAIL)
                continue; // Such as without IPv6.
            *error = systemMessage(code);
            return {};
        }
    }
    return sockets;
}

Socket acceptFrom(Socket::Handle listening)
{
    Socket client(accept(listening, nullptr, nullptr));
    if (client) {
        dontBlock(client.get());
        sendAtOnce(client.get());
    }
    return client;
}

Moved readSocket(Socket::Handle socket, char* bytes, int size)
{
    const int count = recv(socket, bytes, size, 0);
    return {std::max(count, 0), count == 0 || (count < 0 && WSAGetLastError() != WSAEWOULDBLOCK)};
}

Moved writeSocket(Socket::Handle socket, const char* bytes, int size)
{
    const int count = send(socket, bytes, size, 0);
    return {std::max(count, 0), count < 0 && WSAGetLastError() != WSAEWOULDBLOCK};
}

// Windows only finds out how much that would be. With the 64 KB that it starts
// with, a line with a delay of 50 ms would carry little more than 1 MB/s.
void fitSendBuffer(Socket::Handle socket)
{
    ULONG ideal = 0;
    DWORD size = 0;
    if (WSAIoctl(socket, SIO_IDEAL_SEND_BACKLOG_QUERY, nullptr, 0, &ideal, sizeof(ideal), &size, nullptr, nullptr) == 0)
        setsockopt(socket, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&ideal), sizeof(ideal));
}

void endWriting(Socket::Handle socket)
{
    shutdown(socket, SD_SEND);
}

void endSocket(Socket::Handle socket)
{
    shutdown(socket, SD_BOTH);
}

Socket sameSocket(Socket::Handle socket)
{
    WSAPROTOCOL_INFOW info;
    if (WSADuplicateSocketW(socket, GetCurrentProcessId(), &info) != 0)
        return {};
    return Socket(WSASocketW(info.iAddressFamily, info.iSocketType, info.iProtocol, &info, 0, WSA_FLAG_OVERLAPPED));
}

bool isBroken(Socket::Handle socket)
{
    char byte;
    return recv(socket, &byte, 1, MSG_PEEK) < 0 && WSAGetLastError() != WSAEWOULDBLOCK;
}

bool endedByOther(Socket::Handle socket)
{
    WSAPOLLFD state{socket, POLLRDNORM, 0};
    return WSAPoll(&state, 1, 0) == 1 && (state.revents & (POLLHUP | POLLERR));
}

void waitForSocket(Socket::Handle socket, bool write, int milliseconds)
{
    WSAPOLLFD state{socket, SHORT(write ? POLLIN | POLLOUT : POLLIN), 0};
    WSAPoll(&state, 1, milliseconds);
}

} // namespace muxora
