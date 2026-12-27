#include "file_icon_provider.hpp"

#include "file_icon.hpp"
#include "workspace_host/file_icon_url.hpp"

#include <QImage>
#include <QMetaObject>
#include <QQmlEngine>
#include <QThread>
#include <algorithm>
#include <atomic>
#include <utility>

namespace muxora {
namespace {

constexpr int defaultPixels = 16;
constexpr int maxPixels = 512;

class FileIconResponse final : public QQuickImageResponse {
public:
    FileIconResponse(FileIconRequest request, int pixels)
        : request_(std::move(request)), pixels_(pixels)
    {
    }

    [[nodiscard]] QQuickTextureFactory* textureFactory() const override
    {
        return QQuickTextureFactory::textureFactoryForImage(image_);
    }

    void cancel() override
    {
        cancelled_.store(true, std::memory_order_relaxed);
    }

    void run()
    {
        if (!cancelled_.load(std::memory_order_relaxed)) {
            switch (request_.kind) {
            case FileIconRequest::Kind::Extension:
                image_ = fileIconForExtension(request_.value, pixels_);
                break;
            case FileIconRequest::Kind::LocalFile:
                image_ = fileIconForLocalFile(request_.value, pixels_);
                break;
            case FileIconRequest::Kind::Thumbnail:
                image_ = fileThumbnailForLocalFile(request_.value, pixels_);
                break;
            }
        }
        // Emit on the response's thread so callers connecting right after
        // requestImageResponse() cannot miss an immediate completion.
        QMetaObject::invokeMethod(this, &QQuickImageResponse::finished, Qt::QueuedConnection);
    }

private:
    FileIconRequest request_;
    int pixels_;
    QImage image_;
    std::atomic<bool> cancelled_ = false;
};

} // namespace

void FileIconProvider::addTo(QQmlEngine& engine)
{
    const auto name = QStringLiteral("file-icons");
    if (!engine.imageProvider(name))
        engine.addImageProvider(name, new FileIconProvider);
}

FileIconProvider::FileIconProvider()
{
    // Its own, so that slow shares do not hold up what else runs in the global one.
    pool_.setMaxThreadCount(std::clamp(QThread::idealThreadCount(), 2, 4));
}

FileIconProvider::~FileIconProvider()
{
    pool_.waitForDone();
}

QQuickImageResponse* FileIconProvider::requestImageResponse(const QString& id, const QSize& requestedSize)
{
    const int raw = std::max(requestedSize.width(), requestedSize.height());
    const int pixels = raw > 0 ? std::clamp(raw, 1, maxPixels) : defaultPixels;
    auto* response = new FileIconResponse(parseFileIconId(id), pixels);
    pool_.start([response] { response->run(); });
    return response;
}

} // namespace muxora
