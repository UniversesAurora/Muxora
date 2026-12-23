#pragma once

#include "app_session_store.hpp"

namespace muxora {

// Changes to the folders of AppSessionStore, to be given to its setTree().
namespace session_tree {

using Node = AppSessionStore::Node;
using Path = QList<int>; // Positions from the root on. Empty: the root itself.

// Null when there is none.
[[nodiscard]] const Node* at(const QList<Node>& tree, const Path& path);
// Of a session that is there.
[[nodiscard]] Path find(const QList<Node>& tree, const QString& id);
// Of each folder, the root first.
[[nodiscard]] QList<Path> folders(const QList<Node>& tree);
[[nodiscard]] QStringList names(const QList<Node>& tree, const Path& path);

// As the last one of a folder.
void append(QList<Node>& tree, const Path& folder, const Node& node);
void rename(QList<Node>& tree, const Path& folder, const QString& name);
// Nothing happens when a folder would end up in itself.
void move(QList<Node>& tree, const Path& from, const Path& folder);
// What was in it takes its place.
void dissolve(QList<Node>& tree, const Path& folder);

} // namespace session_tree
} // namespace muxora
