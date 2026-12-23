#include "ssh_hosts.hpp"

#include "ssh_config/ssh_config_document.hpp"

namespace muxora {

SshConfigIndex SshConfigIndex::read(const QString& configFile)
{
    const auto docs = ssh::Documents::read(configFile);
    return {docs.aliases, docs.watched, docs.unreadable};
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
