#pragma once

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>

namespace muxora {

// Takes what a test has put into the recycle bin out of it again.
inline void purgeTrashedTestFile(const QString& originalPath)
{
    using namespace Qt::StringLiterals;
    const QString native = QDir::toNativeSeparators(QFileInfo(originalPath).absoluteFilePath());
    if (native.size() < 3 || native[1] != u':')
        return;
    const QByteArray needle(reinterpret_cast<const char*>(native.utf16()), native.size() * 2);
    QDirIterator it(native.first(3) + u"$Recycle.Bin"_s, {u"$I*"_s},
                    QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString metaPath = it.next();
        QFile meta(metaPath);
        if (!meta.open(QIODevice::ReadOnly) || !meta.readAll().contains(needle))
            continue;
        meta.close();
        const QFileInfo info(metaPath);
        const QString dataPath = info.dir().filePath(u"$R"_s + info.fileName().sliced(2));
        QFile::setPermissions(dataPath, QFile::permissions(dataPath) | QFileDevice::WriteOwner | QFileDevice::WriteUser);
        QFile::remove(dataPath);
        QDir(dataPath).removeRecursively();
        QFile::remove(metaPath);
    }
}

} // namespace muxora
