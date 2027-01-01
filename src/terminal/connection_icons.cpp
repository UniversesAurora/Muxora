// SPDX-License-Identifier: MIT
#include "connection_icons.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QUrl>
#include <algorithm>
#include <array>

using namespace Qt::StringLiterals;

namespace muxora::connection_icons {
namespace {

struct OsEntry {
    QLatin1StringView id;
    QLatin1StringView label;
};

// Matches SymbolSet.logos in modules/glass-ui/src/controls/SymbolSet.qml.
constexpr std::array<OsEntry, 48> osTable = {{
    {"ubuntu"_L1, "Ubuntu"_L1},
    {"debian"_L1, "Debian"_L1},
    {"fedora"_L1, "Fedora"_L1},
    {"arch"_L1, "Arch Linux"_L1},
    {"alpine"_L1, "Alpine Linux"_L1},
    {"centos"_L1, "CentOS"_L1},
    {"rocky"_L1, "Rocky Linux"_L1},
    {"almalinux"_L1, "AlmaLinux"_L1},
    {"rhel"_L1, "Red Hat"_L1},
    {"opensuse"_L1, "openSUSE"_L1},
    {"kali"_L1, "Kali Linux"_L1},
    {"manjaro"_L1, "Manjaro"_L1},
    {"linuxmint"_L1, "Linux Mint"_L1},
    {"nixos"_L1, "NixOS"_L1},
    {"gentoo"_L1, "Gentoo"_L1},
    {"pop"_L1, "Pop!_OS"_L1},
    {"elementary"_L1, "elementary OS"_L1},
    {"endeavouros"_L1, "EndeavourOS"_L1},
    {"cachyos"_L1, "CachyOS"_L1},
    {"void"_L1, "Void Linux"_L1},
    {"slackware"_L1, "Slackware"_L1},
    {"openwrt"_L1, "OpenWrt"_L1},
    {"raspberrypi"_L1, "Raspberry Pi OS"_L1},
    {"deepin"_L1, "Deepin"_L1},
    {"zorin"_L1, "Zorin OS"_L1},
    {"devuan"_L1, "Devuan"_L1},
    {"artix"_L1, "Artix Linux"_L1},
    {"garuda"_L1, "Garuda Linux"_L1},
    {"parrot"_L1, "Parrot OS"_L1},
    {"nobara"_L1, "Nobara"_L1},
    {"mxlinux"_L1, "MX Linux"_L1},
    {"mageia"_L1, "Mageia"_L1},
    {"solus"_L1, "Solus"_L1},
    {"kubuntu"_L1, "Kubuntu"_L1},
    {"coreos"_L1, "CoreOS"_L1},
    {"aosc"_L1, "AOSC OS"_L1},
    {"guix"_L1, "GNU Guix"_L1},
    {"postmarketos"_L1, "postmarketOS"_L1},
    {"qubesos"_L1, "Qubes OS"_L1},
    {"tails"_L1, "Tails"_L1},
    {"linux"_L1, "Linux"_L1},
    {"freebsd"_L1, "FreeBSD"_L1},
    {"openbsd"_L1, "OpenBSD"_L1},
    {"illumos"_L1, "illumos"_L1},
    {"docker"_L1, "Docker"_L1},
    {"windows"_L1, "Windows"_L1},
    {"macos"_L1, "macOS"_L1},
    {"android"_L1, "Android"_L1},
}};

bool isAsciiLetter(QChar c)
{
    const char16_t u = c.unicode();
    return (u >= u'a' && u <= u'z') || (u >= u'A' && u <= u'Z');
}

// "Ubuntu-24.04" and "ArchLinux" name a system, "archivist" does not.
bool names(QStringView distribution, QLatin1StringView id)
{
    if (!distribution.startsWith(id))
        return false;
    const QStringView rest = distribution.sliced(id.size());
    return rest.isEmpty() || !isAsciiLetter(rest.front()) || rest.startsWith("linux"_L1);
}

bool isUncPath(QStringView path)
{
    return path.startsWith("\\\\"_L1) || path.startsWith("//"_L1);
}

} // namespace

QString programIcon(const QString& path)
{
    if (path.trimmed().isEmpty())
        return {};
    return u"program/"_s + QString::fromLatin1(QUrl::toPercentEncoding(path));
}

QString programIconPath(QStringView icon)
{
    if (!icon.startsWith("program/"_L1))
        return {};
    return QUrl::fromPercentEncoding(icon.sliced(8).toUtf8());
}

QString wslOsId(QStringView distribution)
{
    const QString lower = distribution.toString().toLower();
    if (names(lower, "suse"_L1))
        return u"opensuse"_s;
    const auto found = std::ranges::find_if(osTable, [&lower](const OsEntry& entry) { return entry.id != "docker"_L1 && names(lower, entry.id); });
    return found == osTable.end() ? u"linux"_s : QString(found->id);
}

QString osSymbol(QStringView osId, const QString& fallback)
{
    return std::ranges::any_of(osTable, [osId](const OsEntry& entry) { return entry.id == osId; }) ? u"os/"_s + osId : fallback;
}

QString resolveSymbol(const QString& icon, const QString& fallback)
{
    const QString trimmed = icon.trimmed();
    if (trimmed.isEmpty())
        return fallback;
    if (trimmed.startsWith("program/"_L1)) {
        const QString path = programIconPath(trimmed);
        if (path.isEmpty() || isUncPath(path) || !QDir::isAbsolutePath(path))
            return fallback;
        return u"image://file-icons/file/"_s + QString::fromLatin1(QUrl::toPercentEncoding(path));
    }
    if (trimmed.startsWith("os/"_L1))
        return osSymbol(QStringView(trimmed).sliced(3), fallback);
    if (!isUncPath(trimmed) && QDir::isAbsolutePath(trimmed)) {
        const QUrl url = QUrl::fromLocalFile(trimmed);
        if (url.isValid() && url.isLocalFile() && url.host().isEmpty())
            return QString::fromLatin1(url.toEncoded());
        return fallback;
    }
    return std::ranges::all_of(trimmed, isAsciiLetter) ? trimmed : fallback;
}

QList<Entry> osEntries()
{
    QList<Entry> entries;
    entries.reserve(qsizetype(osTable.size()));
    for (const OsEntry& entry : osTable)
        entries.append({u"os/"_s + entry.id, QString(entry.label)});
    return entries;
}

QList<Entry> commonEntries()
{
    return {
        {u"terminal"_s, QCoreApplication::translate("Muxora", "Terminal")},
        {u"server"_s, QCoreApplication::translate("Muxora", "Server")},
        {u"connect"_s, QCoreApplication::translate("Muxora", "Serial / Connect")},
        {u"cloud"_s, QCoreApplication::translate("Muxora", "Cloud")},
        {u"database"_s, QCoreApplication::translate("Muxora", "Database")},
        {u"computer"_s, QCoreApplication::translate("Muxora", "Computer")},
        {u"drive"_s, QCoreApplication::translate("Muxora", "Drive")},
        {u"network"_s, QCoreApplication::translate("Muxora", "Network")},
        {u"browser"_s, QCoreApplication::translate("Muxora", "Globe")},
        {u"tunnel"_s, QCoreApplication::translate("Muxora", "Tunnel")},
        {u"code"_s, QCoreApplication::translate("Muxora", "Code")},
        {u"git"_s, QCoreApplication::translate("Muxora", "Git")},
        {u"cpu"_s, QCoreApplication::translate("Muxora", "Processor")},
        {u"cube"_s, QCoreApplication::translate("Muxora", "Container")},
        {u"shield"_s, QCoreApplication::translate("Muxora", "Shield")},
        {u"rocket"_s, QCoreApplication::translate("Muxora", "Rocket")},
        {u"wrench"_s, QCoreApplication::translate("Muxora", "Tools")},
        {u"key"_s, QCoreApplication::translate("Muxora", "Key")},
        {u"lock"_s, QCoreApplication::translate("Muxora", "Lock")},
        {u"folder"_s, QCoreApplication::translate("Muxora", "Folder")},
        {u"star"_s, QCoreApplication::translate("Muxora", "Star")},
        {u"bookmark"_s, QCoreApplication::translate("Muxora", "Bookmark")},
    };
}

} // namespace muxora::connection_icons

namespace muxora {

const QStringList& connectionIconIds()
{
    static const QStringList ids = [] {
        QStringList list{QString()};
        for (const connection_icons::Entry& entry : connection_icons::osEntries())
            list.append(entry.id);
        for (const connection_icons::Entry& entry : connection_icons::commonEntries())
            list.append(entry.id);
        return list;
    }();
    return ids;
}

} // namespace muxora
