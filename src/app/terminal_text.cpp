#include "terminal_text.hpp"

#include "terminal/text_conversion.hpp"

#include <QCoreApplication>

using namespace Qt::StringLiterals;

namespace muxora::terminal_text {

using namespace window_system;

namespace {

const auto received = u"terminal.outputNewline"_s;
const auto backspace = u"terminal.backspaceSends"_s;
const auto linePause = u"terminal.linePauseMs"_s;
// The values of the settings.
const auto lineFeed = u"lf"_s, carriageReturn = u"cr"_s, both = u"crlf"_s, controlH = u"ctrlH"_s;

} // namespace

void declareSettings(SettingsRegistry& settings)
{
    using Kind = SettingDefinition::Kind;
    const auto category = u"terminal/remote"_s;
    settings.addCategory({.id = category, .title = QCoreApplication::translate("Muxora", "Servers and devices")});
    QVector<SettingDefinition::Choice> encodings;
    for (const QByteArray& name : TextConversion::encodings())
        encodings.append({name == "GB18030" ? u"GB18030 (GBK, GB2312)"_s : QString::fromLatin1(name), QString::fromLatin1(name)});
    settings.add({.category = category,
                  .id = encoding,
                  .title = QCoreApplication::translate("Muxora", "Encoding of text"),
                  .description = QCoreApplication::translate("Muxora", "Of servers and devices that do not use UTF-8. Programs on this computer always do."),
                  .kind = Kind::Choice,
                  .defaultValue = u"UTF-8"_s,
                  .choices = encodings,
                  .perContent = true});
    settings.add({.category = category,
                  .id = enterSends,
                  .title = QCoreApplication::translate("Muxora", "Enter sends"),
                  .kind = Kind::Choice,
                  .defaultValue = carriageReturn,
                  .choices = {{QCoreApplication::translate("Muxora", "Return (CR)"), carriageReturn},
                              {QCoreApplication::translate("Muxora", "Line feed (LF)"), lineFeed},
                              {QCoreApplication::translate("Muxora", "Both (CR LF)"), both}},
                  .perContent = true});
    settings.add({.category = category,
                  .id = backspace,
                  .title = QCoreApplication::translate("Muxora", "Backspace sends"),
                  .description = QCoreApplication::translate("Muxora", "Change it where Backspace writes ^? or ^H instead of deleting."),
                  .kind = Kind::Choice,
                  .defaultValue = u"del"_s,
                  .choices = {{u"DEL (^?)"_s, u"del"_s}, {u"BS (^H)"_s, controlH}},
                  .perContent = true});
    settings.add({.category = category,
                  .id = received,
                  .title = QCoreApplication::translate("Muxora", "Lines of the output end with"),
                  .description = QCoreApplication::translate("Muxora", "Change it when lines start further and further to the right, or all are written over one another."),
                  .kind = Kind::Choice,
                  .defaultValue = both,
                  .choices = {{QCoreApplication::translate("Muxora", "Return and line feed (CR LF)"), both},
                              {QCoreApplication::translate("Muxora", "Only line feed (LF)"), lineFeed},
                              {QCoreApplication::translate("Muxora", "Only return (CR)"), carriageReturn}},
                  .perContent = true});
    settings.add({.category = category,
                  .id = localEcho,
                  .title = QCoreApplication::translate("Muxora", "Show what is typed"),
                  .description = QCoreApplication::translate("Muxora", "For serial ports and raw TCP connections whose other side does not send it back. With SSH and Telnet, the server does."),
                  .defaultValue = false,
                  .perContent = true});
    settings.add({.category = category,
                  .id = linePause,
                  .title = QCoreApplication::translate("Muxora", "Pause after each line sent"),
                  .description = QCoreApplication::translate("Muxora", "For Telnet, raw TCP and serial devices that lose part of what is pasted, as they cannot take it so fast."),
                  .kind = Kind::Integer,
                  .defaultValue = 0,
                  .minimum = 0,
                  .maximum = 10000,
                  .suffix = u" ms"_s,
                  .perContent = true});
}

TextOptions options(const SettingsRegistry& settings, const QJsonObject& own)
{
    const auto text = [&](const QString& id) { return settings.value(id, own).toString(); };
    const auto newlineOf = [&] {
        const QString value = text(enterSends);
        return value == lineFeed ? TextOptions::Newline::LineFeed : value == both ? TextOptions::Newline::Both : TextOptions::Newline::Return;
    };
    const auto receivedOf = [&] {
        const QString value = text(received);
        return value == lineFeed ? TextOptions::Received::LineFeedOnly
            : value == carriageReturn ? TextOptions::Received::ReturnOnly : TextOptions::Received::AsItIs;
    };
    return {.encoding = text(encoding).toLatin1(),
            .enter = newlineOf(),
            .received = receivedOf(),
            .backspaceIsControlH = text(backspace) == controlH,
            .localEcho = settings.value(localEcho, own).toBool(),
            .linePause = std::chrono::milliseconds(settings.value(linePause, own).toInt())};
}

} // namespace muxora::terminal_text
