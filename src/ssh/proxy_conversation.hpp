#pragma once

#include <QByteArray>
#include <QString>

namespace muxora {

// The side of a proxy that its client talks to, up to where the client's own
// data begins: SOCKS 4, 4a and 5, and HTTP, told apart by the first byte.
class ProxyConversation {
public:
    enum class State { Listening, Asked, Failed };
    enum class Result { Connected, Unreachable, Forbidden };

    // Without a password everyone may use it.
    ProxyConversation(const QByteArray& user, const QByteArray& password) : user_(user), password_(password) {}

    // Takes from the input what belongs to the conversation, and returns what
    // to answer now. What is left once the client has asked is for the other
    // end.
    [[nodiscard]] QByteArray take(QByteArray& input);
    [[nodiscard]] State state() const { return state_; }
    // Where the client wants to go, once it has asked.
    [[nodiscard]] const QString& host() const { return host_; }
    [[nodiscard]] int port() const { return port_; }
    // The answer to that.
    [[nodiscard]] QByteArray answer(Result result) const;

private:
    enum class Kind { Unknown, Socks4, Socks5, HttpTunnel, Http };

    QByteArray takeSocks4(QByteArray& input);
    QByteArray takeSocks5(QByteArray& input);
    QByteArray takeHttp(QByteArray& input);
    bool setTarget(const QByteArray& hostAndPort, int usualPort);

    QByteArray user_;
    QByteArray password_;
    State state_ = State::Listening;
    Kind kind_ = Kind::Unknown;
    enum class Socks5Step { Greeting, Password, Request } step_ = Socks5Step::Greeting;
    QString host_;
    int port_ = 0;
};

} // namespace muxora
