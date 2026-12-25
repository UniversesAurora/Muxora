#pragma once

#include "terminal/text_options.hpp"

#include <QByteArrayView>
#include <QList>
#include <QStringConverter>

namespace muxora {

// Between a terminal and what the other side takes for text, in one direction
// each. Bytes may be cut anywhere.
class TextConversion {
public:
    // Of those that are used with terminals.
    [[nodiscard]] static const QList<QByteArray>& encodings();

    // Forgets what has come of a character. Keeps to UTF-8 where the system
    // does not know the encoding.
    void setOptions(const TextOptions& options);
    [[nodiscard]] const TextOptions& options() const { return options_; }
    // Has the output of the other side shown as bytes and not as text.
    void setShowsBytes(bool shows);
    [[nodiscard]] bool showsBytes() const { return showsBytes_; }

    // Output of the other side, for the terminal; `buffer` holds what is not
    // the same.
    [[nodiscard]] QByteArrayView shown(QByteArrayView bytes, QByteArray& buffer);
    // What the terminal has for the other side.
    [[nodiscard]] QByteArrayView sent(QByteArrayView bytes, QByteArray& buffer);

private:
    TextOptions options_;
    bool isUtf8_ = true;
    QStringDecoder decoder_;
    QStringEncoder encoder_;
    bool afterReturn_ = false;
    bool showsBytes_ = false;
};

} // namespace muxora
