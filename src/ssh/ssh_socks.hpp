#pragma once

#include <QByteArray>
#include <QString>

namespace muxora {

// The server's side of SOCKS 4, 4a and 5, up to where the client's own data
// begins. Without passwords: it is for programs that can reach the port.
class SocksConversation {
public:
    enum class State { Listening, Asked, Failed };

    // Takes from the input what belongs to the conversation, and returns what
    // to answer now.
    [[nodiscard]] QByteArray take(QByteArray& input);
    [[nodiscard]] State state() const { return state_; }
    // Where the client wants to go, once it has asked.
    [[nodiscard]] const QString& host() const { return host_; }
    [[nodiscard]] int port() const { return port_; }
    // The answer to that.
    [[nodiscard]] QByteArray answer(bool connected) const;

private:
    QByteArray takeFour(QByteArray& input);
    QByteArray takeFive(QByteArray& input);

    State state_ = State::Listening;
    bool greeted_ = false; // Of SOCKS 5.
    char version_ = 0;
    QString host_;
    int port_ = 0;
};

} // namespace muxora
