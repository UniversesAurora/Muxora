#include "session_import.hpp"

#include "common/system_encoding.hpp"
#include "session_options.hpp"
#include "ssh/ssh_forward.hpp"

#include <QDir>
#include <QDirListing>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QStringDecoder>
#include <QUrl>
#include <QUuid>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora::session_import {
namespace {

using Node = AppSessionStore::Node;
using Session = AppSessionStore::Session;

constexpr qint64 maxXshellFileBytes = 1024 * 1024;

// Old versions write in the encoding of the system, newer ones in Unicode.
QStringList linesOf(const QString& fileName, qint64 maxBytes = 0, bool* tooLarge = nullptr)
{
    QFile file(fileName);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    if (maxBytes > 0 && file.size() > maxBytes) {
        if (tooLarge)
            *tooLarge = true;
        return {};
    }
    const QByteArray bytes = maxBytes > 0 ? file.read(maxBytes + 1) : file.readAll();
    if (maxBytes > 0 && bytes.size() > maxBytes) {
        if (tooLarge)
            *tooLarge = true;
        return {};
    }
    QStringDecoder decode(QStringConverter::encodingForData(bytes).value_or(QStringConverter::Utf8));
    const QString text = decode(bytes);
    return (decode.hasError() ? fromSystemEncoding(bytes) : text).split(u'\n');
}

void add(Result& result, Session session, const QStringList& folders = {})
{
    if (!AppSessionStore::valid(session.name, session.target)) {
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

void useKey(Session& session, const QString& file)
{
    if (file.isEmpty())
        return;
    session.options.insert(u"IdentityFile"_s, QJsonArray{session_options::quoted(QDir::fromNativeSeparators(file))});
}

QMap<QString, QString> readIniValues(const QString& fileName, qint64 maxBytes = 0, bool* tooLarge = nullptr)
{
    QString section;
    QMap<QString, QString> values;
    for (const QString& line : linesOf(fileName, maxBytes, tooLarge)) {
        if (line.startsWith(u'['))
            section = line.trimmed().toUpper() + u' ';
        else if (const qsizetype equal = line.indexOf(u'='); equal > 0)
            values.insert(section + line.first(equal).trimmed().toLower(), line.sliced(equal + 1).trimmed());
    }
    return values;
}

bool isReadableKeyFile(const QString& fileName)
{
    QFile file(fileName);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray head = file.read(64);
    return head.startsWith("-----BEGIN ") || head.startsWith("PuTTY-User-Key-File-");
}

QStringList xshellRoots(const QString& directory)
{
    QStringList roots;
    QDir current(directory);
    for (int depth = 0; depth < 3; ++depth) {
        const QString path = current.absolutePath();
        if (!roots.contains(path, Qt::CaseInsensitive))
            roots << path;
        if (!current.cdUp())
            break;
    }
    return roots;
}

QString findXshellUserKey(const QString& keyName, const QStringList& roots)
{
    for (const QString& root : roots) {
        for (const QString& sub : {u"/SECSH/UserKeys"_s, u"/UserKeys"_s}) {
            const QDir dir(root + sub);
            if (!dir.exists())
                continue;
            for (const QString& suffix : {QString(), u".pri"_s, u".pem"_s, u".key"_s}) {
                const QString candidate = dir.filePath(keyName + suffix);
                if (QFileInfo::exists(candidate))
                    return candidate;
            }
        }
    }
    return {};
}

struct XshellProxy {
    QString proxyUrl;
    QString jump;
};

std::optional<XshellProxy> parseXshellProxySpec(const QString& rawType, const QString& host, int port, const QString& user)
{
    if (host.isEmpty())
        return std::nullopt;
    const QString type = rawType.trimmed().toLower();
    if (type == "jumphost"_L1 || type == "ssh"_L1 || type == "tunnel"_L1)
        return XshellProxy{.jump = SshTarget{.host = host, .user = user, .port = port}.text()};
    const QString scheme = (type == "http"_L1 || type == "0"_L1)                                     ? u"http"_s
        : (type == "socks4"_L1 || type == "socks4a"_L1 || type == "1"_L1)                            ? u"socks4"_s
        : (type == "socks5"_L1 || type == "2"_L1)                                                    ? u"socks5"_s
                                                                                                     : QString();
    if (scheme.isEmpty() || port <= 0 || port > 65535)
        return std::nullopt;
    QUrl proxy;
    proxy.setScheme(scheme);
    proxy.setHost(host);
    proxy.setPort(port);
    proxy.setUserName(user);
    return XshellProxy{.proxyUrl = proxy.toString(QUrl::FullyEncoded)};
}

QHash<QString, XshellProxy> readXshellProxies(const QStringList& roots)
{
    QHash<QString, XshellProxy> proxies;
    QSet<QString> seenFiles;
    for (const QString& root : roots) {
        for (const QString& sub : {u"/Common/Proxy"_s, u"/Proxy"_s}) {
            const QDir dir(root + sub);
            if (!dir.exists())
                continue;
            for (const QString& name : dir.entryList({u"*.ini"_s, u"*.xpr"_s}, QDir::Files)) {
                const QString file = dir.filePath(name);
                const QString canonical = QFileInfo(file).canonicalFilePath();
                const QString key = (canonical.isEmpty() ? QDir::cleanPath(file) : canonical).toLower();
                if (seenFiles.contains(key))
                    continue;
                seenFiles.insert(key);
                bool tooLarge = false;
                const QStringList lines = linesOf(file, maxXshellFileBytes, &tooLarge);
                if (tooLarge)
                    continue;
                QString section;
                QMap<QString, QMap<QString, QString>> sections;
                for (const QString& line : lines) {
                    const QString trimmed = line.trimmed();
                    if (trimmed.startsWith(u'[') && trimmed.endsWith(u']'))
                        section = trimmed.mid(1, trimmed.size() - 2).trimmed();
                    else if (const qsizetype equal = line.indexOf(u'='); equal > 0 && !section.isEmpty())
                        sections[section].insert(line.first(equal).trimmed().toLower(), line.sliced(equal + 1).trimmed());
                }
                for (auto it = sections.cbegin(); it != sections.cend(); ++it) {
                    const QString proxyName = it.key().compare(u"PROXY"_s, Qt::CaseInsensitive) == 0
                        ? QFileInfo(name).completeBaseName()
                        : it.key();
                    const auto& fields = it.value();
                    const QString host = fields.value(u"host"_s, fields.value(u"address"_s));
                    const int port = fields.value(u"port"_s).toInt();
                    const QString user = fields.value(u"username"_s, fields.value(u"user"_s));
                    if (const auto parsed = parseXshellProxySpec(fields.value(u"type"_s), host, port, user))
                        proxies.insert(proxyName.toLower(), *parsed);
                }
            }
        }
    }
    return proxies;
}

void readXshellOptions(Session& session, SshTarget& target, const QMap<QString, QString>& values,
                       const QStringList& roots, const QHash<QString, XshellProxy>& proxies, Result& result)
{
    const auto appendOption = [&](const QString& keyword, const QString& value) {
        QJsonArray list = session.options.value(keyword).toArray();
        list.append(value);
        session.options.insert(keyword, list);
    };

    // Port forwarding rules: parse every actual FwdReq_<i>_* entry present without an artificial count cap.
    const QString fwdPrefix = u"[CONNECTION:SSH] fwdreq_"_s;
    QSet<int> forwardIndices;
    bool forwardIncomplete = false;
    for (auto it = values.cbegin(); it != values.cend(); ++it) {
        if (!it.key().startsWith(fwdPrefix))
            continue;
        const qsizetype under = it.key().indexOf(u'_', fwdPrefix.size());
        if (under <= fwdPrefix.size())
            continue;
        bool ok = false;
        const int index = it.key().mid(fwdPrefix.size(), under - fwdPrefix.size()).toInt(&ok);
        if (ok && index >= 0)
            forwardIndices.insert(index);
        else
            forwardIncomplete = true;
    }
    if (const QString countText = values.value(u"[CONNECTION:SSH] fwdreqcount"_s); !countText.isEmpty()) {
        bool countOk = false;
        const int declared = countText.toInt(&countOk);
        if (!countOk || declared < 0) {
            forwardIncomplete = true;
        } else {
            for (int i = 0; i < declared; ++i) {
                if (!forwardIndices.contains(i)) {
                    forwardIncomplete = true;
                    break;
                }
            }
        }
    }
    QList<int> sortedIndices(forwardIndices.cbegin(), forwardIndices.cend());
    std::ranges::sort(sortedIndices);
    for (const int i : sortedIndices) {
        const QString prefix = fwdPrefix + QString::number(i) + u'_';
        const QString incomingText = values.value(prefix + u"incoming"_s);
        bool incomingOk = true;
        const int incoming = incomingText.isEmpty() ? 0 : incomingText.toInt(&incomingOk);
        bool portOk = false;
        const int port = values.value(prefix + u"port"_s).toInt(&portOk);
        if (!incomingOk || !portOk || port <= 0 || port > 65535) {
            forwardIncomplete = true;
            continue;
        }
        const QString source = values.value(prefix + u"source"_s);
        const QString localOnly = values.value(prefix + u"localonly"_s);
        const QString destHost = values.value(prefix + u"host"_s);
        const QString destPortText = values.value(prefix + u"hostport"_s);
        bool destPortOk = true;
        const int destPort = destPortText.isEmpty() ? 0 : destPortText.toInt(&destPortOk);

        SshForward forward;
        forward.port = port;
        if (source.isEmpty()) {
            if (localOnly == "0"_L1)
                forward.address = u"*"_s;
        } else if (source.compare(u"localhost"_s, Qt::CaseInsensitive) != 0) {
            forward.address = source;
        }

        const bool dynamic = incoming == 2 || (incoming == 0 && destHost.isEmpty() && destPortText.isEmpty());
        if (dynamic) {
            appendOption(u"DynamicForward"_s, forward.words().join(u' '));
        } else if (incoming == 0 || incoming == 1) {
            if (!destHost.isEmpty()) {
                if (!destPortOk || destPort <= 0 || destPort > 65535) {
                    forwardIncomplete = true;
                    continue;
                }
                forward.route.host = destHost;
                forward.route.port = destPort;
            } else if (incoming == 0) {
                forwardIncomplete = true;
                continue;
            }
            appendOption(incoming == 0 ? u"LocalForward"_s : u"RemoteForward"_s, forward.words().join(u' '));
        } else {
            forwardIncomplete = true;
        }
    }
    if (forwardIncomplete)
        result.incomplete << session.name;

    if (values.value(u"[CONNECTION:SSH] forwardx11"_s) == "1"_L1)
        session.options.insert(u"ForwardX11"_s, QJsonArray{u"yes"_s});
    if (values.value(u"[CONNECTION:SSH] agentforwarding"_s) == "1"_L1
        || values.value(u"[CONNECTION:SSH] forwardagent"_s) == "1"_L1)
        session.options.insert(u"ForwardAgent"_s, QJsonArray{u"yes"_s});
    if (values.value(u"[CONNECTION:SSH] compression"_s) == "1"_L1)
        session.options.insert(u"Compression"_s, QJsonArray{u"yes"_s});

    int keepAliveInterval = 0;
    if (values.value(u"[CONNECTION:KEEPALIVE] keepalive"_s) == "1"_L1)
        keepAliveInterval = values.value(u"[CONNECTION:KEEPALIVE] keepaliveinterval"_s).toInt();
    else if (values.value(u"[CONNECTION] keepalive"_s) == "1"_L1)
        keepAliveInterval = values.value(u"[CONNECTION] keepaliveinterval"_s).toInt();
    if (keepAliveInterval > 0)
        session.options.insert(u"ServerAliveInterval"_s, QJsonArray{QString::number(keepAliveInterval)});

    // User key: direct file path or named key in Xshell's SECSH/UserKeys store.
    if (const QString key = values.value(u"[CONNECTION:AUTHENTICATION] userkey"_s); !key.isEmpty()) {
        if (QDir::isAbsolutePath(key) || key.contains(u'/') || key.contains(u'\\')) {
            useKey(session, key);
            if (!isReadableKeyFile(key))
                result.incomplete << session.name;
        } else if (const QString found = findXshellUserKey(key, roots); !found.isEmpty() && isReadableKeyFile(found)) {
            useKey(session, found);
        } else {
            result.incomplete << session.name;
        }
    }

    // Jump host fields when written directly in the session.
    const QString jumpHost = values.value(u"[CONNECTION:SSH] jumphostname"_s,
                                          values.value(u"[CONNECTION:SSH] jumphost"_s,
                                                       values.value(u"[CONNECTION:PROXY] jumphostname"_s,
                                                                    values.value(u"[CONNECTION:PROXY] jumphost"_s))));
    const bool jumpEnabled = values.value(u"[CONNECTION:SSH] usejumphost"_s) == "1"_L1
        || values.value(u"[CONNECTION:PROXY] usejumphost"_s) == "1"_L1
        || (!jumpHost.isEmpty() && !values.contains(u"[CONNECTION:SSH] usejumphost"_s)
            && !values.contains(u"[CONNECTION:PROXY] usejumphost"_s));
    if (jumpEnabled && !jumpHost.isEmpty()) {
        const int jumpPort = values.value(u"[CONNECTION:SSH] jumphostport"_s,
                                          values.value(u"[CONNECTION:PROXY] jumphostport"_s)).toInt();
        const QString jumpUser = values.value(u"[CONNECTION:SSH] jumphostuser"_s,
                                              values.value(u"[CONNECTION:PROXY] jumphostuser"_s));
        target.jumps = QStringList{SshTarget{.host = jumpHost, .user = jumpUser, .port = jumpPort}.text()};
    }

    // Proxy: inline [CONNECTION:PROXY] fields or named reference to Xshell's proxy manager.
    const QString inlineHost = values.value(u"[CONNECTION:PROXY] host"_s);
    const QString proxyName = values.value(u"[CONNECTION:PROXY] proxy"_s, values.value(u"[CONNECTION] proxy"_s));
    if (!inlineHost.isEmpty()) {
        const auto parsed = parseXshellProxySpec(values.value(u"[CONNECTION:PROXY] type"_s), inlineHost,
                                                 values.value(u"[CONNECTION:PROXY] port"_s).toInt(),
                                                 values.value(u"[CONNECTION:PROXY] username"_s));
        if (!parsed) {
            result.incomplete << session.name;
        } else if (!parsed->jump.isEmpty()) {
            target.jumps = QStringList{parsed->jump};
        } else {
            target.proxy = parsed->proxyUrl;
        }
    } else if (!proxyName.isEmpty() && proxyName.compare(u"none"_s, Qt::CaseInsensitive) != 0) {
        if (const auto found = proxies.constFind(proxyName.toLower()); found != proxies.cend()) {
            if (!found->jump.isEmpty())
                target.jumps = QStringList{found->jump};
            else
                target.proxy = found->proxyUrl;
        } else {
            result.incomplete << session.name;
        }
    }
}

void readPuttyOptions(Session& session, SshTarget& target, const QSettings& key, Result& result)
{
    useKey(session, key.value(u"PublicKeyFile"_s).toString());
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
        target.proxy = proxy.toString(QUrl::FullyEncoded);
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

SerialTarget puttySerial(const QSettings& key)
{
    using Parity = SerialTarget::Parity;
    using StopBits = SerialTarget::StopBits;
    using FlowControl = SerialTarget::FlowControl;
    // What it uses for one that is not there.
    const auto number = [&](const QString& name, int usual) { return key.value(name, usual).toInt(); };
    const int parity = number(u"SerialParity"_s, 0);
    const int halfBits = number(u"SerialStopHalfbits"_s, 2);
    const int flowControl = number(u"SerialFlowControl"_s, 1);
    return {.port = key.value(u"SerialLine"_s).toString().trimmed(),
            .baudRate = number(u"SerialSpeed"_s, 9600),
            .dataBits = number(u"SerialDataBits"_s, 8),
            .parity = parity == 1 ? Parity::Odd : parity == 2 ? Parity::Even : parity == 3 ? Parity::Mark : parity == 4 ? Parity::Space : Parity::None,
            .stopBits = halfBits == 3 ? StopBits::OneAndHalf : halfBits == 4 ? StopBits::Two : StopBits::One,
            // The other one with lines, DSR and DTR, does not exist here.
            .flowControl = flowControl == 1 ? FlowControl::Software : flowControl > 1 ? FlowControl::Hardware : FlowControl::None};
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
        const QString host = address.mid(at + 1);
        const int port = sessions.value(u"PortNumber"_s).toInt();
        const QString protocol = sessions.value(u"Protocol"_s).toString();
        if (session.name == "Default Settings"_L1 && address.isEmpty()) {
            // Not one that the user has made.
        } else if (protocol == "ssh"_L1) {
            SshTarget target{.host = host, .user = at > 0 ? address.first(at) : sessions.value(u"UserName"_s).toString(), .port = port};
            readPuttyOptions(session, target, sessions, result);
            session.target = target;
            add(result, std::move(session));
        } else if (protocol == "telnet"_L1) {
            session.target = TelnetTarget{.host = host, .port = port};
            add(result, std::move(session));
        } else if (protocol == "raw"_L1) {
            session.target = RawTarget{.host = host, .port = port};
            add(result, std::move(session));
        } else if (protocol == "serial"_L1) {
            session.target = puttySerial(sessions);
            add(result, std::move(session));
        } else {
            ++result.otherKinds;
        }
        sessions.endGroup();
    }
    return result;
}

Result xshell(const QString& directory)
{
    Result result;
    const QDir root(directory);
    const QStringList roots = xshellRoots(directory);
    const QHash<QString, XshellProxy> proxies = readXshellProxies(roots);
    using Flag = QDirListing::IteratorFlag;
    for (const auto& entry : QDirListing(directory, {u"*.xsh"_s}, Flag::Recursive | Flag::FilesOnly)) {
        bool tooLarge = false;
        const QMap<QString, QString> values = readIniValues(entry.filePath(), maxXshellFileBytes, &tooLarge);
        if (tooLarge) {
            result.incomplete << entry.completeBaseName();
            continue;
        }
        if (const QString protocol = values[u"[CONNECTION] protocol"_s]; !protocol.isEmpty() && protocol.toLower() != "ssh"_L1) {
            ++result.otherKinds;
            continue;
        }
        // The whole directory of the user holds them under Xshell/Sessions.
        QString folder = root.relativeFilePath(entry.absolutePath());
        if (const qsizetype sessions = folder.indexOf("Sessions"_L1); sessions >= 0)
            folder = folder.sliced(sessions + 8);
        Session session{.name = entry.completeBaseName()};
        SshTarget target{.host = values[u"[CONNECTION] host"_s],
                         .user = values[u"[CONNECTION:AUTHENTICATION] username"_s],
                         .port = values[u"[CONNECTION] port"_s].toInt()};
        readXshellOptions(session, target, values, roots, proxies, result);
        session.target = std::move(target);
        add(result, std::move(session),
            folder == u"." ? QStringList() : folder.split(u'/', Qt::SkipEmptyParts));
    }
    result.incomplete.removeDuplicates();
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
        Session session{.name = name};
        SshTarget target{.host = fields.value(1), .user = fields.value(3), .port = fields.value(2).toInt()};
        if (target.user == "<default>"_L1)
            target.user.clear();
        const auto list = [&](int field) { return fields.value(field).split(u"__PIPE__"_s); };
        QStringList jumps;
        for (int i = 0; i < list(8).size() && !list(8)[i].isEmpty(); ++i)
            jumps << SshTarget{.host = list(8)[i], .user = list(10).value(i), .port = list(9).value(i).toInt()}.text();
        if (!jumps.isEmpty())
            target.jumps = jumps;
        useKey(session, fields.value(14).replace("_CurrentDrive_"_L1, "C"_L1));
        if (fields.value(19).toInt() != 0) // A proxy; which one a number means is not known.
            result.incomplete << name;
        session.target = target;
        add(result, std::move(session), folders);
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
