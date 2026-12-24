#include <terminal_view/png.hpp>

#include <QImage>

namespace terminal_view {

std::optional<terminal_core::Image> decodePng(QByteArrayView file)
{
    // Qt refuses those that would take too much memory before it takes any.
    const QImage image = QImage::fromData(file, "PNG").convertToFormat(QImage::Format_RGBA8888);
    if (image.isNull())
        return std::nullopt;
    return terminal_core::Image{image.size(), true, QByteArray(reinterpret_cast<const char*>(image.constBits()), image.sizeInBytes())};
}

} // namespace terminal_view
