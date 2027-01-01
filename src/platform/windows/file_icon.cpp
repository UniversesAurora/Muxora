#include "app/file_icon.hpp"

#include "workspace_host/file_icon_url.hpp"

#include <qt_windows.h>
#include <commctrl.h>
#include <commoncontrols.h>
#include <objbase.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <QDir>
#include <algorithm>
#include <array>

using namespace Qt::StringLiterals;
using Microsoft::WRL::ComPtr;

namespace muxora {
namespace {

struct ComScope {
    bool active = false;

    ComScope()
    {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        active = SUCCEEDED(hr);
    }
    ~ComScope()
    {
        if (active)
            CoUninitialize();
    }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;
};

struct ShellTier {
    int id = 0;
    int width = 0;
};

// Queries the actual image-list dimensions so DPI-scaled tiers (where
// SHIL_LARGE at 200% DPI exceeds SHIL_EXTRALARGE) are ordered accurately.
std::array<ShellTier, 4> shellTiers()
{
    std::array<ShellTier, 4> tiers = {{{SHIL_SMALL, 16}, {SHIL_LARGE, 32}, {SHIL_EXTRALARGE, 48}, {SHIL_JUMBO, 256}}};
    for (ShellTier& tier : tiers) {
        ComPtr<IImageList> list;
        if (SUCCEEDED(SHGetImageList(tier.id, IID_PPV_ARGS(list.ReleaseAndGetAddressOf()))) && list) {
            int cx = 0;
            int cy = 0;
            if (SUCCEEDED(list->GetIconSize(&cx, &cy)) && cx > 0)
                tier.width = cx;
        }
    }
    std::ranges::stable_sort(tiers, {}, &ShellTier::width);
    return tiers;
}

// Windows stamps icons that lack a 256px bitmap into the top-left corner of
// the SHIL_JUMBO slot, leaving transparent padding on the right and bottom.
QImage trimJumboPadding(const QImage& image)
{
    if (image.width() <= 64 || image.height() <= 64)
        return image;
    const QImage rgba = image.format() == QImage::Format_ARGB32_Premultiplied || image.format() == QImage::Format_ARGB32
        ? image : image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    int maxX = -1;
    int maxY = -1;
    for (int y = 0; y < rgba.height(); ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(rgba.constScanLine(y));
        for (int x = 0; x < rgba.width(); ++x) {
            if (qAlpha(row[x]) != 0) {
                if (x >= 64 || y >= 64)
                    return image;
                maxX = std::max(maxX, x);
                maxY = std::max(maxY, y);
            }
        }
    }
    if (maxX < 0)
        return {};
    for (const int slot : {16, 32, 48, 64}) {
        if (maxX < slot && maxY < slot)
            return image.copy(0, 0, slot, slot);
    }
    return image;
}

QImage imageFromShellList(int listId, int iconIndex)
{
    ComPtr<IImageList> list;
    if (FAILED(SHGetImageList(listId, IID_PPV_ARGS(list.ReleaseAndGetAddressOf()))) || !list)
        return {};
    HICON hicon = nullptr;
    if (FAILED(list->GetIcon(iconIndex, ILD_TRANSPARENT, &hicon)) || !hicon)
        return {};
    QImage image = QImage::fromHICON(hicon);
    DestroyIcon(hicon);
    if (listId == SHIL_JUMBO)
        image = trimJumboPadding(image);
    return image;
}

QImage imageForIndex(int iconIndex, int pixels)
{
    if (iconIndex < 0)
        return {};
    const std::array<ShellTier, 4> tiers = shellTiers();
    qsizetype chosen = qsizetype(tiers.size()) - 1;
    for (qsizetype i = 0; i < qsizetype(tiers.size()); ++i) {
        if (tiers[size_t(i)].width >= pixels) {
            chosen = i;
            break;
        }
    }
    QImage image;
    for (qsizetype i = chosen; i >= 0 && image.isNull(); --i)
        image = imageFromShellList(tiers[size_t(i)].id, iconIndex);
    if (image.isNull()) {
        for (qsizetype i = chosen + 1; i < qsizetype(tiers.size()) && image.isNull(); ++i)
            image = imageFromShellList(tiers[size_t(i)].id, iconIndex);
    }
    if (!image.isNull() && (image.width() > pixels || image.height() > pixels))
        image = image.scaled(pixels, pixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return image;
}

// The index of the icon in the image lists of the system, or -1.
int iconIndex(const QString& path, DWORD attributes, UINT flags)
{
    // Threads that are the first to ask at the same time get wrong icons or
    // none: the lists are not made safely. So one of them has them made before.
    [[maybe_unused]] static const bool made = [] {
        ComPtr<IImageList> list;
        return SUCCEEDED(SHGetImageList(SHIL_SMALL, IID_PPV_ARGS(list.ReleaseAndGetAddressOf())));
    }();
    SHFILEINFOW info{};
    return SHGetFileInfoW(reinterpret_cast<const wchar_t*>(path.utf16()), attributes, &info, sizeof(info), SHGFI_SYSICONINDEX | flags)
        ? info.iIcon : -1;
}

QImage fetchByExtension(const QString& extension, int pixels)
{
    // A synthetic single-segment name keeps SHGetFileInfoW off the disk and
    // prevents ".", "..", drive letters or DOS device names from matching.
    const QString synthetic = extension.isEmpty() ? u"x"_s : u"x."_s + extension;
    return imageForIndex(iconIndex(synthetic, FILE_ATTRIBUTE_NORMAL, SHGFI_USEFILEATTRIBUTES), pixels);
}

QImage fetchForLocalFile(const QString& localPath, int pixels)
{
    const QString native = QDir::toNativeSeparators(localPath);
    if (!native.isEmpty()) {
        if (QImage image = imageForIndex(iconIndex(native, 0, 0), pixels); !image.isNull())
            return image;
    }
    return fetchByExtension(fileIconExtension(localPath), pixels);
}

QImage imageFromBitmap(HBITMAP bitmap)
{
    BITMAP info{};
    if (!GetObjectW(bitmap, sizeof(info), &info) || info.bmWidth <= 0 || info.bmHeight <= 0)
        return {};
    BITMAPINFOHEADER header{};
    header.biSize = sizeof(header);
    header.biWidth = info.bmWidth;
    header.biHeight = -info.bmHeight; // top-down
    header.biPlanes = 1;
    header.biBitCount = 32;
    header.biCompression = BI_RGB;
    QImage image(info.bmWidth, info.bmHeight, QImage::Format_ARGB32_Premultiplied);
    HDC dc = GetDC(nullptr);
    if (!dc)
        return {};
    const int lines = GetDIBits(dc, bitmap, 0, UINT(info.bmHeight), image.bits(),
                                reinterpret_cast<BITMAPINFO*>(&header), DIB_RGB_COLORS);
    ReleaseDC(nullptr, dc);
    if (lines == 0)
        return {};
    // Shell thumbnail handlers return either premultiplied alpha (e.g. PNGs) or
    // all-zero alpha bytes (e.g. JPEGs); treat all-zero alpha as opaque.
    bool hasAlpha = false;
    for (int y = 0; y < image.height() && !hasAlpha; ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(row[x]) != 0) {
                hasAlpha = true;
                break;
            }
        }
    }
    if (!hasAlpha)
        image.reinterpretAsFormat(QImage::Format_RGB32);
    return image;
}

} // namespace

