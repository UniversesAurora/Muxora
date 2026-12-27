#include "file_icon_url.hpp"

#include <algorithm>
#include <array>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

constexpr qsizetype maxExtensionLength = 64;

bool isValidExtension(QStringView extension)
{
    if (extension.isEmpty() || extension.size() > maxExtensionLength
        || extension.trimmed().isEmpty() || extension.endsWith(u' '))
        return false;
    for (const QChar c : extension) {
        const char16_t u = c.unicode();
        if (u < 0x20 || u == 0x7F)
            return false;
        switch (u) {
        case u'<':
        case u'>':
        case u':':
        case u'"':
        case u'/':
        case u'\\':
        case u'|':
        case u'?':
        case u'*':
        case u'.':
            return false;
        default:
            break;
        }
    }
    return true;
}

} // namespace

QString fileIconExtension(QStringView name)
{
    const qsizetype slash = std::max(name.lastIndexOf(u'/'), name.lastIndexOf(u'\\'));
    const QStringView base = slash >= 0 ? name.sliced(slash + 1) : name;
    const qsizetype dot = base.lastIndexOf(u'.');
    if (dot <= 0 || dot + 1 >= base.size())
        return {};
    if (std::ranges::all_of(base.first(dot), [](QChar c) { return c == u'.'; }))
        return {};
    const QStringView extension = base.sliced(dot + 1);
    if (!isValidExtension(extension))
        return {};
    return extension.toString().toLower();
}

bool hasOwnFileIcon(QStringView extension)
{
    static constexpr std::array<QLatin1StringView, 13> own = {
        "exe"_L1, "lnk"_L1, "ico"_L1, "cur"_L1, "ani"_L1, "url"_L1,
        "msi"_L1, "scr"_L1, "cpl"_L1, "pif"_L1, "job"_L1, "msc"_L1, "appref-ms"_L1,
    };
    return std::ranges::any_of(own, [extension](QLatin1StringView candidate) {
        return extension.compare(candidate, Qt::CaseInsensitive) == 0;
    });
}

QUrl fileIconUrl(const QString& name, const QString& localPath)
{
    const QString extension = fileIconExtension(name);
    if (!localPath.isEmpty() && hasOwnFileIcon(extension))
        return QUrl::fromEncoded("image://file-icons/file/"_ba + QUrl::toPercentEncoding(localPath));
    return QUrl::fromEncoded("image://file-icons/ext/"_ba + QUrl::toPercentEncoding(extension));
}

QUrl fileThumbnailUrl(const QString& name, const QString& localPath, qint64 modified)
{
    if (!localPath.isEmpty()) {
        return QUrl::fromEncoded("image://file-icons/thumb/"_ba + QByteArray::number(modified)
                                 + '/' + QUrl::toPercentEncoding(localPath));
    }
    return fileIconUrl(name, {});
}

FileIconRequest parseFileIconId(const QString& id)
{
    if (id.startsWith(u"thumb/"_s)) {
        const qsizetype slash = id.indexOf(u'/', 6);
        if (slash > 6) {
            const QString path = QUrl::fromPercentEncoding(id.sliced(slash + 1).toUtf8());
            if (!path.isEmpty())
                return {.kind = FileIconRequest::Kind::Thumbnail, .value = path};
        }
        return {};
    }
    if (id.startsWith(u"file/"_s)) {
        const QString path = QUrl::fromPercentEncoding(id.sliced(5).toUtf8());
        if (!path.isEmpty())
            return {.kind = FileIconRequest::Kind::LocalFile, .value = path};
        return {};
    }
    if (id.startsWith(u"ext/"_s)) {
        const QString extension = QUrl::fromPercentEncoding(id.sliced(4).toUtf8());
        if (isValidExtension(extension))
            return {.kind = FileIconRequest::Kind::Extension, .value = extension.toLower()};
    }
    return {};
}

} // namespace muxora
