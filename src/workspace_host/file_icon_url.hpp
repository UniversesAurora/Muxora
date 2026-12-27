#pragma once

#include <QObject>
#include <QString>
#include <QStringView>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

namespace muxora {

// Lowercased extension without the dot; empty for dotfiles, names without an
// extension, invalid filename characters or overly long suffixes.
[[nodiscard]] QString fileIconExtension(QStringView name);

// Whether Windows stores a distinct icon inside each file of this extension
// (DefaultIcon = %1) or resolves it per file through a shell IconHandler.
[[nodiscard]] bool hasOwnFileIcon(QStringView extension);

// The "image://file-icons/..." URL for a file. Uses the local path only when
// it is given and the file type carries its own icon; otherwise encodes the
// extension so all files of that type share one cached image.
[[nodiscard]] QUrl fileIconUrl(const QString& name, const QString& localPath);

// The "image://file-icons/..." URL for a thumbnail of a local file, keyed by
// modification time so changed files are fetched again. Server files (empty
// `localPath`) fall back to the extension icon URL.
[[nodiscard]] QUrl fileThumbnailUrl(const QString& name, const QString& localPath, qint64 modified);

// Parsed payload of an "image://file-icons/..." request ID.
struct FileIconRequest {
    enum class Kind { Extension, LocalFile, Thumbnail };
    Kind kind = Kind::Extension;
    QString value; // Native local path for LocalFile/Thumbnail; otherwise sanitized extension (empty: unknown file).
};

[[nodiscard]] FileIconRequest parseFileIconId(const QString& id);

// Exposes fileIconUrl() and fileThumbnailUrl() to QML so FileIcon.qml uses the same rules as C++.
class FileIcons : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    Q_INVOKABLE static QUrl url(const QString& name, const QString& localPath)
    {
        return fileIconUrl(name, localPath);
    }
    Q_INVOKABLE static QUrl thumbnailUrl(const QString& name, const QString& localPath, qint64 modified)
    {
        return fileThumbnailUrl(name, localPath, modified);
    }
};

} // namespace muxora
