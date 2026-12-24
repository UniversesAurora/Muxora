#include "app/agent_control.hpp"

#include <QDir>
#include <QSettings>

#include <windows.h>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

const auto name = u"Muxora SSH agent"_s;

QSettings entries()
{
    return QSettings(u"HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"_s, QSettings::NativeFormat);
}

} // namespace

QString loginCommand()
{
    return entries().value(name).toString();
}

bool setLoginCommand(const QString& command)
{
    QSettings settings = entries();
    command.isEmpty() ? settings.remove(name) : settings.setValue(name, command);
    settings.sync();
    return settings.status() == QSettings::NoError;
}

QString pathWithoutSpaces(const QString& path)
{
    if (!path.contains(u' '))
        return path;
    const std::wstring native = QDir::toNativeSeparators(path).toStdWString();
    std::wstring result(GetShortPathNameW(native.c_str(), nullptr, 0), L'\0');
    result.resize(GetShortPathNameW(native.c_str(), result.data(), DWORD(result.size())));
    const QString other = QDir::fromNativeSeparators(QString::fromStdWString(result));
    return other.contains(u' ') ? QString() : other; // A drive need not have short names.
}

} // namespace muxora
