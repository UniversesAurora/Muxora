#include "session_tree.hpp"

namespace muxora::session_tree {
namespace {

QList<Node>& children(QList<Node>& tree, const Path& folder)
{
    QList<Node>* nodes = &tree;
    for (const int position : folder)
        nodes = &(*nodes)[position].children;
    return *nodes;
}

Path parent(const Path& path)
{
    return path.first(path.size() - 1);
}

void collect(const QList<Node>& nodes, const Path& path, QList<Path>& found)
{
    found << path;
    for (int i = 0; i < nodes.size(); ++i) {
        if (nodes[i].id.isEmpty())
            collect(nodes[i].children, path + Path{i}, found);
    }
}

} // namespace

const Node* at(const QList<Node>& tree, const Path& path)
{
    const QList<Node>* nodes = &tree;
    const Node* node = nullptr;
    for (const int position : path) {
        if (position >= nodes->size())
            return nullptr;
        node = &nodes->at(position);
        nodes = &node->children;
    }
    return node;
}

Path find(const QList<Node>& tree, const QString& id)
{
    for (int i = 0; i < tree.size(); ++i) {
        if (tree[i].id == id)
            return {i};
        if (const Path within = tree[i].id.isEmpty() ? find(tree[i].children, id) : Path(); !within.isEmpty())
            return Path{i} + within;
    }
    return {};
}

QList<Path> folders(const QList<Node>& tree)
{
    QList<Path> found;
    collect(tree, {}, found);
    return found;
}

QStringList names(const QList<Node>& tree, const Path& path)
{
    QStringList result;
    for (qsizetype depth = 1; depth <= path.size(); ++depth)
        result << at(tree, path.first(depth))->name;
    return result;
}

void append(QList<Node>& tree, const Path& folder, const Node& node)
{
    children(tree, folder).append(node);
}

void rename(QList<Node>& tree, const Path& folder, const QString& name)
{
    children(tree, parent(folder))[folder.last()].name = name;
}

void setColor(QList<Node>& tree, const Path& folder, const QString& color)
{
    children(tree, parent(folder))[folder.last()].color = color;
}

QString effectiveColor(const QList<Node>& tree, const Path& path, const QString& ownColor)
{
    if (!ownColor.isEmpty())
        return ownColor;
    for (qsizetype depth = path.size() - 1; depth >= 1; --depth) {
        if (const Node* folder = at(tree, path.first(depth)); folder && !folder->color.isEmpty())
            return folder->color;
    }
    return {};
}

Path move(QList<Node>& tree, const Path& from, const Path& folder)
{
    if (folder.first(std::min(folder.size(), from.size())) == from)
        return {};
    append(tree, folder, Node(*at(tree, from))); // Behind the others, so `from` stays right.
    const int insertedIndex = int(children(tree, folder).size()) - 1;
    const Path fromParent = parent(from);
    children(tree, fromParent).removeAt(from.last());
    Path destination = folder;
    if (destination.size() >= fromParent.size() + 1
        && destination.first(fromParent.size()) == fromParent
        && destination[fromParent.size()] > from.last()) {
        --destination[fromParent.size()];
    }
    const int finalIndex = folder == fromParent ? insertedIndex - 1 : insertedIndex;
    return destination + Path{finalIndex};
}

void dissolve(QList<Node>& tree, const Path& folder)
{
    QList<Node>& around = children(tree, parent(folder));
    const QList<Node> within = around.takeAt(folder.last()).children;
    for (int i = 0; i < within.size(); ++i)
        around.insert(folder.last() + i, within[i]);
}

} // namespace muxora::session_tree
