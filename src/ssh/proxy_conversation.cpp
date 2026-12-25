#include "proxy_conversation.hpp"

#include <QHostAddress>
#include <QtEndian>
#include <algorithm>

namespace muxora {
namespace {

// More than any question needs.
constexpr qsizetype longestSocks = 1024;
constexpr qsizetype longestHttp = 64 * 1024;

QByteArray socks5(char result)
{
    // With an address that nobody looks at.
    return QByteArray("\x05", 1) + result + QByteArray("\x00\x01\x00\x00\x00\x00\x00\x00", 8);
}

QByteArray http(const char* status, const char* more = "")
{
    return QByteArray("HTTP/1.1 ") + status + "\r\n" + more + "Content-Length: 0\r\nConnection: close\r\n\r\n";
}

int portAt(const QByteArray& input, qsizetype at)
{
    return qFromBigEndian<quint16>(input.constData() + at);
}

QString ipv4At(const QByteArray& input, qsizetype at)
{
    return QHostAddress(qFromBigEndian<quint32>(input.constData() + at)).toString();
}

} // namespace

QByteArray ProxyConversation::take(QByteArray& input)
{
    QByteArray reply;
    // A client may send the next part without waiting for the answer.
    for (qsizetype before = 0; state_ == State::Listening && !input.isEmpty() && input.size() != before;) {
        before = input.size();
        if (kind_ == Kind::Unknown) {
            const char first = input.front();
            kind_ = first == 4 ? Kind::Socks4 : first == 5 ? Kind::Socks5 : Kind::Http;
            if (kind_ == Kind::Http && (first < 'A' || first > 'Z'))
                state_ = State::Failed;
        }
        if (state_ == State::Failed)
            break;
        reply += kind_ == Kind::Socks4 ? takeSocks4(input) : kind_ == Kind::Socks5 ? takeSocks5(input) : takeHttp(input);
    }
    if (state_ == State::Listening && input.size() > (kind_ == Kind::Http ? longestHttp : longestSocks))
        state_ = State::Failed;
    return reply;
}

// 4, command, port, address, user, 0; with 4a also a name, 0, if the address
// is 0.0.0.x.
QByteArray ProxyConversation::takeSocks4(QByteArray& input)
{
    constexpr qsizetype fixed = 8;
    const qsizetype userEnd = input.indexOf('\0', fixed);
    if (userEnd < 0)
        return {};
    qsizetype end = userEnd;
    const bool named = qFromBigEndian<quint32>(input.constData() + 4) - 1 < 255;
    if (named && (end = input.indexOf('\0', userEnd + 1)) < 0)
        return {};
    const bool connects = input.at(1) == 1 && password_.isEmpty(); // It knows none.
    port_ = portAt(input, 2);
    host_ = named ? QString::fromUtf8(input.sliced(userEnd + 1, end - userEnd - 1)) : ipv4At(input, 4);
    input.remove(0, end + 1);
    state_ = connects ? State::Asked : State::Failed;
    return connects ? QByteArray() : answer(Result::Forbidden);
}

QByteArray ProxyConversation::takeSocks5(QByteArray& input)
{
    if (step_ == Socks5Step::Greeting) {
        // 5, how many ways to log in, which.
        if (input.size() < 2 || input.size() < 2 + quint8(input.at(1)))
            return {};
        const QByteArray ways = input.sliced(2, quint8(input.at(1)));
        input.remove(0, 2 + ways.size());
        const char wanted = password_.isEmpty() ? 0 : 2;
        if (!ways.contains(wanted)) {
            state_ = State::Failed;
            return QByteArray("\x05\xff", 2);
        }
        step_ = wanted ? Socks5Step::Password : Socks5Step::Request;
        return QByteArray("\x05", 1) + wanted;
    }
    if (step_ == Socks5Step::Password) {
        // 1, length, user, length, password.
        const qsizetype userEnd = input.size() < 2 ? 2 : 2 + quint8(input.at(1));
        if (input.size() <= userEnd || input.size() <= userEnd + quint8(input.at(userEnd)))
            return {};
        const qsizetype size = quint8(input.at(userEnd));
        const bool right = input.sliced(2, userEnd - 2) == user_ && input.sliced(userEnd + 1, size) == password_;
        input.remove(0, userEnd + 1 + size);
        step_ = Socks5Step::Request;
        if (!right)
            state_ = State::Failed;
        return QByteArray(1, 1) + char(right ? 0 : 1);
    }
    // 5, command, 0, kind of address, address, port.
    if (input.size() < 5)
        return {};
    constexpr qsizetype at = 4;
    const char kind = input.at(3);
    const qsizetype size = kind == 1 ? 4 : kind == 4 ? 16 : kind == 3 ? 1 + quint8(input.at(at)) : -1;
    if (size < 0 || input.at(1) != 1) {
        state_ = State::Failed;
        return socks5(size < 0 ? 8 : 7);
    }
    if (input.size() < at + size + 2)
        return {};
    if (kind == 1)
        host_ = ipv4At(input, at);
    else if (kind == 3)
        host_ = QString::fromUtf8(input.sliced(at + 1, size - 1));
    else
        host_ = QHostAddress(reinterpret_cast<const quint8*>(input.constData() + at)).toString();
    port_ = portAt(input, at + size);
    input.remove(0, at + size + 2);
    state_ = State::Asked;
    return {};
}

// CONNECT host:port, or a request with a whole address that is passed on as
// the server itself wants it. That server is told to hang up afterwards: the
// next request may be for another one, and the client then connects anew.
QByteArray ProxyConversation::takeHttp(QByteArray& input)
{
    const qsizetype end = input.indexOf("\r\n\r\n");
    if (end < 0)
        return {};
    QList<QByteArray> lines = input.first(end).replace("\r\n", "\n").split('\n');
    input.remove(0, end + 4);
    const QList<QByteArray> request = lines.takeFirst().split(' ');
    state_ = State::Failed;
    if (request.size() != 3)
        return http("400 Bad Request");
    bool allowed = password_.isEmpty();
    QByteArray passedOn;
    for (const QByteArray& line : std::as_const(lines)) {
        const QByteArray name = line.first(std::max<qsizetype>(line.indexOf(':'), 0)).toLower();
        const QByteArray value = line.sliced(std::min(name.size() + 1, line.size())).trimmed();
        if (name == "proxy-authorization")
            allowed = allowed || (value.first(std::min<qsizetype>(6, value.size())).toLower() == "basic "
                                  && QByteArray::fromBase64(value.sliced(6)) == user_ + ':' + password_);
        else if (name != "proxy-connection" && name != "connection" && name != "keep-alive"
                 && (name != "host" || request.at(0) == "CONNECT"))
            passedOn += line + "\r\n";
    }
    if (!allowed)
        return http("407 Proxy Authentication Required", "Proxy-Authenticate: Basic realm=\"Muxora\"\r\n");
    if (request.at(0) == "CONNECT") {
        kind_ = Kind::HttpTunnel;
        if (!setTarget(request.at(1), 0))
            return http("400 Bad Request");
    } else {
        constexpr QByteArrayView scheme("http://");
        const QByteArray& address = request.at(1);
        if (address.first(std::min(scheme.size(), address.size())).toLower() != scheme)
            return http("400 Bad Request");
        const auto isPath = [](char c) { return c == '/' || c == '?'; };
        const auto pathStart = std::find_if(address.begin() + scheme.size(), address.end(), isPath);
        const qsizetype path = pathStart - address.begin();
        if (!setTarget(address.sliced(scheme.size(), path - scheme.size()), 80))
            return http("400 Bad Request");
        const QByteArray rest = address.sliced(path);
        input.prepend(request.at(0) + ' ' + (rest.startsWith('/') ? "" : "/") + rest + ' ' + request.at(2) + "\r\nHost: "
                      + address.sliced(scheme.size(), path - scheme.size()) + "\r\n" + passedOn
                      + "Connection: close\r\n\r\n");
    }
    state_ = State::Asked;
    return {};
}

bool ProxyConversation::setTarget(const QByteArray& hostAndPort, int usualPort)
{
    const QByteArray target = hostAndPort.sliced(hostAndPort.lastIndexOf('@') + 1);
    const qsizetype colon = target.lastIndexOf(':');
    const bool hasPort = colon > target.lastIndexOf(']');
    QByteArray host = hasPort ? target.first(colon) : target;
    if (host.startsWith('[') && host.endsWith(']'))
        host = host.sliced(1, host.size() - 2);
    host_ = QString::fromUtf8(host);
    port_ = hasPort ? target.sliced(colon + 1).toUShort() : usualPort;
    return !host_.isEmpty() && port_ > 0;
}

QByteArray ProxyConversation::answer(Result result) const
{
    const bool connected = result == Result::Connected;
    const bool forbidden = result == Result::Forbidden;
    switch (kind_) {
    case Kind::Socks4:
        return QByteArray(1, '\0') + (connected ? '\x5a' : '\x5b') + QByteArray(6, '\0');
    case Kind::Socks5:
        return socks5(connected ? 0 : forbidden ? 2 : 5);
    case Kind::HttpTunnel:
    case Kind::Http:
        if (!connected)
            return http(forbidden ? "403 Forbidden" : "502 Bad Gateway");
        return kind_ == Kind::HttpTunnel ? QByteArray("HTTP/1.1 200 Connection established\r\n\r\n") : QByteArray();
    case Kind::Unknown:
        break;
    }
    return {};
}

} // namespace muxora
