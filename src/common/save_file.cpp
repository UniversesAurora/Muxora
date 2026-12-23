#include "save_file.hpp"

#include <QDir>
#include <QFileInfo>
#include <QSaveFile>

namespace muxora {

QString saveFile(const QString& path, const QByteArray& bytes)
{
    QDir().mkpath(QFileInfo(path).path());
    QSaveFile file(path);
    const bool saved = file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
    return saved ? QString() : file.errorString();
}

} // namespace muxora
