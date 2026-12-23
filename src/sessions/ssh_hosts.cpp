#include "ssh_hosts.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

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
        read(QFileInfo(configFile).absoluteFilePath());
    }

    SshConfigIndex index;

private:
    void read(const QString& path)
    {
        // Again it has nothing new to say, and files may include each other.
        const QString known = QFileInfo(path).canonicalFilePath();
        if (!known.isEmpty() && read_.contains(known))
            return;
        read_ << known;
        index.files << path;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            if (file.exists())
                index.unreadable << path;
            return;
        }
        const QString text = QString::fromUtf8(file.readAll()); // Without a byte order mark.
        if (file.error() != QFile::NoError)
            index.unreadable << path;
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
            } else if (parts.first().compare(u"Include"_s, Qt::CaseInsensitive) == 0) {
                for (const QString& pattern : parts.sliced(1))
                    include(pattern);
            }
        }
    }

    void include(QString pattern)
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
            read(directory.absoluteFilePath(name));
    }

    QString directory_;
    QStringList read_;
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
    connect(&watched_, &WatchedFiles::changed, this, &SshHosts::read);
    retry_.setSingleShot(true);
    retry_.setInterval(1000);
    connect(&retry_, &QTimer::timeout, this, &SshHosts::read);
    read();
}

void SshHosts::read()
{
    const SshConfigIndex before = index_;
    index_ = SshConfigIndex::read(configFile_);
    // What was written before the first watch began would go unnoticed.
    if (watched_.watch(index_.files)) {
        index_ = SshConfigIndex::read(configFile_);
        watched_.watch(index_.files);
    }
    if (!index_.unreadable.isEmpty()) {
        for (const QString& host : before.hosts) {
            if (!index_.hosts.contains(host))
                index_.hosts << host;
        }
        retry_.start();
    }
    if (index_.hosts != before.hosts || index_.unreadable != before.unreadable)
        emit changed();
}

} // namespace muxora
