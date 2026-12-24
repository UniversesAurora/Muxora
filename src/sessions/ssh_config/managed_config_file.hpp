#pragma once

#include "ssh_config_writer.hpp"

namespace muxora {
class AppSessionStore;
class SshHosts;
}

// Beginning and ending what ManagedConfigSync does in between.
namespace muxora::ssh {

[[nodiscard]] bool isManaged(const QString& path);

// A session that ssh would know by a name that a host of the user has already.
struct NameClash {
    QString session; // Its ID.
    QString alias;
};
[[nodiscard]] QList<NameClash> nameClashes(const AppSessionStore& store, const SshHosts& hosts);
enum class ClashChoice { Rename, LeaveOut, HideHost };
[[nodiscard]] bool settle(AppSessionStore& store, const NameClash& clash, ClashChoice choice, QString* error);

// Whether ssh, which reads `configFile`, also reads `path`.
[[nodiscard]] bool isIncluded(const QString& path, const QString& configFile);
// Both files are in one directory or below. Each empty when it worked.
[[nodiscard]] QString include(const QString& path, const QString& configFile, const WriteOptions& options);
[[nodiscard]] QString stopManaging(const QString& path, const WriteOptions& options);
// Also takes out the line that include() added. The backups stay.
[[nodiscard]] QString removeManaged(const QString& path, const QString& configFile, const WriteOptions& options);

} // namespace muxora::ssh
