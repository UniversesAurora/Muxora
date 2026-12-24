#include "ssh_hosts.hpp"

#include "ssh/ssh_config_document.hpp"

namespace muxora {

SshConfigIndex SshConfigIndex::read(const QString& configFile, const QString& ignored)
{
    const auto docs = ssh::Documents::read(configFile);
    SshConfigIndex index{docs.aliases, docs.watched, docs.unreadable};
    QStringList left, others;
    for (auto it = docs.files.begin(); it != docs.files.end(); ++it)
        (it.key() == ignored ? left : others) << it->aliases();
    index.hosts.removeIf([&](const QString& host) { return left.contains(host) && !others.contains(host); });
    return index;
}

SshHosts::SshHosts(const QString& configFile, const QString& ignored, QObject* parent)
    : QObject(parent)
    , configFile_(configFile)
    , ignored_(ignored)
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
    index_ = SshConfigIndex::read(configFile_, ignored_);
    // What was written before the first watch began would go unnoticed.
    if (watched_.watch(index_.files)) {
        index_ = SshConfigIndex::read(configFile_, ignored_);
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
