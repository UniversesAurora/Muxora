#include "save_file.hpp"

#include <QDir>
#include <QFileInfo>
#include <QSaveFile>

namespace muxora {

QString saveFile(const QString& path, const QByteArray& bytes)
{
    QDir().mkpath(QFileInfo(path).path());
    QString error;
    untilReplaced([&] {
        QSaveFile file(path);
        const bool written = file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        const bool replaced = written && file.commit();
        error = replaced ? QString() : file.errorString();
        return replaced || !written; // Only replacing gets better by itself.
    });
    return error;
}

} // namespace muxora
