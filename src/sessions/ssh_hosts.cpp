#include "ssh_hosts.hpp"

#include "ssh/ssh_config_document.hpp"

namespace muxora {

SshConfigIndex SshConfigIndex::read(const QString& configFile, const QString& ignored)
{
    const auto docs = ssh::Documents::read(configFile);
    SshConfigIndex index{docs.aliases, docs.watched, docs.unreadable, docs.aliasFiles, docs.targets};
    if (!ignored.isEmpty()) {
        index.hosts.removeIf([&](const QString& host) {
            const auto& files = docs.aliasFiles.value(host);
            return files.size() == 1 && files.first() == ignored;
        });
        for (auto it = index.aliasFiles.begin(); it != index.aliasFiles.end();) {
            if (it->size() == 1 && it->first() == ignored)
                it = index.aliasFiles.erase(it);
            else
                ++it;
        }
    }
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
            if (!index_.hosts.contains(host)) {
                index_.hosts << host;
                if (const auto it = before.aliasFiles.constFind(host); it != before.aliasFiles.cend())
                    index_.aliasFiles.insert(host, *it);
            }
        }
        for (auto it = before.targets.cbegin(); it != before.targets.cend(); ++it) {
            if (!index_.targets.contains(it.key()))
                index_.targets.insert(it.key(), it.value());
        }
        retry_.start();
    }
    if (index_.hosts != before.hosts || index_.unreadable != before.unreadable
        || index_.aliasFiles != before.aliasFiles || index_.targets != before.targets)
        emit changed();
}

} // namespace muxora
