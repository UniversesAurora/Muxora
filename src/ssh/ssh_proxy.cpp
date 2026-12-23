#include "ssh_proxy.hpp"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QHostAddress>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

constexpr int waitMs = 100;
constexpr int mostHeader = 16 * 1024;

QString hungUp()
{
    return QCoreApplication::translate("Muxora", "The proxy did not answer as one does.");
}

QString refusedLogin()
{
    return QCoreApplication::translate("Muxora", "The proxy did not accept the user name or password.");
}

// Reads no more than it is asked for: what follows is of the server.
class Line {
public:
    Line(Socket::Handle socket, int timeoutSeconds, const std::stop_token& stop)
        : socket_(socket), deadline_(timeoutSeconds * 1000), stop_(stop)
    {
    }

    bool write(const QByteArray& bytes)
    {
        for (qsizetype at = 0; at < bytes.size();) {
            const Moved moved = writeSocket(socket_, bytes.constData() + at, int(bytes.size() - at));
            at += moved.bytes;
            if (moved.over || (moved.bytes == 0 && !wait(true)))
                return false;
        }
        return true;
    }

    // Less than that when the proxy hangs up or is too slow.
    QByteArray read(int size)
    {
        QByteArray bytes(size, 0);
        int at = 0;
        while (at < size) {
            const Moved moved = readSocket(socket_, bytes.data() + at, size - at);
            at += moved.bytes;
            if (moved.over || (moved.bytes == 0 && !wait(false)))
                break;
        }
        return bytes.first(at);
    }

private:
    bool wait(bool toWrite)
    {
        waitForSocket(socket_, toWrite, waitMs);
        return !stop_.stop_requested() && !deadline_.hasExpired();
    }

    Socket::Handle socket_;
    QDeadlineTimer deadline_;
    std::stop_token stop_;
};

QByteArray portBytes(int port)
{
    return QByteArray(1, char(port >> 8)) + char(port);
}

QByteArray counted(const QByteArray& text)
{
    return char(text.size()) + text;
}

QString enterSocks4(Line& line, const QString& user, const QString& to, int port)
{
    const QHostAddress address(to);
    bool four = false;
    const quint32 number = address.toIPv4Address(&four);
    if (!four && !address.isNull())
        return QCoreApplication::translate("Muxora", "A SOCKS 4 proxy cannot connect to an IPv6 address.");
    QByteArray question = "\x04\x01" + portBytes(port);
    for (const int shift : {24, 16, 8, 0})
        question += char((four ? number : 1) >> shift); // 0.0.0.1: a name follows.
    question += user.toUtf8() + '\0';
    if (!four)
        question += to.toUtf8() + '\0';
    const QByteArray answer = line.write(question) ? line.read(8) : QByteArray();
    if (answer.size() < 8 || answer[0] != 0)
        return hungUp();
    return answer[1] == 0x5a ? QString() : QCoreApplication::translate("Muxora", "The proxy could not connect.");
}

