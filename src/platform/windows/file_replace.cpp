#include "file_replace.hpp"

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

bool replaceFile(const QString& path, const QByteArray& bytes, bool exists)
{
    const auto target = QDir::toNativeSeparators(path).toStdWString();
    QString name;
    {
        QTemporaryFile temp(path + QStringLiteral(".XXXXXX"));
        if (!temp.open())
            return false;
        name = temp.fileName();
        const auto file = QDir::toNativeSeparators(name).toStdWString();
        if (!SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_HIDDEN)
            || temp.write(bytes) != bytes.size() || !temp.flush()
            || !FlushFileBuffers(reinterpret_cast<HANDLE>(_get_osfhandle(temp.handle())))
            || !SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_NORMAL))
            return false;
        temp.setAutoRemove(false);
    }
    const auto file = QDir::toNativeSeparators(name).toStdWString();
    const bool ok = exists
        ? ReplaceFileW(target.c_str(), file.c_str(), nullptr, 0, nullptr, nullptr)
        : MoveFileExW(file.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH);
    if (!ok)
        QFile::remove(name);
    return ok;
}

} // namespace muxora::windows
