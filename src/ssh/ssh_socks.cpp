#include "ssh_socks.hpp"

#include <QHostAddress>
#include <QtEndian>

namespace muxora {
namespace {

// More than any request needs.
constexpr qsizetype longest = 1024;

QByteArray five(char result)
{
    // With an address that nobody looks at.
    return QByteArray("\x05", 1) + result + QByteArray("\x00\x01\x00\x00\x00\x00\x00\x00", 8);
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

QByteArray SocksConversation::take(QByteArray& input)
{
    QByteArray reply;
    // A client may send the next part without waiting for the answer.
    for (qsizetype before = 0; state_ == State::Listening && !input.isEmpty() && input.size() != before;) {
        before = input.size();
        version_ = input.front();
        if (version_ == 4)
            reply += takeFour(input);
        else if (version_ == 5)
            reply += takeFive(input);
        else
            state_ = State::Failed;
    }
    if (state_ == State::Listening && input.size() > longest)
        state_ = State::Failed;
    return reply;
}

// 4, command, port, address, user, 0; with 4a also a name, 0, if the address
// is 0.0.0.x.
QByteArray SocksConversation::takeFour(QByteArray& input)
{
    constexpr qsizetype fixed = 8;
    const qsizetype userEnd = input.indexOf('\0', fixed);
    if (userEnd < 0)
        return {};
    qsizetype end = userEnd;
    const bool named = qFromBigEndian<quint32>(input.constData() + 4) - 1 < 255;
    if (named && (end = input.indexOf('\0', userEnd + 1)) < 0)
        return {};
    const bool connects = input.at(1) == 1;
    port_ = portAt(input, 2);
    host_ = named ? QString::fromUtf8(input.sliced(userEnd + 1, end - userEnd - 1)) : ipv4At(input, 4);
    input.remove(0, end + 1);
    state_ = connects ? State::Asked : State::Failed;
    return connects ? QByteArray() : answer(false);
}

QByteArray SocksConversation::takeFive(QByteArray& input)
{
    if (!greeted_) {
        // 5, how many ways to log in, which.
        if (input.size() < 2 || input.size() < 2 + quint8(input.at(1)))
            return {};
        const QByteArray ways = input.sliced(2, quint8(input.at(1)));
        input.remove(0, 2 + ways.size());
        greeted_ = ways.contains('\0'); // None at all.
        if (!greeted_)
            state_ = State::Failed;
        return greeted_ ? QByteArray("\x05\x00", 2) : QByteArray("\x05\xff", 2);
    }
    // 5, command, 0, kind of address, address, port.
    if (input.size() < 5)
        return {};
    constexpr qsizetype at = 4;
    const char kind = input.at(3);
    const qsizetype size = kind == 1 ? 4 : kind == 4 ? 16 : kind == 3 ? 1 + quint8(input.at(at)) : -1;
    if (size < 0 || input.at(1) != 1) {
        state_ = State::Failed;
        return five(size < 0 ? 8 : 7);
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

QByteArray SocksConversation::answer(bool connected) const
{
    if (version_ == 4)
        return QByteArray(1, '\0') + (connected ? '\x5a' : '\x5b') + QByteArray(6, '\0');
    return five(connected ? 0 : 5);
}

} // namespace muxora
