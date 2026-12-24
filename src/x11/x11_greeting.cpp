#include "x11_greeting.hpp"

#include <QtEndian>

namespace muxora::x11_greeting {
namespace {

// The byte order, versions, and lengths of the name and of the cookie. Then
// come these two, each filled up to a multiple of four.
constexpr int headerSize = 12;
constexpr int nameSizeAt = 6;
constexpr int cookieSizeAt = 8;

bool bigEndian(const QByteArray& bytes) { return bytes.at(0) == 'B'; }

int number(const QByteArray& bytes, int at)
{
    return bigEndian(bytes) ? qFromBigEndian<quint16>(bytes.constData() + at) : qFromLittleEndian<quint16>(bytes.constData() + at);
}

void setNumber(QByteArray& bytes, int at, int value, bool big)
{
    big ? qToBigEndian(quint16(value), bytes.data() + at) : qToLittleEndian(quint16(value), bytes.data() + at);
}

QByteArray filledUp(const QByteArray& bytes) { return bytes.leftJustified((bytes.size() + 3) / 4 * 4, '\0'); }

} // namespace

Check check(const QByteArray& bytes, const QByteArray& cookie)
{
    if (bytes.isEmpty())
        return Check::Incomplete;
    if (bytes.at(0) != 'B' && bytes.at(0) != 'l')
        return Check::Wrong;
    if (bytes.size() < headerSize)
        return Check::Incomplete;
    if (number(bytes, nameSizeAt) != int(qstrlen(protocol)) || number(bytes, cookieSizeAt) != cookie.size())
        return Check::Wrong;
    const QByteArray expected = filledUp(protocol);
    if (bytes.size() < headerSize + expected.size() + filledUp(cookie).size())
        return Check::Incomplete;
    // Takes as long for each wrong cookie, so that it cannot be guessed bit by bit.
    int different = bytes.sliced(headerSize, qstrlen(protocol)) != protocol;
    for (qsizetype i = 0; i < cookie.size(); ++i)
        different |= bytes.at(headerSize + expected.size() + i) ^ cookie.at(i);
    return different ? Check::Wrong : Check::Right;
}

QByteArray withCookie(const QByteArray& bytes, const QByteArray& cookie)
{
    const QByteArray name = cookie.isEmpty() ? QByteArray() : QByteArray(protocol);
    QByteArray header = bytes.first(headerSize);
    setNumber(header, nameSizeAt, int(name.size()), bigEndian(bytes));
    setNumber(header, cookieSizeAt, int(cookie.size()), bigEndian(bytes));
    return header + filledUp(name) + filledUp(cookie) + bytes.sliced(headerSize + filledUp(protocol).size() + cookieSize);
}

QByteArray refusal(const QByteArray& bytes, const QString& reason)
{
    const QByteArray text = reason.toUtf8().first(std::min<qsizetype>(reason.toUtf8().size(), 255));
    const QByteArray filled = filledUp(text);
    QByteArray answer(8, '\0'); // The first one says no.
    answer[1] = char(text.size());
    answer.replace(2, 4, bytes.sliced(2, 4)); // The versions.
    setNumber(answer, 6, int(filled.size() / 4), bigEndian(bytes));
    return answer + filled;
}

} // namespace muxora::x11_greeting
