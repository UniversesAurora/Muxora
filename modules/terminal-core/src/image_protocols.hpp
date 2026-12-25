#pragma once

#include "handles.hpp"
#include "sixel_image.hpp"

#include <terminal_core/terminal.hpp>

#include <functional>
#include <optional>

namespace terminal_core::detail {

// Sixel and iTerm2 images, which the core leaves out. Takes their sequences
// out of the output and gives the core the pictures as Kitty images instead.
class ImageProtocols {
public:
    using Answer = std::function<void(QByteArrayView)>;

    explicit ImageProtocols(qsizetype maximumBytes)
        : maximumBytes_(maximumBytes)
    {
    }

    void write(GhosttyTerminal terminal, const Size& size, const Answer& answer, QByteArrayView bytes);

private:
    enum class String : quint8 { None, Sixel, Item };

    // A file in iTerm2's protocol: "name=value;…" and its content in Base64.
    struct File {
        QByteArray options;
        QByteArray content;
    };

    struct Sequence;
    static Sequence sequenceAt(QByteArrayView text);

    // How much of the text belongs to the string, or stays for later.
    qsizetype readString(QByteArrayView text);
    void follow(const Sequence& sequence);
    void begin(const Sequence& sequence);
    void finishString();
    void finishItem();
    void show(const File& file);
    // At the cursor, which then is in the last row of the image, or stays.
    enum class Cursor : quint8 { Stays, Below, Right };
    void place(const Image& image, Cursor cursor);
    void placeAtOrigin(const Image& image);
    void answerGraphics(QByteArrayView parameters);

    qsizetype maximumBytes_;
    QByteArray held_; // The beginning of a sequence whose rest has not arrived.
    String string_ = String::None;
    std::optional<SixelImage> sixel_;
    QByteArray item_;
    bool itemTooLong_ = false;
    std::optional<File> file_; // One that arrives in parts.
    bool drawsAtOrigin_ = false;  // Mode 80
    bool staysAtRight_ = false;   // Mode 8452

    // While write() runs.
    GhosttyTerminal terminal_ = nullptr;
    Size size_;
    const Answer* answer_ = nullptr;
};

[[nodiscard]] ImageDecoder imageDecoder();

} // namespace terminal_core::detail
