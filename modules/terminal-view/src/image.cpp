#include <terminal_view/image.hpp>

#include <QBuffer>
#include <QImageReader>

namespace terminal_view {

std::optional<terminal_core::Image> decodeImage(QByteArrayView file, const std::function<QSize(QSize)>& sizeFor)
{
    QByteArray bytes = QByteArray::fromRawData(file.data(), file.size());
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true); // As photos say how they were held.
    // Qt refuses those that would take too much memory before it takes any.
    QImage image = reader.read();
    if (image.isNull())
        return std::nullopt;
    const QSize size = sizeFor(image.size());
    if (size.isEmpty())
        return std::nullopt;
    if (size != image.size())
        image = image.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    image.convertTo(QImage::Format_RGBA8888);
    return terminal_core::Image{image.size(), true, QByteArray(reinterpret_cast<const char*>(image.constBits()), image.sizeInBytes())};
}

} // namespace terminal_view
