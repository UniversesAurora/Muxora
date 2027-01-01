#include "system_probe.hpp"

#include <QDir>
#include <QFileInfo>
#include <qt_windows.h>
#include <winioctl.h>

namespace muxora {
namespace {

HKEY toKey(SystemProbe::Root root)
{
    return root == SystemProbe::Root::CurrentUser ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
}

const wchar_t* wide(const QString& text)
{
    return reinterpret_cast<const wchar_t*>(text.utf16());
}

} // namespace

QString SystemProbe::environment(const QString& name) const
{
    return qEnvironmentVariable(name.toLatin1().constData());
}

bool SystemProbe::fileExists(const QString& path) const
{
    // Also true for the aliases of Store applications, which cannot be opened.
    const DWORD attributes = GetFileAttributesW(wide(QDir::toNativeSeparators(path)));
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

QString SystemProbe::executionAliasTarget(const QString& path) const
{
    const HANDLE file = CreateFileW(wide(QDir::toNativeSeparators(path)), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return {};
    // Not documented, but what everybody reads, in version 3: tag, length and
    // version, then the package, the application and the program, each ending with 0.
    struct Alias {
        ULONG tag;
        USHORT length;
        USHORT reserved;
        ULONG version;
        char16_t names[(MAXIMUM_REPARSE_DATA_BUFFER_SIZE - 12) / 2];
    } alias{};
    DWORD size = 0;
    const bool read = DeviceIoControl(file, FSCTL_GET_REPARSE_POINT, nullptr, 0, &alias, sizeof alias, &size, nullptr);
    CloseHandle(file);
    if (!read || alias.tag != IO_REPARSE_TAG_APPEXECLINK || alias.version != 3 || size <= offsetof(Alias, names))
        return {};
    return QStringView(alias.names, qsizetype(size - offsetof(Alias, names)) / 2).split(QChar(u'\0')).value(2).toString();
}

QStringList SystemProbe::directories(const QString& path) const
{
    return QDir(path).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
}

QString SystemProbe::registryText(Root root, const QString& key, const QString& value) const
{
    wchar_t text[1024];
    DWORD size = sizeof(text);
    if (RegGetValueW(toKey(root), wide(key), wide(value), RRF_RT_REG_SZ, nullptr, text, &size) != ERROR_SUCCESS)
        return {};
    return QString::fromWCharArray(text);
}

QStringList SystemProbe::registryKeys(Root root, const QString& key) const
{
    HKEY opened = nullptr;
    if (RegOpenKeyExW(toKey(root), wide(key), 0, KEY_ENUMERATE_SUB_KEYS, &opened) != ERROR_SUCCESS)
        return {};
    QStringList names;
    wchar_t name[256];
    for (DWORD index = 0;; ++index) {
        DWORD length = DWORD(std::size(name));
        if (RegEnumKeyExW(opened, index, name, &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
            break;
        names += QString::fromWCharArray(name, int(length));
    }
    RegCloseKey(opened);
    return names;
}

} // namespace muxora
