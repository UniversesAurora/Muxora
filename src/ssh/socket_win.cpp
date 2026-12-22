#include "socket.hpp"

#include <QDeadlineTimer>
#include <algorithm>
#include <winsock2.h>
#include <ws2tcpip.h>

#include <mstcpip.h>

namespace muxora {
namespace {

constexpr int connectTimeoutMs = 15'000;
constexpr int stopCheckMs = 100;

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

} // namespace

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

Socket connectTcp(const QString& host, int port, const std::stop_token& stop, QString* error)
{
    startWinsock();
    addrinfoW hints{};
    hints.ai_socktype = SOCK_STREAM;
    addrinfoW* addresses = nullptr;
    const std::wstring name = host.toStdWString();
    if (const int code = GetAddrInfoW(name.c_str(), std::to_wstring(port).c_str(), &hints, &addresses)) {
        *error = systemMessage(code);
        return {};
    }
    const auto freeAddresses = std::unique_ptr<addrinfoW, decltype(&FreeAddrInfoW)>(addresses, &FreeAddrInfoW);
    for (const addrinfoW* address = addresses; address && !stop.stop_requested(); address = address->ai_next) {
        Socket candidate(socket(address->ai_family, address->ai_socktype, address->ai_protocol));
        if (!candidate) {
            *error = systemMessage(WSAGetLastError());
            continue;
        }
        dontBlock(candidate.get());
        if (connect(candidate.get(), address->ai_addr, int(address->ai_addrlen)) != 0
            && WSAGetLastError() != WSAEWOULDBLOCK) {
            *error = systemMessage(WSAGetLastError());
            continue;
        }
        const QDeadlineTimer deadline(connectTimeoutMs);
        while (!stop.stop_requested()) {
            WSAPOLLFD state{candidate.get(), POLLOUT, 0};
            if (WSAPoll(&state, 1, stopCheckMs) > 0) {
                int code = 0;
                int size = sizeof(code);
                getsockopt(candidate.get(), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&code), &size);
                if (code == 0 && (state.revents & POLLOUT)) {
                    sendAtOnce(candidate.get());
                    probeWhenQuiet(candidate.get());
                    return candidate;
                }
                *error = systemMessage(code ? code : WSAECONNREFUSED);
                break;
            }
            if (deadline.hasExpired()) {
                *error = systemMessage(WSAETIMEDOUT);
                break;
            }
        }
    }
    return {};
}

void waitForSocket(Socket::Handle socket, bool write, int milliseconds)
{
    WSAPOLLFD state{socket, SHORT(write ? POLLIN | POLLOUT : POLLIN), 0};
    WSAPoll(&state, 1, milliseconds);
}

} // namespace muxora
