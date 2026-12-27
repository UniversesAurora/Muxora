#pragma once

#include <QQuickAsyncImageProvider>
#include <QThreadPool>

namespace muxora {

// Serves system file icons for "image://file-icons/..." off the GUI thread so
// slow shell lookups (network shares, antivirus) do not stall scrolling.
class FileIconProvider final : public QQuickAsyncImageProvider {
public:
    FileIconProvider();
    ~FileIconProvider() override;

    QQuickImageResponse* requestImageResponse(const QString& id, const QSize& requestedSize) override;

private:
    QThreadPool pool_;
};

} // namespace muxora
