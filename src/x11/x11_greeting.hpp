#pragma once

#include <QByteArray>
#include <QString>

// What an X11 program sends first, which names the cookie that lets it in.
namespace muxora::x11_greeting {

constexpr auto protocol = "MIT-MAGIC-COOKIE-1";
constexpr int cookieSize = 16;

enum class Check { Incomplete, Right, Wrong };
// Of the bytes so far, whether they name this cookie. Wrong is known early, so
// there is never much to keep.
[[nodiscard]] Check check(const QByteArray& bytes, const QByteArray& cookie);
// Right ones with another cookie, or with none if that is empty.
[[nodiscard]] QByteArray withCookie(const QByteArray& bytes, const QByteArray& cookie);
// The answer that makes the program show why it does not get in.
[[nodiscard]] QByteArray refusal(const QByteArray& bytes, const QString& reason);

} // namespace muxora::x11_greeting
