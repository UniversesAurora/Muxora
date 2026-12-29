#pragma once

#include <QChar>
#include <QString>
#include <QStringView>
#include <algorithm>

namespace muxora::shell_quote {

[[nodiscard]] inline bool isPosixSpecial(QChar ch) noexcept
{
    if (ch.isSpace())
        return true;
    switch (ch.unicode()) {
    case u'"':
    case u'\'':
    case u'\\':
    case u'$':
    case u'`':
    case u'&':
    case u'|':
    case u';':
    case u'<':
    case u'>':
    case u'(':
    case u')':
    case u'*':
    case u'?':
    case u'[':
    case u']':
    case u'{':
    case u'}':
    case u'!':
    case u'#':
    case u'~':
        return true;
    default:
        return false;
    }
}

[[nodiscard]] inline bool needsPowerShellQuotes(QStringView text) noexcept
{
    return std::ranges::any_of(text, [](QChar ch) {
        return ch.isSpace() || QStringView(u"'\"`$&|;<>()[]{}#,").contains(ch);
    });
}

[[nodiscard]] inline bool needsCmdQuotes(QStringView text) noexcept
{
    return std::ranges::any_of(text, [](QChar ch) {
        return ch.isSpace() || QStringView(u"&|^<>()%;,=!").contains(ch);
    });
}

[[nodiscard]] inline QString quotePosix(QStringView text)
{
    if (!text.isEmpty() && std::ranges::none_of(text, isPosixSpecial))
        return text.toString();
    QString quoted;
    quoted.reserve(text.size() + 2);
    quoted.append(u'\'');
    for (const QChar ch : text) {
        if (ch == u'\'')
            quoted.append(u"'\\''");
        else
            quoted.append(ch);
    }
    quoted.append(u'\'');
    return quoted;
}

[[nodiscard]] inline QString quotePowerShell(QStringView text)
{
    if (!text.isEmpty() && !needsPowerShellQuotes(text))
        return text.toString();
    QString quoted;
    quoted.reserve(text.size() + 2);
    quoted.append(u'\'');
    for (const QChar ch : text) {
        if (ch == u'\'')
            quoted.append(u"''");
        else
            quoted.append(ch);
    }
    quoted.append(u'\'');
    return quoted;
}

[[nodiscard]] inline QString quoteCmd(QStringView text)
{
    if (!text.isEmpty() && !needsCmdQuotes(text))
        return text.toString();
    return u'"' + text.toString() + u'"';
}

} // namespace muxora::shell_quote
