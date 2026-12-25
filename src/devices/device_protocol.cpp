#include "device_protocol.hpp"

namespace muxora {
namespace {

// How long the key or character is that the text begins with; 0 when more of
// it has to come.
qsizetype lengthOfFirst(QStringView text)
{
    if (text.front().isHighSurrogate())
        return text.size() < 2 ? 0 : 2;
    if (text.front() != u'\x1b')
        return 1;
    if (text.size() < 2)
        return 1; // The key Esc itself, which comes alone.
    if (text[1] != u'[' && text[1] != u'O')
        return 2;
    for (qsizetype i = 2; i < text.size(); ++i) {
        if (text[i] >= u'\x40' && text[i] <= u'\x7e')
            return i + 1;
    }
    return 0;
}

} // namespace

DeviceProtocol::Step DeviceProtocol::received(QByteArrayView bytes)
{
    return {.shown = bytes.toByteArray()};
}

DeviceProtocol::Step DeviceProtocol::typed(QByteArrayView bytes)
{
    Step step{.sent = bytes.toByteArray()};
    if (!echo_)
        return step;
    for (const char32_t character : characters(bytes)) {
        if (character == U'\r' || character == U'\n')
            step.shown += "\r\n";
        else if (!isControl(character))
            step.shown += encoded(QString::fromUcs4(&character, 1));
    }
    return step;
}

void DeviceProtocol::setText(const TextOptions& options)
{
    echo_ = options.localEcho;
    decoder_ = QStringDecoder(options.encoding);
    encoder_ = QStringEncoder(options.encoding);
    if (!decoder_.isValid() || !encoder_.isValid()) {
        decoder_ = QStringDecoder(QStringDecoder::Utf8);
        encoder_ = QStringEncoder(QStringEncoder::Utf8);
    }
}

QList<char32_t> DeviceProtocol::characters(QByteArrayView bytes)
{
    rest_ += decoder_.decode(bytes);
    QList<char32_t> result;
    qsizetype done = 0;
    while (done < rest_.size()) {
        const QStringView left = QStringView(rest_).sliced(done);
        const qsizetype length = lengthOfFirst(left);
        if (length == 0)
            break;
        done += length;
        if (left.front() == u'\x1b')
            continue;
        const char32_t character = left.first(length).toUcs4().front();
        const bool after = std::exchange(afterReturn_, character == U'\r');
        if (character != U'\n' || !after)
            result << character;
    }
    rest_.remove(0, done);
    return result;
}

QByteArray DeviceProtocol::encoded(const QString& text)
{
    return encoder_.encode(text);
}

} // namespace muxora
