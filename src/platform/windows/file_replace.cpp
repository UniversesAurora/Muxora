#include "file_replace.hpp"

#include "common/save_file.hpp"

#include <QDir>
#include <QFile>
#include <QTemporaryFile>
#include <io.h>
#include <qt_windows.h>

namespace muxora::windows {

QString finalPath(int descriptor)
{
    const auto handle = reinterpret_cast<HANDLE>(_get_osfhandle(descriptor));
    const auto size = GetFinalPathNameByHandleW(handle, nullptr, 0, 0);
    std::wstring path(size, L'\0');
    const auto count = GetFinalPathNameByHandleW(handle, path.data(), size, 0);
    if (!count || count >= size)
        return {};
    path.resize(count);
    if (path.starts_with(L"\\\\?\\UNC\\"))
        path.replace(0, 8, L"\\\\");
    else if (path.starts_with(L"\\\\?\\"))
        path.erase(0, 4);
    return QDir::fromNativeSeparators(QString::fromStdWString(path));
}

Replaced replaceFile(const QString& path, const QByteArray& bytes, const std::optional<QByteArray>& expected)
{
    const auto native = [](const QString& name) { return QDir::toNativeSeparators(name).toStdWString(); };
    const auto holds = [](const QString& name, const QByteArray& content) {
        QFile file(name);
        return file.open(QIODevice::ReadOnly) && file.readAll() == content && file.error() == QFile::NoError;
    };
    const auto target = native(path);
    QString name;
    {
        QTemporaryFile temp(path + QStringLiteral(".XXXXXX"));
        if (!temp.open())
            return Replaced::No;
        name = temp.fileName();
        const auto file = native(name);
        if (!SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_HIDDEN)
            || temp.write(bytes) != bytes.size() || !temp.flush()
            || !FlushFileBuffers(reinterpret_cast<HANDLE>(_get_osfhandle(temp.handle())))
            || !SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_NORMAL) || !holds(name, bytes))
            return Replaced::No;
        temp.setAutoRemove(false);
    }
    const auto file = native(name);
    if (!expected) {
        if (MoveFileExW(file.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH))
            return Replaced::Yes;
        QFile::remove(name);
        return Replaced::No;
    }
    // Only what was taken away tells for sure what was there.
    const QString old = name + QStringLiteral(".old");
    bool replaced = false;
    untilReplaced([&] {
        replaced = ReplaceFileW(target.c_str(), file.c_str(), native(old).c_str(), 0, nullptr, nullptr);
        return replaced || !QFile::exists(path);
    });
    if (!replaced) {
        // It may have got as far as taking the old one away.
        if (!QFile::exists(path))
            MoveFileExW(native(old).c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH);
        QFile::remove(name);
        return Replaced::No;
    }
    if (holds(old, *expected)) {
        QFile::remove(old);
        return Replaced::Yes;
    }
    // If this fails as well, the file with the other content stays beside it.
    return ReplaceFileW(target.c_str(), native(old).c_str(), nullptr, 0, nullptr, nullptr) ? Replaced::Changed
                                                                                            : Replaced::No;
}

} // namespace muxora::windows
