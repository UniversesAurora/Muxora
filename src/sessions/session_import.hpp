#pragma once

#include "app_session_store.hpp"

namespace muxora {

// Reads the sessions that other programs keep. Passwords stay behind.
namespace session_import {

struct Result {
    QList<AppSessionStore::Session> sessions;
    QList<AppSessionStore::Node> tree; // All of them, in the folders they were in.
    int otherKinds = 0; // For what Muxora does not know, or cannot read.
    int unusable = 0;   // Without an address, or damaged.
    // Names of those that had a key or a proxy that does not work here.
    QStringList incomplete;
};

// `key` is where PuTTY keeps them, below HKEY_CURRENT_USER.
[[nodiscard]] Result putty(const QString& key);
[[nodiscard]] Result xshell(const QString& directory);
// A MobaXterm.ini or an exported .mxtsessions.
[[nodiscard]] Result mobaXterm(const QString& fileName);

// Where the programs usually keep them; empty when nothing is there.
[[nodiscard]] QString xshellDirectory();
[[nodiscard]] QString mobaXtermFile();

} // namespace session_import
} // namespace muxora