QString enterSocks5(Line& line, const QString& user, const QString& password, const QString& to, int port)
{
    const QByteArray hello = user.isEmpty() ? QByteArray("\x05\x01\x00", 3) : QByteArray("\x05\x02\x00\x02", 4);
    const QByteArray method = line.write(hello) ? line.read(2) : QByteArray();
    if (method.size() < 2 || method[0] != 5)
        return hungUp();
    if (method[1] == 2 && !user.isEmpty()) {
        const QByteArray login = '\x01' + counted(user.toUtf8().left(255)) + counted(password.toUtf8().left(255));
        const QByteArray answer = line.write(login) ? line.read(2) : QByteArray();
        if (answer.size() < 2)
            return hungUp();
        if (answer[1] != 0)
            return refusedLogin();
    } else if (method[1] != 0) {
        return refusedLogin();
    }

    QByteArray question("\x05\x01\x00", 3);
    const QHostAddress address(to);
    bool four = false;
    const quint32 number = address.toIPv4Address(&four);
    if (four) {
        question += '\x01';
        for (const int shift : {24, 16, 8, 0})
            question += char(number >> shift);
    } else if (!address.isNull()) {
        const Q_IPV6ADDR six = address.toIPv6Address();
        question += '\x04' + QByteArray(reinterpret_cast<const char*>(six.c), 16);
    } else {
        question += '\x03' + counted(to.toUtf8().left(255));
    }
    const QByteArray answer = line.write(question + portBytes(port)) ? line.read(5) : QByteArray();
    if (answer.size() < 5 || answer[0] != 5)
        return hungUp();
    if (answer[1] != 0) {
        const char* reason = answer[1] == 2 ? QT_TRANSLATE_NOOP("Muxora", "The proxy does not allow this connection.")
            : answer[1] == 4 ? QT_TRANSLATE_NOOP("Muxora", "The proxy cannot reach the server.")
            : answer[1] == 5 ? QT_TRANSLATE_NOOP("Muxora", "The server refused the connection from the proxy.")
                             : QT_TRANSLATE_NOOP("Muxora", "The proxy could not connect.");
        return QCoreApplication::translate("Muxora", reason);
    }
    // The address it connects from, of which a byte is here already, and the port.
    const int left = (answer[3] == 1 ? 4 : answer[3] == 4 ? 16 : uchar(answer[4]) + 1) + 2 - 1;
    return line.read(left).size() == left ? QString() : hungUp();
}

QString enterHttp(Line& line, const QString& user, const QString& password, const QString& to, int port)
{
    const QByteArray host = ((to.contains(u':') ? u'[' + to + u']' : to) + u':' + QString::number(port)).toUtf8();
    QByteArray question = "CONNECT " + host + " HTTP/1.1\r\nHost: " + host + "\r\n";
    if (!user.isEmpty())
        question += "Proxy-Authorization: Basic " + (user + u':' + password).toUtf8().toBase64() + "\r\n";
    if (!line.write(question + "\r\n"))
        return hungUp();
    QByteArray answer;
    while (!answer.endsWith("\r\n\r\n")) {
        const QByteArray next = line.read(1);
        if (next.isEmpty() || answer.size() == mostHeader)
            return hungUp();
        answer += next;
    }
    const QByteArray status = answer.first(answer.indexOf("\r\n"));
    const int code = status.startsWith("HTTP/") ? status.split(' ').value(1).toInt() : 0;
    if (code == 407)
        return refusedLogin();
    if (code < 200 || code > 299)
        return QCoreApplication::translate("Muxora", "The proxy refused: %1").arg(QString::fromUtf8(status));
    return {};
}

} // namespace

std::optional<SshProxy> SshProxy::parse(const QString& text)
{
    const QUrl url(text, QUrl::StrictMode);
    const QString scheme = url.scheme();
    const bool known = scheme == "socks5"_L1 || scheme == "socks4"_L1 || scheme == "http"_L1;
    if (!url.isValid() || !known || url.host().isEmpty() || url.port() < 1 || !url.password().isEmpty()
        || url.path().size() > 1 || url.hasQuery() || url.hasFragment())
        return {};
    const Kind kind = scheme == "http"_L1 ? Kind::Http : scheme == "socks4"_L1 ? Kind::Socks4 : Kind::Socks5;
    return SshProxy{kind, url.host(), url.port(), url.userName()};
}

bool SshProxy::enter(Socket::Handle socket, const QString& password, const QString& to, int toPort, int timeoutSeconds,
                     const std::stop_token& stop, QString* error) const
{
    Line line(socket, timeoutSeconds, stop);
    *error = kind == Kind::Http     ? enterHttp(line, user, password, to, toPort)
           : kind == Kind::Socks4 ? enterSocks4(line, user, to, toPort)
                                  : enterSocks5(line, user, password, to, toPort);
    return error->isEmpty();
}

} // namespace muxora
