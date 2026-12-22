#include "ssh_hosts.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

constexpr int settleMs = 200; // Editors write a file in several steps.
constexpr int maxDepth = 16;  // Of files including files, as in OpenSSH.

// The words of a line: separated by blanks, the first also by one '=', and
// kept together by quotes.
QStringList words(const QString& line)
{
    QStringList result;
    qsizetype at = 0;
    const auto skip = [&](bool equals) {
        for (; at < line.size() && (line[at].isSpace() || (equals && line[at] == u'=')); ++at)
            equals = equals && line[at] != u'=';
    };
    for (skip(false); at < line.size(); skip(result.size() == 1)) {
        if (line[at] == u'#')
            break;
        QString word;
        const bool first = result.isEmpty();
        for (bool quoted = false; at < line.size(); ++at) {
            const QChar c = line[at];
            if (c == u'"')
                quoted = !quoted;
            else if (!quoted && (c.isSpace() || (first && c == u'=')))
                break;
            else
                word += c;
        }
        result << word;
    }
    return result;
}

class Reader {
public:
    explicit Reader(const QString& configFile)
        : directory_(QFileInfo(configFile).absolutePath())
    {
        read(QFileInfo(configFile).absoluteFilePath(), 0);
    }

    SshConfigIndex index;

private:
    void read(const QString& path, int depth)
    {
        if (!index.files.contains(path))
            index.files << path;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return;
        QString text = QString::fromUtf8(file.readAll()); // Without a byte order mark.
        for (const QString& line : text.split(u'\n')) {
            const QStringList parts = words(line);
            if (parts.size() < 2)
                continue;
            if (parts.first().compare(u"Host"_s, Qt::CaseInsensitive) == 0) {
                for (const QString& name : parts.sliced(1)) {
                    const bool pattern = name.contains(u'*') || name.contains(u'?') || name.startsWith(u'!');
                    if (!pattern && !name.isEmpty() && !index.hosts.contains(name))
                        index.hosts << name;
                }
            } else if (parts.first().compare(u"Include"_s, Qt::CaseInsensitive) == 0 && depth < maxDepth) {
                for (const QString& pattern : parts.sliced(1))
                    include(pattern, depth + 1);
            }
        }
    }

    void include(QString pattern, int depth)
    {
        pattern = QDir::fromNativeSeparators(pattern);
        if (pattern.startsWith(u"~/"_s))
            pattern = QDir::homePath() + pattern.mid(1);
        else if (QDir::isRelativePath(pattern))
            pattern = directory_ + u'/' + pattern; // Not relative to the including file.
        const QFileInfo info(pattern);
        const QDir directory = info.absoluteDir();
        const QStringList names = directory.entryList({info.fileName()}, QDir::Files | QDir::Hidden, QDir::Name);
        if (names.isEmpty())
            index.files << info.absoluteFilePath(); // One may appear later.
        for (const QString& name : names)
            read(directory.absoluteFilePath(name), depth);
    }

    QString directory_;
};

} // namespace

SshConfigIndex SshConfigIndex::read(const QString& configFile)
{
    return Reader(configFile).index;
}

SshHosts::SshHosts(const QString& configFile, QObject* parent)
    : QObject(parent)
    , configFile_(configFile)
{
    settle_.setSingleShot(true);
    settle_.setInterval(settleMs);
    connect(&watcher_, &QFileSystemWatcher::fileChanged, &settle_, qOverload<>(&QTimer::start));
    connect(&watcher_, &QFileSystemWatcher::directoryChanged, &settle_, qOverload<>(&QTimer::start));
    connect(&settle_, &QTimer::timeout, this, &SshHosts::read);
    read();
}

void SshHosts::read()
{
    const QStringList before = index_.hosts;
    index_ = SshConfigIndex::read(configFile_);
    // Files are often replaced, which ends the watching of the old one; the
    // directory tells about new ones.
    QStringList paths;
    for (const QString& file : std::as_const(index_.files)) {
        const QFileInfo info(file);
        if (info.exists())
            paths << file;
        if (QFileInfo::exists(info.absolutePath()))
            paths << info.absolutePath();
    }
    paths.removeDuplicates();
    const QStringList watched = watcher_.files() + watcher_.directories();
    QStringList added, gone;
    std::ranges::copy_if(paths, std::back_inserter(added), [&](const QString& path) { return !watched.contains(path); });
    std::ranges::copy_if(watched, std::back_inserter(gone), [&](const QString& path) { return !paths.contains(path); });
    if (!gone.isEmpty())
        watcher_.removePaths(gone);
    if (!added.isEmpty())
        watcher_.addPaths(added);
    if (index_.hosts != before)
        emit changed();
}

} // namespace muxora
