#include "session_import.hpp"

#include "common/system_encoding.hpp"
#include "session_options.hpp"

#include <QDir>
#include <QDirListing>
#include <QFile>
#include <QJsonArray>
#include <QSettings>
#include <QStandardPaths>
#include <QStringDecoder>
#include <QUrl>
#include <QUuid>

using namespace Qt::StringLiterals;

namespace muxora::session_import {
namespace {

using Node = AppSessionStore::Node;
using Session = AppSessionStore::Session;

// Old versions write in the encoding of the system, newer ones in Unicode.
QStringList linesOf(const QString& fileName)
{
    QFile file(fileName);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QByteArray bytes = file.readAll();
    QStringDecoder decode(QStringConverter::encodingForData(bytes).value_or(QStringConverter::Utf8));
    const QString text = decode(bytes);
    return (decode.hasError() ? fromSystemEncoding(bytes) : text).split(u'\n');
}

void add(Result& result, Session session, const QString& port, const QStringList& folders = {})
{
    session.target.port = port.isEmpty() ? 0 : port.toInt();
    if (session.target.port < 0 || !AppSessionStore::valid(session.name, session.target)) {
        ++result.unusable;
        return;
    }
    session.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QList<Node>* place = &result.tree;
    for (const QString& name : folders) {
        const auto found = std::ranges::find_if(*place, [&](const Node& node) { return node.id.isEmpty() && node.name == name; });
        place = &(found != place->end() ? *found : place->emplaceBack(Node{.name = name})).children;
    }
    place->append({.id = session.id});
    result.sessions.append(std::move(session));
}

void useKey(Session& session, const QString& file, Result& result)
{
    if (file.isEmpty())
        return;
    session.options.insert(u"IdentityFile"_s, QJsonArray{session_options::quoted(QDir::fromNativeSeparators(file))});
    if (file.endsWith(".ppk"_L1, Qt::CaseInsensitive)) // PuTTY's own format.
        result.incomplete << session.name;
}

void readPuttyOptions(Session& session, const QSettings& key, Result& result)
{
    useKey(session, key.value(u"PublicKeyFile"_s).toString(), result);
    const int interval = key.value(u"PingInterval"_s).toInt() * 60 + key.value(u"PingIntervalSecs"_s).toInt();
    if (interval > 0)
        session.options.insert(u"ServerAliveInterval"_s, QJsonArray{QString::number(interval)});

    const int method = key.value(u"ProxyMethod"_s).toInt();
    if (method >= 1 && method <= 3) {
        QUrl proxy;
        proxy.setScheme(method == 1 ? u"socks4"_s : method == 2 ? u"socks5"_s : u"http"_s);
        proxy.setHost(key.value(u"ProxyHost"_s).toString());
        proxy.setPort(key.value(u"ProxyPort"_s).toInt());
        proxy.setUserName(key.value(u"ProxyUsername"_s).toString());
        session.target.proxy = proxy.toString(QUrl::FullyEncoded);
    } else if (method > 3) {
        result.incomplete << session.name;
    }

    // Such as L8080=host:80, 4R[address:]90=host:90 and D1080=.
    for (const QString& entry : key.value(u"PortForwardings"_s).toString().split(u',', Qt::SkipEmptyParts)) {
        QStringView rule = entry;
        if (rule.startsWith(u'4') || rule.startsWith(u'6')) // Only with this version of IP.
            rule = rule.sliced(1);
        const QString keyword = rule.startsWith(u'L')   ? u"LocalForward"_s
            : rule.startsWith(u'R')                     ? u"RemoteForward"_s
            : rule.startsWith(u'D')                     ? u"DynamicForward"_s
                                                        : QString();
        if (keyword.isEmpty())
            continue;
        QJsonArray values = session.options.value(keyword).toArray();
        values.append(rule.sliced(1).toString().replace(u'=', u' ').trimmed());
        session.options.insert(keyword, values);
    }
}

} // namespace

Result putty(const QString& key)
{
    Result result;
    // Opening a key that is not there as the root would create it.
    QSettings sessions(u"HKEY_CURRENT_USER"_s, QSettings::NativeFormat);
    sessions.beginGroup(key);
    for (const QString& group : sessions.childGroups()) {
        sessions.beginGroup(group);
        Session session{.name = QUrl::fromPercentEncoding(group.toLatin1())};
        const QString address = sessions.value(u"HostName"_s).toString().trimmed(); // Perhaps with the user.
        const qsizetype at = address.lastIndexOf(u'@');
        session.target.host = address.mid(at + 1);
        session.target.user = at > 0 ? address.first(at) : sessions.value(u"UserName"_s).toString();
        if (sessions.value(u"Protocol"_s).toString() != "ssh"_L1) {
            ++result.otherKinds;
        } else if (!address.isEmpty() || session.name != "Default Settings"_L1) {
            readPuttyOptions(session, sessions, result);
            add(result, std::move(session), sessions.value(u"PortNumber"_s).toString());
        }
        sessions.endGroup();
    }
    return result;
}

Result xshell(const QString& directory)
{
    Result result;
    const QDir root(directory);
    using Flag = QDirListing::IteratorFlag;
    for (const auto& entry : QDirListing(directory, {u"*.xsh"_s}, Flag::Recursive | Flag::FilesOnly)) {
        QString section;
        QMap<QString, QString> values;
        for (const QString& line : linesOf(entry.filePath())) {
            if (line.startsWith(u'['))
                section = line.trimmed().toUpper() + u' ';
            else if (const qsizetype equal = line.indexOf(u'='); equal > 0)
                values.insert(section + line.first(equal).trimmed().toLower(), line.sliced(equal + 1).trimmed());
        }
        if (const QString protocol = values[u"[CONNECTION] protocol"_s]; !protocol.isEmpty() && protocol.toLower() != "ssh"_L1) {
            ++result.otherKinds;
            continue;
        }
        // The whole directory of the user holds them under Xshell/Sessions.
        QString folder = root.relativeFilePath(entry.absolutePath());
        if (const qsizetype sessions = folder.indexOf("Sessions"_L1); sessions >= 0)
            folder = folder.sliced(sessions + 8);
        add(result,
            {.name = entry.completeBaseName(),
             .target = {.host = values[u"[CONNECTION] host"_s], .user = values[u"[CONNECTION:AUTHENTICATION] username"_s]}},
            values[u"[CONNECTION] port"_s], folder == u"." ? QStringList() : folder.split(u'/', Qt::SkipEmptyParts));
    }
    return result;
}

// Each folder has a section [Bookmarks_n] with its path as SubRep, and a line
// for each session: name=#icon#kind%host%port%user%…#terminal settings#…
Result mobaXterm(const QString& fileName)
{
    Result result;
    bool bookmarks = false;
    QStringList folders;
    for (const QString& line : linesOf(fileName)) {
        if (line.startsWith(u'[')) {
            bookmarks = line.startsWith("[Bookmarks"_L1);
            folders.clear();
            continue;
        }
        const qsizetype equal = line.indexOf(u'=');
        if (!bookmarks || equal < 1)
            continue;
        const QString name = line.first(equal).trimmed();
        const QString value = line.sliced(equal + 1).trimmed();
        if (name == "SubRep"_L1)
            folders = value.split(u'\\', Qt::SkipEmptyParts);
        if (name == "SubRep"_L1 || name == "ImgNum"_L1)
            continue;
        const QStringList fields = value.section(u'#', 2, 2).split(u'%');
        if (fields.first() != "0"_L1) {
            ++result.otherKinds;
            continue;
        }
        Session session{.name = name, .target = {.host = fields.value(1), .user = fields.value(3)}};
        if (session.target.user == "<default>"_L1)
            session.target.user.clear();
        const auto list = [&](int field) { return fields.value(field).split(u"__PIPE__"_s); };
        QStringList jumps;
        for (int i = 0; i < list(8).size() && !list(8)[i].isEmpty(); ++i)
            jumps << SshTarget{.host = list(8)[i], .user = list(10).value(i), .port = list(9).value(i).toInt()}.text();
        if (!jumps.isEmpty())
            session.target.jumps = jumps;
        useKey(session, fields.value(14).replace("_CurrentDrive_"_L1, "C"_L1), result);
        if (fields.value(19).toInt() != 0) // A proxy; which one a number means is not known.
            result.incomplete << name;
        add(result, std::move(session), fields.value(2), folders);
    }
    result.incomplete.removeDuplicates();
    return result;
}

QString xshellDirectory()
{
    const QDir root(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + u"/NetSarang Computer"_s);
    const QStringList versions = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
    return versions.isEmpty() ? QString() : root.filePath(versions.first());
}

QString mobaXtermFile()
{
    for (const QString& directory : {QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation), qEnvironmentVariable("APPDATA")}) {
        if (const QString file = QDir(directory).filePath(u"MobaXterm/MobaXterm.ini"_s); QFile::exists(file))
            return file;
    }
    return {};
}

} // namespace muxora::session_import
