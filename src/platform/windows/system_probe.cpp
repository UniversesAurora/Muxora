#include "system_probe.hpp"

#include <QDir>
#include <QFileInfo>
#include <qt_windows.h>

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
