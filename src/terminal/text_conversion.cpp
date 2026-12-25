#include "text_conversion.hpp"

#include <algorithm>

namespace muxora {
namespace {

constexpr qsizetype bytesInRow = 16;

QByteArray inHex(QByteArrayView bytes)
{
    QByteArray rows;
    for (qsizetype start = 0; start < bytes.size(); start += bytesInRow) {
        const QByteArrayView row = bytes.sliced(start, std::min(bytesInRow, bytes.size() - start));
        rows += row.toByteArray().toHex(' ').leftJustified(bytesInRow * 3 + 1, ' ');
        for (const char byte : row)
            rows += byte >= 0x20 && byte < 0x7f ? byte : '.';
        rows += "\r\n";
    }
    return rows;
}

} // namespace

const QList<QByteArray>& TextConversion::encodings()
{
    static const QList<QByteArray> names{"UTF-8", "GB18030", "Big5", "Shift_JIS", "EUC-JP", "EUC-KR", "ISO-8859-1", "ISO-8859-2", "ISO-8859-15",
                                         "windows-1250", "windows-1251", "windows-1252", "windows-1254", "KOI8-R", "IBM437", "IBM850", "IBM866"};
    return names;
}

void TextConversion::setOptions(const TextOptions& options)
{
    options_ = options;
    decoder_ = QStringDecoder(options.encoding);
    encoder_ = QStringEncoder(options.encoding, QStringConverter::Flag::Stateless);
    isUtf8_ = !decoder_.isValid() || !encoder_.isValid() || options.encoding == "UTF-8";
    afterReturn_ = false;
}

void TextConversion::setShowsBytes(bool shows)
{
    showsBytes_ = shows;
}

QByteArrayView TextConversion::shown(QByteArrayView bytes, QByteArray& buffer)
{
    using Received = TextOptions::Received;
    if (showsBytes_) {
        buffer = inHex(bytes);
        return buffer;
    }
    if (!isUtf8_) {
        const QString text = decoder_.decode(bytes);
        buffer = text.toUtf8();
        bytes = buffer;
    }
    if (options_.received == Received::AsItIs)
        return bytes;
    QByteArray lines;
    lines.reserve(bytes.size() + bytes.size() / 16);
    for (const char byte : bytes) {
        const bool after = std::exchange(afterReturn_, byte == '\r');
        if (byte == '\n' && after) {
            if (options_.received == Received::LineFeedOnly)
                lines += '\n'; // Else it is there already.
        } else if (byte == '\n' && options_.received == Received::LineFeedOnly) {
            lines += "\r\n";
        } else if (byte == '\r' && options_.received == Received::ReturnOnly) {
            lines += "\r\n";
        } else {
            lines += byte;
        }
    }
    buffer = std::move(lines);
    return buffer;
}

QByteArrayView TextConversion::sent(QByteArrayView bytes, QByteArray& buffer)
{
    using Newline = TextOptions::Newline;
    const bool other = (options_.enter != Newline::Return && bytes.contains('\r')) || (options_.backspaceIsControlH && bytes.contains('\x7f'));
    if (isUtf8_ && !other)
        return bytes;
    QByteArray text = bytes.toByteArray();
    if (options_.enter != Newline::Return)
        text.replace('\r', options_.enter == Newline::Both ? "\r\n" : "\n");
    if (options_.backspaceIsControlH)
        text.replace('\x7f', '\b');
    buffer = isUtf8_ ? text : QByteArray(encoder_.encode(QString::fromUtf8(text)));
    return buffer;
}

} // namespace muxora