QImage fileIconForExtension(const QString& extension, int pixels)
{
    Q_ASSERT(pixels > 0);
    Q_ASSERT(!extension.contains(u'/') && !extension.contains(u'\\') && !extension.contains(u'.'));
    const ComScope com;
    return fetchByExtension(extension, pixels);
}

QImage fileIconForLocalFile(const QString& localPath, int pixels)
{
    Q_ASSERT(pixels > 0);
    const ComScope com;
    return fetchForLocalFile(localPath, pixels);
}

QImage fileThumbnailForLocalFile(const QString& localPath, int pixels)
{
    Q_ASSERT(pixels > 0);
    const ComScope com;
    const QString native = QDir::toNativeSeparators(localPath);
    if (!native.isEmpty()) {
        ComPtr<IShellItemImageFactory> factory;
        if (SUCCEEDED(SHCreateItemFromParsingName(reinterpret_cast<const wchar_t*>(native.utf16()), nullptr,
                                                  IID_PPV_ARGS(factory.ReleaseAndGetAddressOf())))
            && factory) {
            HBITMAP bitmap = nullptr;
            if (SUCCEEDED(factory->GetImage(SIZE{pixels, pixels}, SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK, &bitmap)) && bitmap) {
                QImage image = imageFromBitmap(bitmap);
                DeleteObject(bitmap);
                if (!image.isNull()) {
                    if (image.width() > pixels || image.height() > pixels)
                        image = image.scaled(pixels, pixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                    return image;
                }
            }
        }
    }
    return fetchForLocalFile(localPath, pixels);
}

} // namespace muxora
