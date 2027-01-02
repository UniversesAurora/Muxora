#include "sessions_page.hpp"

#include "agent_control.hpp"
#include "config_editor.hpp"
#include "icon_picker.hpp"
#include "session_dialog.hpp"
#include "sessions/session_options.hpp"
#include "ssh/ssh_config.hpp"
#include "terminal/connection_icons.hpp"
#include "terminal_setup.hpp"

#include <window_system/settings_registry.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QLocale>
#include <QPointer>
#include <algorithm>
#include <limits>
#include <numeric>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;
using Session = AppSessionStore::Session;

namespace {

const auto nameField = u"name"_s;
const auto muxoraGroupKey = u"group:muxora"_s;
const auto sshGroupKey = u"group:ssh"_s;
const auto localGroupKey = u"group:local"_s;
const auto sortManual = u"manual"_s;
const auto sortName = u"name"_s;
const auto sortRecent = u"recent"_s;
const QStringList& sortOrders()
{
    static const QStringList orders{sortManual, sortName, sortRecent};
    return orders;
}
const QStringList& importPrograms()
{
    static const QStringList programs{u"PuTTY"_s, u"Xshell"_s, u"MobaXterm"_s};
    return programs;
}
bool isXshell(const QString& program) { return program == "Xshell"_L1; }
constexpr int neverUsed = std::numeric_limits<int>::max();

} // namespace

QString SessionsPage::normalizedSortOrder(const QString& order)
{
    return sortOrders().contains(order) ? order : sortManual;
}

SessionsPage::SessionsPage(WindowManager& windows, QuickWorkspace& workspace, SessionCatalog& catalog, ConfigEditor& hosts,
                           TerminalSetup& terminals, const RecentServers& recent, Open open, SystemOf systemOf,
                           OpenSettings openSettings, const QString& sortOrder, SortChanged onSortChanged,
                           AgentControl* agent, QObject* parent)
    : ListModel(parent)
    , windows_(windows)
    , workspace_(workspace)
    , catalog_(catalog)
    , hosts_(hosts)
    , terminals_(terminals)
    , recent_(recent)
    , agent_(agent)
    , open_(std::move(open))
    , systemOf_(std::move(systemOf))
    , openSettings_(std::move(openSettings))
    , onSortChanged_(std::move(onSortChanged))
    , sortOrder_(normalizedSortOrder(sortOrder))
{
    connect(&catalog_, &SessionCatalog::changed, this, &SessionsPage::read);
    connect(&catalog_, &SessionCatalog::changed, this, &SessionsPage::problemChanged);
    connect(&terminals_.profiles(), &ProfileCatalog::changed, this, &SessionsPage::read);
    connect(&windows_.settings(), &SettingsRegistry::changed, this, [this](const QStringList& ids) {
        if (ids.contains(u"ssh.config.allowEditing"_s) || ids.contains(u"ssh.config.protectedFiles"_s)
            || ids.contains(u"tabs.colors"_s) || ids.contains(u"terminal.defaultProfile"_s))
            read();
    });
    read();
}

void SessionsPage::read()
{
    const std::optional<std::pair<Kind, QString>> kept = pendingSelection_
        ? std::exchange(pendingSelection_, {})
        : (row() ? std::optional(std::pair(row()->kind, row()->key)) : std::nullopt);
    QHash<QString, int> recentRanks;
    if (sortOrder_ == sortRecent) {
        const QStringList& recentList = recent_.references();
        recentRanks.reserve(recentList.size());
        for (int i = 0; i < recentList.size(); ++i)
            recentRanks.insert(recentList[i], i);
    }

    QList<Row> rows;
    const auto group = [&rows](const QString& key, const QString& name, const auto& add) {
        const auto header = rows.size();
        rows.append({.kind = Kind::Group, .name = name, .key = key});
        add();
        if (rows.size() == header + 1)
            rows.removeLast();
    };
    group(muxoraGroupKey, QCoreApplication::translate("Muxora", "Sessions of Muxora"),
          [&] { addRows(rows, catalog_.sessions().tree(), {}, recentRanks); });
    const QHash<QString, QString> readOnlyHosts = ConfigEditor::allowed(windows_.settings()) ? hosts_.protectedHosts() : QHash<QString, QString>{};
    group(sshGroupKey, u"SSH config"_s, [&] {
        struct HostItem {
            QString host;
            QString reference;
            bool favorite;
            int rank;
        };
        QList<HostItem> items;
        for (const QString& host : catalog_.hosts().names()) {
            if (!host.contains(filter_, Qt::CaseInsensitive))
                continue;
            const QString reference = SessionCatalog::hostReference(host);
            items.append({host, reference, catalog_.hostFavorite(host), recentRanks.value(reference, neverUsed)});
        }
        std::ranges::stable_sort(items, [this](const HostItem& a, const HostItem& b) {
            if (a.favorite != b.favorite)
                return a.favorite;
            if (sortOrder_ == sortName)
                return QString::localeAwareCompare(a.host, b.host) < 0;
            if (sortOrder_ == sortRecent)
                return a.rank != b.rank ? a.rank < b.rank : QString::localeAwareCompare(a.host, b.host) < 0;
            return false;
        });
        for (const HostItem& item : items) {
            const bool readOnly = readOnlyHosts.contains(item.host);
            const QString colorId = catalog_.hostColor(item.host);
            rows.append({.kind = Kind::Host, .name = item.host, .reference = item.reference,
                         .address = readOnly ? QCoreApplication::translate("Muxora", "Read-only") : QString(),
                         .symbol = symbol(SshTarget(), catalog_.hostIcon(item.host), systemOf_(item.reference)),
                         .key = item.host, .colorId = colorId, .color = resolveColor(colorId),
                         .readOnly = readOnly, .favorite = item.favorite});
        }
    });
    group(localGroupKey, QCoreApplication::translate("Muxora", "Local"), [&] {
        QList<TerminalProfile> profiles;
        for (const TerminalProfile& profile : terminals_.profiles().profiles()) {
            if (profile.name.contains(filter_, Qt::CaseInsensitive) || profile.commandLine.contains(filter_, Qt::CaseInsensitive))
                profiles.append(profile);
        }
        if (sortOrder_ == sortName) {
            std::ranges::stable_sort(profiles, [](const TerminalProfile& a, const TerminalProfile& b) {
                return QString::localeAwareCompare(a.name, b.name) < 0;
            });
        }
        const TerminalProfile* preferred = terminals_.profiles().preferred();
        const QString defaultId = preferred ? preferred->id : QString();
        for (const TerminalProfile& profile : profiles) {
            rows.append({.kind = Kind::Local, .name = profile.name, .reference = profile.id,
                         .address = profile.id == defaultId ? QCoreApplication::translate("Muxora", "Default") : QString(),
                         .symbol = connection_icons::resolveSymbol(profile.effectiveIcon(), u"terminal"_s),
                         .key = TerminalSetup::localSettingsPrefix + profile.id,
                         .colorId = profile.color, .color = resolveColor(profile.color)});
        }
    });
    current_ = -1;
    update(rows_, rows, [](const Row& a, const Row& b) { return a.kind == b.kind && a.key == b.key; }); // The view chooses a line of its own.
    const auto connectable = [](const Row& row) { return row.kind == Kind::Session || row.kind == Kind::Host || row.kind == Kind::Local; };
    const auto found = kept
        ? std::ranges::find_if(rows_, [&](const Row& r) { return r.kind == kept->first && r.key == kept->second; })
        : rows_.end();
    if (found != rows_.end() && (filter_.isEmpty() || connectable(*found))) {
        current_ = int(found - rows_.begin());
    } else if (!filter_.isEmpty()) {
        const auto first = std::ranges::find_if(rows_, connectable);
        current_ = first == rows_.end() ? -1 : int(first - rows_.begin());
    }
    emit currentChanged();
}

QString SessionsPage::folderKey(const QList<session_tree::Node>& tree, const session_tree::Path& path)
{
    QStringList parts;
    parts.reserve(path.size());
    const QList<session_tree::Node>* siblings = &tree;
    for (const int position : path) {
        const session_tree::Node& node = siblings->at(position);
        int sameNameBefore = 0;
        for (int i = 0; i < position; ++i) {
            if (siblings->at(i).id.isEmpty() && siblings->at(i).name == node.name)
                ++sameNameBefore;
        }
        parts << node.name + u'\x1f' + QString::number(sameNameBefore);
        siblings = &node.children;
    }
    return u"folder:"_s + parts.join(u'\n');
}

void SessionsPage::remapClosedFolders(const QList<session_tree::Node>& before, const QList<session_tree::Node>& after,
                                      const std::function<std::optional<session_tree::Path>(const session_tree::Path&)>& mapPath)
{
    if (closed_.isEmpty())
        return;
    QSet<QString> next;
    for (const session_tree::Path& path : session_tree::folders(before)) {
        if (path.isEmpty() || !closed_.contains(folderKey(before, path)))
            continue;
        if (const auto mapped = mapPath(path); mapped && !mapped->isEmpty() && session_tree::at(after, *mapped))
            next.insert(folderKey(after, *mapped));
    }
    closed_ = std::move(next);
}

int SessionsPage::recentRank(const session_tree::Node& node, const QHash<QString, int>& recentRanks) const
{
    if (!node.id.isEmpty())
        return recentRanks.value(SessionCatalog::reference(node.id), neverUsed);
    int best = neverUsed;
    for (const auto& child : node.children)
        best = std::min(best, recentRank(child, recentRanks));
    return best;
}

void SessionsPage::addRows(QList<Row>& rows, const QList<session_tree::Node>& nodes, const session_tree::Path& path,
                           const QHash<QString, int>& recentRanks)
{
    const auto& sessions = catalog_.sessions().sessions();
    QList<int> order(nodes.size());
    std::iota(order.begin(), order.end(), 0);
    struct SortKey {
        bool favorite = false;
        int rank = neverUsed;
        QString name;
    };
    QList<SortKey> keys;
    keys.reserve(nodes.size());
    for (const auto& node : nodes) {
        if (node.id.isEmpty()) {
            keys.append({false, sortOrder_ == sortRecent ? recentRank(node, recentRanks) : neverUsed, node.name});
        } else {
            const Session& session = sessions[node.id];
            keys.append({session.favorite,
                         sortOrder_ == sortRecent ? recentRanks.value(SessionCatalog::reference(session.id), neverUsed) : neverUsed,
                         session.name});
        }
    }
    std::ranges::stable_sort(order, [this, &keys](int a, int b) {
        const SortKey& ka = keys[a];
        const SortKey& kb = keys[b];
        if (ka.favorite != kb.favorite)
            return ka.favorite;
        if (sortOrder_ == sortName)
            return QString::localeAwareCompare(ka.name, kb.name) < 0;
        if (sortOrder_ == sortRecent)
            return ka.rank != kb.rank ? ka.rank < kb.rank : QString::localeAwareCompare(ka.name, kb.name) < 0;
        return false;
    });

    for (const int i : order) {
        const session_tree::Path here = path + session_tree::Path{i};
        if (nodes[i].id.isEmpty()) {
            const QString key = folderKey(catalog_.sessions().tree(), here);
            const bool open = !filter_.isEmpty() || !closed_.contains(key);
            const auto before = rows.size();
            const QString& colorId = nodes[i].color;
            rows.append({.kind = Kind::Folder, .name = nodes[i].name, .symbol = u"folder"_s, .path = here, .key = key,
                         .colorId = colorId, .color = resolveColor(colorId), .open = open});
            if (open)
                addRows(rows, nodes[i].children, here, recentRanks);
            if (!filter_.isEmpty() && rows.size() == before + 1) // Nothing in it was found.
                rows.removeLast();
            continue;
        }
        const Session& session = sessions[nodes[i].id];
        const QString address = session_target::text(session.target);
        const QString reference = SessionCatalog::reference(session.id);
        if (session.name.contains(filter_, Qt::CaseInsensitive) || address.contains(filter_, Qt::CaseInsensitive))
            rows.append({.kind = Kind::Session, .name = session.name, .reference = reference, .address = address,
                         .symbol = symbol(session.target, session.icon, systemOf_(reference)),
                         .path = here, .key = reference, .colorId = session.color, .color = resolveColor(session.color),
                         .favorite = session.favorite});
    }
}

int SessionsPage::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : int(rows_.size());
}

QColor SessionsPage::resolveColor(const QString& colorId) const
{
    if (colorId.isEmpty())
        return Qt::transparent;
    const auto preset = windows_.tabColorPreset(colorId);
    return preset ? preset->groupActive.line : QColor(Qt::transparent);
}

QHash<int, QByteArray> SessionsPage::roleNames() const
{
    return {{Qt::UserRole, "kind"}, {Qt::UserRole + 1, "name"}, {Qt::UserRole + 2, "address"},
            {Qt::UserRole + 3, "depth"}, {Qt::UserRole + 4, "open"}, {Qt::UserRole + 5, "symbol"},
            {Qt::UserRole + 6, "favorite"}, {Qt::UserRole + 7, "color"}};
}

QVariant SessionsPage::data(const QModelIndex& index, int role) const
{
    if (!index.isValid())
        return {};
    const Row& row = rows_[index.row()];
    switch (role - Qt::UserRole) {
    case 0: return QStringList{u"group"_s, u"folder"_s, u"session"_s, u"host"_s, u"local"_s}[int(row.kind)];
    case 1: return row.name;
    case 2: return row.address;
    case 3: return std::max(0, int(row.path.size()) - 1);
    case 4: return row.open;
    case 5: return row.symbol;
    case 6: return row.favorite;
    case 7: return row.color;
    }
    return {};
}

QString SessionsPage::symbol(const SessionTarget& target)
{
    return std::holds_alternative<SerialTarget>(target) ? u"connect"_s : u"server"_s;
}

QString SessionsPage::symbol(const SessionTarget& target, const QString& icon, const QString& system)
{
    const QString usual = symbol(target);
    return icon.isEmpty() ? connection_icons::osSymbol(system, usual) : connection_icons::resolveSymbol(icon, usual);
}

void SessionsPage::setCurrent(int row)
{
    row = row >= 0 && row < rows_.size() ? row : -1;
    if (std::exchange(current_, row) != row)
        emit currentChanged();
}

void SessionsPage::setFilter(const QString& filter)
{
    if (std::exchange(filter_, filter) == filter)
        return;
    if (!filter_.isEmpty())
        current_ = -1; // Pick the first connectable match for the new filter.
    read();
    emit filterChanged();
}

void SessionsPage::setSortOrder(const QString& order)
{
    const QString normalized = normalizedSortOrder(order);
    if (std::exchange(sortOrder_, normalized) == normalized)
        return;
    if (onSortChanged_)
        onSortChanged_(sortOrder_);
    read();
    emit sortOrderChanged();
}

bool SessionsPage::canDrag(int index) const
{
    if (index < 0 || index >= rows_.size())
        return false;
    const Kind kind = rows_[index].kind;
    return kind == Kind::Session || kind == Kind::Folder;
}

std::optional<session_tree::Path> SessionsPage::dropDestination(int fromRow, int targetRow) const
{
    if (!canDrag(fromRow) || targetRow < 0 || targetRow >= rows_.size() || fromRow == targetRow)
        return {};
    const Row& from = rows_[fromRow];
    const Row& target = rows_[targetRow];
    session_tree::Path destination;
    if (target.kind == Kind::Folder)
        destination = target.path;
    else if (target.kind == Kind::Session)
        destination = target.path.first(target.path.size() - 1);
    else if (target.kind == Kind::Group && target.key == muxoraGroupKey)
        destination = {};
    else
        return {};
    if (from.kind == Kind::Folder && destination.size() >= from.path.size()
        && destination.first(from.path.size()) == from.path)
        return {};
    if (from.path.first(from.path.size() - 1) == destination)
        return {};
    return destination;
}

bool SessionsPage::canDrop(int fromRow, int targetRow) const
{
    return dropDestination(fromRow, targetRow).has_value();
}

void SessionsPage::dropRow(int fromRow, int targetRow)
{
    if (const auto destination = dropDestination(fromRow, targetRow))
        moveRow(catalog_.sessions().tree(), rows_[fromRow], *destination);
}

bool SessionsPage::moveRow(const QList<session_tree::Node>& before, const Row moved, const session_tree::Path& destination)
{
    QList<session_tree::Node> after = before;
    const session_tree::Path movedTo = session_tree::move(after, moved.path, destination);
    if (movedTo.isEmpty())
        return false;
    const QSet<QString> closedBefore = closed_;
    const session_tree::Path fromParent = moved.path.first(moved.path.size() - 1);
    remapClosedFolders(before, after, [&](const session_tree::Path& oldPath) -> std::optional<session_tree::Path> {
        if (oldPath.size() >= moved.path.size() && oldPath.first(moved.path.size()) == moved.path)
            return movedTo + oldPath.sliced(moved.path.size());
        session_tree::Path adjusted = oldPath;
        if (adjusted.size() > fromParent.size()
            && adjusted.first(fromParent.size()) == fromParent
            && adjusted[fromParent.size()] > moved.path.last()) {
            --adjusted[fromParent.size()];
        }
        return adjusted;
    });
    pendingSelection_ = {moved.kind, moved.kind == Kind::Folder ? folderKey(after, movedTo) : moved.key};
    if (!change(before, [&](auto& tree) { session_tree::move(tree, moved.path, destination); })) {
        closed_ = closedBefore;
        pendingSelection_.reset();
        return false;
    }
    return true;
}

bool SessionsPage::is(std::initializer_list<Kind> kinds) const
{
    return row() && std::ranges::find(kinds, row()->kind) != kinds.end();
}

session_tree::Path SessionsPage::folder() const
{
    if (is({Kind::Folder}))
        return row()->path;
    return is({Kind::Session}) ? row()->path.first(row()->path.size() - 1) : session_tree::Path();
}

void SessionsPage::activate()
{
    if (is({Kind::Session, Kind::Host})) {
        open_(row()->reference, false);
    } else if (is({Kind::Local})) {
        terminals_.open(windows_.context().window, row()->reference, {});
    } else if (is({Kind::Folder})) {
        if (!filter_.isEmpty())
            return; // Folders stay open while searching; leave their collapsed state alone.
        if (const QString key = row()->key; !closed_.remove(key))
            closed_.insert(key);
        read();
    }
}

void SessionsPage::connectQuickly()
{
    windows_.execute(u"ssh.connect"_s);
}

void SessionsPage::openInWindow()
{
    if (is({Kind::Local}))
        terminals_.open(windows_.createWindow(), row()->reference, {});
    else
        open_(row()->reference, true);
}

void SessionsPage::openAll()
{
    QStringList references;
    const auto collect = [&](const auto& self, const session_tree::Node& node) -> void {
        if (!node.id.isEmpty())
            references << SessionCatalog::reference(node.id);
        for (const auto& child : node.children)
            self(self, child);
    };
    collect(collect, *session_tree::at(catalog_.sessions().tree(), row()->path));
    for (const QString& reference : std::as_const(references))
        open_(reference, false);
}

void SessionsPage::tell(WindowManager& windows, const QString& problem)
{
    windows.setStatus(windows.context().window, problem);
}

bool SessionsPage::change(QList<session_tree::Node> tree, const std::function<void(QList<session_tree::Node>&)>& change)
{
    QString error = QCoreApplication::translate("Muxora", "The folders have changed meanwhile.");
    const bool same = tree == catalog_.sessions().tree(); // Else what is to change may be another one.
    change(tree);
    if (!same || !catalog_.sessions().setTree(tree, &error)) {
        tell(windows_, error);
        return false;
    }
    return true;
}

void SessionsPage::create()
{
    editSession(windows_, catalog_, {}, folder(), agent_);
}

void SessionsPage::runNewSession()
{
    if (!windows_.execute(u"sessions.new"_s))
        create();
}

void SessionsPage::hostDetails()
{
    if (is({Kind::Host}))
        hosts_.details(row()->name);
}

void SessionsPage::openHostInEditor()
{
    if (is({Kind::Host}))
        hosts_.openInEditor(row()->name);
}

void SessionsPage::edit()
{
    if (is({Kind::Host})) {
        hosts_.edit(row()->name);
        return;
    }
    editSession(windows_, catalog_, catalog_.sessions().sessions()[SessionCatalog::sessionId(row()->reference)], {}, agent_);
}

void SessionsPage::openSettings()
{
    if (is({Kind::Local})) {
        terminals_.openProfileSettings(windows_.context().window, row()->reference);
        return;
    }
    if (is({Kind::Session, Kind::Host}) && openSettings_)
        openSettings_(row()->reference);
}

void SessionsPage::toggleFavorite()
{
    if (!is({Kind::Session, Kind::Host}))
        return;
    if (QString error; !catalog_.setFavorite(row()->reference, !row()->favorite, &error))
        tell(windows_, error);
}

void SessionsPage::chooseSort()
{
    PickRequest request;
    request.name = u"SortPicker"_s;
    request.title = QCoreApplication::translate("Muxora", "Sort sessions");
    request.placeholder = QCoreApplication::translate("Muxora", "Search for a sort order…");
    const QString current = QCoreApplication::translate("Muxora", "Current");
    request.items = {
        {sortManual, QCoreApplication::translate("Muxora", "Default order"), sortOrder_ == sortManual ? current : QString(), {}},
        {sortName, QCoreApplication::translate("Muxora", "Name"), sortOrder_ == sortName ? current : QString(), {}},
        {sortRecent, QCoreApplication::translate("Muxora", "Recently used"), sortOrder_ == sortRecent ? current : QString(), {}},
    };
    request.picked = [self = QPointer(this)](const QString& order) {
        if (self)
            self->setSortOrder(order);
    };
    workspace_.pick(windows_.context().window, std::move(request));
}

bool SessionsPage::applyColorTo(const Row& target, const QList<session_tree::Node>& treeBefore, const QString& colorId)
{
    if (!colorId.isEmpty() && !windows_.tabColorPreset(colorId))
        return false;
    if (target.kind == Kind::Folder)
        return change(treeBefore, [&](auto& tree) { session_tree::setColor(tree, target.path, colorId); });
    if (target.kind == Kind::Local) {
        if (QString error; !terminals_.profiles().setColor(target.reference, colorId, &error)) {
            tell(windows_, error);
            return false;
        }
        return true;
    }
    if (QString error; !catalog_.setColor(target.reference, colorId, &error)) {
        tell(windows_, error);
        return false;
    }
    return true;
}

bool SessionsPage::applyColor(const QString& colorId)
{
    if (!is({Kind::Session, Kind::Host, Kind::Folder, Kind::Local}))
        return false;
    return applyColorTo(*row(), catalog_.sessions().tree(), colorId);
}

void SessionsPage::chooseColor()
{
    if (!is({Kind::Session, Kind::Host, Kind::Folder, Kind::Local}))
        return;
    const Row target = *row();
    const QList<session_tree::Node> treeBefore = catalog_.sessions().tree();
    PickRequest request;
    request.name = u"ColorPicker"_s;
    request.title = QCoreApplication::translate("Muxora", "Choose a tag color");
    request.placeholder = QCoreApplication::translate("Muxora", "Search for a color…");
    const QString current = QCoreApplication::translate("Muxora", "Current");
    // Index picker items numerically so a custom preset with id "default" does
    // not collide with clearing the color.
    QStringList colorIds{QString()};
    request.items.append({u"0"_s, QCoreApplication::translate("Muxora", "Default color"),
                          target.colorId.isEmpty() ? current : QString(), {}});
    for (const TabColorPreset& preset : windows_.tabAppearance().colors) {
        const QString itemId = QString::number(colorIds.size());
        colorIds.append(preset.id);
        request.items.append({itemId, tabColorDisplayName(preset), preset.id == target.colorId ? current : QString(), {}});
    }
    request.picked = [self = QPointer(this), target, treeBefore, colorIds](const QString& id) {
        bool ok = false;
        const int index = id.toInt(&ok);
        if (self && ok && index >= 0 && index < colorIds.size())
            self->applyColorTo(target, treeBefore, colorIds[index]);
    };
    workspace_.pick(windows_.context().window, std::move(request));
}

bool SessionsPage::applyIcon(const QString& icon)
{
    if (is({Kind::Local}))
        return terminals_.setProfileIcon(windows_.context().window, row()->reference, icon);
    if (is({Kind::Session, Kind::Host}))
        return applyIcon(windows_, catalog_, row()->reference, icon);
    return false;
}

bool SessionsPage::applyIcon(WindowManager& windows, SessionCatalog& catalog, const QString& reference, const QString& icon)
{
    if (!catalog.find(reference) && catalog.configuredHost(reference).isEmpty())
        return false;
    QString error;
    if (!catalog.setIcon(reference, icon, &error)) {
        tell(windows, error);
        return false;
    }
    return true;
}

void SessionsPage::chooseIcon()
{
    if (is({Kind::Local})) {
        terminals_.chooseProfileIcon(windows_.context().window, row()->reference);
        return;
    }
    chooseIcon(windows_, workspace_, catalog_, row()->reference, systemOf_(row()->reference));
}

void SessionsPage::chooseIcon(WindowManager& windows, QuickWorkspace& workspace, SessionCatalog& catalog, const QString& reference, const QString& system)
{
    SessionTarget target = SshTarget();
    if (const auto server = catalog.find(reference)) {
        target = server->target;
    } else if (catalog.configuredHost(reference).isEmpty()) {
        return;
    }
    pickConnectionIcon(workspace, windows.context().window, &catalog, symbol(target, {}, system), [&windows, &catalog, reference](const QString& icon) {
        applyIcon(windows, catalog, reference, icon);
    });
}

// Of a host, what its configuration says now. That may run commands, so it
// takes a while.
void SessionsPage::copy()
{
    if (is({Kind::Local})) {
        terminals_.duplicateProfile(row()->reference);
        return;
    }
    if (is({Kind::Session})) {
        Session session = catalog_.sessions().sessions()[SessionCatalog::sessionId(row()->reference)];
        session = {.name = session.name, .target = session.target, .options = session.options,
                   .settings = session.settings, .icon = session.icon, .color = session.color};
        editSession(windows_, catalog_, session, folder(), agent_);
        return;
    }
    const auto server = catalog_.find(row()->reference); // Hosts are always for SSH.
    if (!server) {
        tell(windows_, QCoreApplication::translate("Muxora", "This host cannot be connected to: %1").arg(row()->name));
        return;
    }
    copying_ = std::jthread([self = QPointer(this), server = *server](const std::stop_token& stop) {
        Session session = session_options::copyOf(SshConfig::resolve(std::get<SshTarget>(server.target), stop));
        session.name = server.name;
        session.settings = server.settings;
        session.icon = server.icon;
        session.color = server.color;
        QMetaObject::invokeMethod(qApp, [self, session] {
            if (self)
                editSession(self->windows_, self->catalog_, session, {}, self->agent_);
        });
    });
}

void SessionsPage::setDefaultLocal()
{
    if (is({Kind::Local}))
        windows_.settings().setValue(u"terminal.defaultProfile"_s, row()->reference);
}

void SessionsPage::openLocalFolder()
{
    if (is({Kind::Local}))
        terminals_.openProfileFolder(windows_.context().window, row()->reference);
}

void SessionsPage::hideLocal()
{
    if (!is({Kind::Local}))
        return;
    if (QString error; !terminals_.profiles().setHidden(row()->reference, true, &error))
        tell(windows_, error);
}

void SessionsPage::nameFolder(const QString& title, const QString& name, const std::function<void(const QString&)>& named)
{
    DialogRequest request;
    request.name = u"FolderDialog"_s;
    request.title = title;
    request.fields = {{nameField, QCoreApplication::translate("Muxora", "Name"), DialogField::Kind::Text, name}};
    request.minimumSize = QSize(320, 0);
    request.acceptable = [](const QVariantMap& values) { return !values.value(nameField).toString().trimmed().isEmpty(); };
    request.accepted = [self = QPointer(this), named](const QVariantMap& values) {
        if (self)
            named(values.value(nameField).toString().trimmed());
    };
    windows_.openDialog(windows_.context().window, std::move(request));
}

void SessionsPage::addFolder()
{
    nameFolder(QCoreApplication::translate("Muxora", "New folder"), {}, [this, before = catalog_.sessions().tree(), folder = folder()](const QString& name) {
        change(before, [&](auto& tree) { session_tree::append(tree, folder, {.name = name}); });
    });
}

void SessionsPage::rename()
{
    nameFolder(QCoreApplication::translate("Muxora", "Rename the folder"), row()->name, [this, before = catalog_.sessions().tree(), folder = row()->path](const QString& name) {
        QList<session_tree::Node> after = before;
        session_tree::rename(after, folder, name);
        const QSet<QString> closedBefore = closed_;
        remapClosedFolders(before, after, [](const session_tree::Path& path) { return path; });
        pendingSelection_ = {Kind::Folder, folderKey(after, folder)};
        if (!change(before, [&](auto& tree) { session_tree::rename(tree, folder, name); })) {
            closed_ = closedBefore;
            pendingSelection_.reset();
        }
    });
}

void SessionsPage::renameHost()
{
    hosts_.rename(row()->name);
}

bool SessionsPage::moveToFolder(const QString& folder)
{
    if (!is({Kind::Session, Kind::Folder}))
        return false;
    const QList<session_tree::Node> tree = catalog_.sessions().tree();
    const QList<session_tree::Path> folders = session_tree::folders(tree);
    const auto found = std::ranges::find_if(folders, [&](const session_tree::Path& path) {
        return (path.isEmpty() ? QString() : session_tree::names(tree, path).join(u'/')) == folder;
    });
    return found != folders.end() && moveRow(tree, *row(), *found);
}

void SessionsPage::move()
{
    const Row moved = *row();
    const QList<session_tree::Node> tree = catalog_.sessions().tree();
    const QList<session_tree::Path> folders = session_tree::folders(tree);
    PickRequest request;
    request.name = u"FolderPicker"_s;
    request.title = QCoreApplication::translate("Muxora", "Move to a folder");
    request.placeholder = QCoreApplication::translate("Muxora", "Search for a folder…");
    for (int i = 0; i < folders.size(); ++i)
        request.items.append({QString::number(i), folders[i].isEmpty() ? QCoreApplication::translate("Muxora", "No folder")
                                                                       : session_tree::names(tree, folders[i]).join(u" / "_s), {}, u"folder"_s});
    request.picked = [self = QPointer(this), tree, folders, moved](const QString& id) {
        if (self)
            self->moveRow(tree, moved, folders[id.toInt()]);
    };
    workspace_.pick(windows_.context().window, std::move(request));
}

void SessionsPage::remove()
{
    if (is({Kind::Folder})) {
        const session_tree::Path target = row()->path;
        const QList<session_tree::Node> before = catalog_.sessions().tree();
        QList<session_tree::Node> after = before;
        const int childCount = int(session_tree::at(before, target)->children.size());
        session_tree::dissolve(after, target);
        const QSet<QString> closedBefore = closed_;
        const session_tree::Path parentPath = target.first(target.size() - 1);
        remapClosedFolders(before, after, [&](const session_tree::Path& oldPath) -> std::optional<session_tree::Path> {
            if (oldPath == target)
                return std::nullopt;
            if (oldPath.size() > target.size() && oldPath.first(target.size()) == target) {
                session_tree::Path promoted = parentPath;
                promoted.append(target.last() + oldPath[target.size()]);
                promoted += oldPath.sliced(target.size() + 1);
                return promoted;
            }
            session_tree::Path adjusted = oldPath;
            if (adjusted.size() > parentPath.size()
                && adjusted.first(parentPath.size()) == parentPath
                && adjusted[parentPath.size()] > target.last()) {
                adjusted[parentPath.size()] += childCount - 1;
            }
            return adjusted;
        });
        if (!change(before, [&](auto& tree) { session_tree::dissolve(tree, target); }))
            closed_ = closedBefore;
        return;
    }
    if (is({Kind::Host})) {
        if (ConfigEditor::allowed(windows_.settings()) && !row()->readOnly)
            hosts_.remove(row()->name);
        return;
    }
    QString error;
    if (!catalog_.sessions().remove(SessionCatalog::sessionId(row()->reference), &error))
        tell(windows_, error);
}

bool SessionsPage::restoreDeleted(const AppSessionStore::Deleted& item)
{
    QString error;
    if (!catalog_.sessions().restore(item, &error)) {
        tell(windows_, error);
        return false;
    }
    return true;
}

bool SessionsPage::restoreSession(const QString& id)
{
    if (id.isEmpty())
        return false;
    const QList<AppSessionStore::Deleted> deleted = catalog_.sessions().deleted();
    const auto found = std::ranges::find_if(deleted, [&](const AppSessionStore::Deleted& item) { return item.session.id == id; });
    return found != deleted.end() && restoreDeleted(*found);
}

void SessionsPage::restore()
{
    PickRequest request;
    request.name = u"DeletedPicker"_s;
    request.title = QCoreApplication::translate("Muxora", "Deleted sessions");
    request.placeholder = QCoreApplication::translate("Muxora", "Search for a name or an address…");
    const QList<AppSessionStore::Deleted> deleted = catalog_.sessions().deleted();
    for (int i = 0; i < deleted.size(); ++i)
        request.items.append({QString::number(i), deleted[i].session.name,
                              u"%1 · %2"_s.arg(session_target::text(deleted[i].session.target), QLocale().toString(deleted[i].at.toLocalTime(), QLocale::ShortFormat)),
                              symbol(deleted[i].session.target, deleted[i].session.icon, {})});
    request.picked = [self = QPointer(this), deleted](const QString& id) {
        if (self)
            self->restoreDeleted(deleted[id.toInt()]);
    };
    workspace_.pick(windows_.context().window, std::move(request));
}

void SessionsPage::import(const QString& program, const session_import::Result& found)
{
    AppSessionStore& store = catalog_.sessions();
    QList<session_tree::Node> tree = store.tree();
    QString error;
    if (!found.sessions.isEmpty()) {
        session_tree::append(tree, {}, {.name = program, .children = found.tree});
        if (!store.insert(found.sessions, &error) || !store.setTree(tree, &error)) {
            tell(windows_, error);
            return;
        }
    }
    QStringList lines{QCoreApplication::translate("Muxora", "Sessions imported: %1").arg(found.sessions.size())};
    if (found.otherKinds > 0)
        lines << QCoreApplication::translate("Muxora", "Left out, as Muxora cannot open or read their kind: %1").arg(found.otherKinds);
    if (found.unusable > 0)
        lines << QCoreApplication::translate("Muxora", "Left out, as they have no valid address: %1").arg(found.unusable);
    if (!found.incomplete.isEmpty())
        lines << QString() << QCoreApplication::translate("Muxora", "The proxy or key of these does not work here and has to be changed: %1").arg(found.incomplete.join(u", "_s));
    DialogRequest request;
    request.name = u"ImportedDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Import sessions");
    request.text = lines.join(u'\n');
    request.cancellable = false;
    windows_.openDialog(windows_.context().window, std::move(request));
}

bool SessionsPage::startImport(const QString& program, const std::optional<QString>& path)
{
    if (program == "PuTTY"_L1) {
        if (path)
            return false;
        import(program, session_import::putty(u"Software/SimonTatham/PuTTY/Sessions"_s));
        return true;
    }
    if (path)
        return importFromPath(program, *path);
    importFrom(program);
    return true;
}

void SessionsPage::chooseImport()
{
    PickRequest request;
    request.name = u"ImportPicker"_s;
    request.title = QCoreApplication::translate("Muxora", "Import sessions");
    request.placeholder = QCoreApplication::translate("Muxora", "Search for a program…");
    for (const QString& program : importPrograms())
        request.items.append({program, program, {}, {}});
    request.picked = [self = QPointer(this)](const QString& program) {
        if (self)
            self->startImport(program);
    };
    workspace_.pick(windows_.context().window, std::move(request));
}

bool SessionsPage::importFromPath(const QString& program, const QString& rawPath)
{
    const QString place = rawPath.trimmed();
    const bool xshell = isXshell(program);
    const QFileInfo info(place);
    if (!(xshell ? info.isDir() : info.isFile()))
        return false;
    import(program, xshell ? session_import::xshell(place) : session_import::mobaXterm(place));
    return true;
}

void SessionsPage::importFrom(const QString& program)
{
    const bool xshell = isXshell(program);
    DialogRequest request;
    request.name = u"ImportDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Import sessions from %1").arg(program);
    request.fields = {{nameField, xshell ? QCoreApplication::translate("Muxora", "Folder with .xsh files")
                                         : QCoreApplication::translate("Muxora", "MobaXterm.ini or an exported .mxtsessions file"),
                       DialogField::Kind::Text, QDir::toNativeSeparators(xshell ? session_import::xshellDirectory() : session_import::mobaXtermFile())}};
    request.acceptText = QCoreApplication::translate("Muxora", "Import");
    request.minimumSize = QSize(460, 0);
    request.acceptable = [xshell](const QVariantMap& values) {
        const QFileInfo place(values.value(nameField).toString().trimmed());
        return xshell ? place.isDir() : place.isFile();
    };
    request.accepted = [self = QPointer(this), program](const QVariantMap& values) {
        if (self)
            self->importFromPath(program, values.value(nameField).toString());
    };
    windows_.openDialog(windows_.context().window, std::move(request));
}

void SessionsPage::addCommands(WindowManager& windows, SessionCatalog& catalog, ConfigEditor& hosts, const QString& contentType,
                               const std::function<SessionsPage*(const CommandContext&)>& at, AgentControl* agent)
{
    const QString moreMenu = QCoreApplication::translate("Muxora", "More");
    int order = 0;
    // `allowed`: hosts only once the user lets Muxora change them.
    auto addWithArgs = [&](const QString& id, const QString& title, std::initializer_list<Kind> kinds,
                           std::function<bool(SessionsPage*, const CommandContext&)> run,
                           QVector<CommandArgument> arguments, bool allowed = true, bool startsGroup = false, QStringList path = {}) {
        const auto kindMatches = [at, kinds = std::vector(kinds)](const CommandContext& context) {
            const SessionsPage* page = at(context);
            return page && (kinds.empty() || (page->row() && std::ranges::find(kinds, page->row()->kind) != kinds.end()));
        };
        windows.commands().add({.id = id, .title = title, .category = u"ssh"_s,
                                .enabled = [at, kindMatches, allowed, &settings = windows.settings()](const CommandContext& context) {
                                    const SessionsPage* page = at(context);
                                    return kindMatches(context)
                                        && (allowed || !page->is({Kind::Host}) || (ConfigEditor::allowed(settings) && !page->row()->readOnly));
                                },
                                .execute = [at, run = std::move(run)](const CommandContext& context) { return run(at(context), context); },
                                .contextMenus = {{ContextMenuTarget::Pane, std::move(path), contentType, order++, startsGroup}},
                                .visible = kindMatches,
                                .arguments = std::move(arguments)});
    };
    auto add = [&](const QString& id, const QString& title, std::initializer_list<Kind> kinds, void (SessionsPage::*run)(),
                   bool allowed = true, bool startsGroup = false, QStringList path = {}) {
        addWithArgs(id, title, kinds,
                    [run](SessionsPage* page, const CommandContext&) {
                        (page->*run)();
                        return true;
                    },
                    {}, allowed, startsGroup, std::move(path));
    };
    // The line above one that is not shown goes to the next that is.
    add(u"sessions.open"_s, QCoreApplication::translate("Muxora", "Connect"), {Kind::Session, Kind::Host}, &SessionsPage::activate);
    add(u"sessions.openInWindow"_s, QCoreApplication::translate("Muxora", "Connect in new window"), {Kind::Session, Kind::Host}, &SessionsPage::openInWindow);
    add(u"sessions.openLocal"_s, QCoreApplication::translate("Muxora", "Open"), {Kind::Local}, &SessionsPage::activate);
    add(u"sessions.openLocalInWindow"_s, QCoreApplication::translate("Muxora", "Open in new window"), {Kind::Local}, &SessionsPage::openInWindow);
    add(u"sessions.openAll"_s, QCoreApplication::translate("Muxora", "Connect all in folder"), {Kind::Folder}, &SessionsPage::openAll);
    add(u"sessions.hostDetails"_s, QCoreApplication::translate("Muxora", "Details…"), {Kind::Host}, &SessionsPage::hostDetails, true, true);
    add(u"sessions.edit"_s, QCoreApplication::translate("Muxora", "Edit…"), {Kind::Session, Kind::Host}, &SessionsPage::edit, false, false);
    add(u"sessions.renameHost"_s, QCoreApplication::translate("Muxora", "Rename host…"), {Kind::Host}, &SessionsPage::renameHost, false);
    add(u"sessions.renameFolder"_s, QCoreApplication::translate("Muxora", "Rename folder…"), {Kind::Folder}, &SessionsPage::rename);
    add(u"sessions.settings"_s, QCoreApplication::translate("Muxora", "Settings…"), {Kind::Session, Kind::Host, Kind::Local}, &SessionsPage::openSettings);
    add(u"sessions.favorite"_s, QCoreApplication::translate("Muxora", "Toggle favorite"), {Kind::Session, Kind::Host}, &SessionsPage::toggleFavorite, true, true);
    addWithArgs(u"sessions.color"_s, QCoreApplication::translate("Muxora", "Tag color…"),
                {Kind::Session, Kind::Host, Kind::Folder, Kind::Local},
                [](SessionsPage* page, const CommandContext& context) {
                    if (context.args.contains(u"color"_s))
                        return page->applyColor(context.args.value(u"color"_s).toString());
                    page->chooseColor();
                    return true;
                },
                {{u"color"_s, CommandArgument::Type::Id,
                  QCoreApplication::translate("Muxora", "Tab color preset ID (empty for default); asks when omitted.")}});
    addWithArgs(u"sessions.icon"_s, QCoreApplication::translate("Muxora", "Change icon…"),
                {Kind::Session, Kind::Host, Kind::Local},
                [](SessionsPage* page, const CommandContext& context) {
                    if (context.args.contains(u"icon"_s))
                        return page->applyIcon(context.args.value(u"icon"_s).toString());
                    page->chooseIcon();
                    return true;
                },
                {{u"icon"_s, CommandArgument::Type::Text,
                  QCoreApplication::translate("Muxora", "Icon ID (empty for automatic); asks when omitted."),
                  connectionIconIds()}});
    const auto localKind = [at](const CommandContext& context) {
        const SessionsPage* page = at(context);
        return page && page->is({Kind::Local});
    };
    windows.commands().add({.id = u"sessions.setDefaultLocal"_s, .title = QCoreApplication::translate("Muxora", "Set as default"), .category = u"terminal"_s,
                            .enabled = [at, localKind, &settings = windows.settings()](const CommandContext& context) {
                                return localKind(context) && settings.value(u"terminal.defaultProfile"_s).toString() != at(context)->row()->reference;
                            },
                            .execute = [at](const CommandContext& context) {
                                at(context)->setDefaultLocal();
                                return true;
                            },
                            .contextMenus = {{ContextMenuTarget::Pane, {}, contentType, order++, true}},
                            .visible = localKind});
    add(u"sessions.copy"_s, QCoreApplication::translate("Muxora", "Duplicate…"), {Kind::Session, Kind::Host, Kind::Local}, &SessionsPage::copy);
    add(u"sessions.openLocalFolder"_s, QCoreApplication::translate("Muxora", "Open starting folder"), {Kind::Local}, &SessionsPage::openLocalFolder);
    add(u"sessions.hideLocal"_s, QCoreApplication::translate("Muxora", "Hide"), {Kind::Local}, &SessionsPage::hideLocal);
    addWithArgs(u"sessions.move"_s, QCoreApplication::translate("Muxora", "Move to folder…"), {Kind::Session, Kind::Folder},
                [](SessionsPage* page, const CommandContext& context) {
                    if (context.args.contains(u"folder"_s))
                        return page->moveToFolder(context.args.value(u"folder"_s).toString());
                    page->move();
                    return true;
                },
                {{u"folder"_s, CommandArgument::Type::Text,
                  QCoreApplication::translate("Muxora", "Destination folder path separated by / (empty for root); asks when omitted.")}});
    add(u"sessions.delete"_s, QCoreApplication::translate("Muxora", "Delete"), {Kind::Session, Kind::Host}, &SessionsPage::remove, false);
    add(u"sessions.deleteFolder"_s, QCoreApplication::translate("Muxora", "Delete folder (keep sessions)"), {Kind::Folder}, &SessionsPage::remove);
    windows.commands().add({.id = u"sessions.new"_s, .title = QCoreApplication::translate("Muxora", "New session…"), .category = u"ssh"_s,
                            .execute = [&windows, &catalog, at, agent = QPointer(agent)](const CommandContext& context) {
                                if (SessionsPage* page = at(context))
                                    page->create();
                                else
                                    editSession(windows, catalog, {}, {}, agent);
                                return true;
                            },
                            .contextMenus = {{ContextMenuTarget::Pane, {}, contentType, order++, true}}});
    windows.commands().add({.id = u"sessions.newHost"_s, .title = QCoreApplication::translate("Muxora", "New OpenSSH host…"), .category = u"ssh"_s,
                            .enabled = [&settings = windows.settings()](const CommandContext&) { return ConfigEditor::allowed(settings); },
                            .execute = [&hosts](const CommandContext&) {
                                hosts.create();
                                return true;
                            },
                            .contextMenus = {{ContextMenuTarget::Pane, {}, contentType, order++}},
                            .visible = [&settings = windows.settings()](const CommandContext&) { return ConfigEditor::allowed(settings); }});
    add(u"sessions.newFolder"_s, QCoreApplication::translate("Muxora", "New folder…"), {}, &SessionsPage::addFolder, true, false);
    addWithArgs(u"sessions.sort"_s, QCoreApplication::translate("Muxora", "Sort sessions…"), {},
                [](SessionsPage* page, const CommandContext& context) {
                    if (context.args.contains(u"order"_s)) {
                        page->setSortOrder(context.args.value(u"order"_s).toString());
                        return true;
                    }
                    page->chooseSort();
                    return true;
                },
                {{u"order"_s, CommandArgument::Type::Text,
                  QCoreApplication::translate("Muxora", "Sort order for the sessions list; asks when omitted."),
                  sortOrders()}},
                true, false, {moreMenu});
    add(u"sessions.openHostInEditor"_s, QCoreApplication::translate("Muxora", "Open in editor"), {Kind::Host}, &SessionsPage::openHostInEditor, true, false, {moreMenu});
    addWithArgs(u"sessions.restore"_s, QCoreApplication::translate("Muxora", "Deleted sessions…"), {},
                [](SessionsPage* page, const CommandContext& context) {
                    if (context.args.contains(u"session"_s))
                        return page->restoreSession(context.args.value(u"session"_s).toString());
                    page->restore();
                    return true;
                },
                {{u"session"_s, CommandArgument::Type::Id,
                  QCoreApplication::translate("Muxora", "Deleted session ID to restore; asks when omitted.")}},
                true, false, {moreMenu});
    addWithArgs(u"sessions.import"_s, QCoreApplication::translate("Muxora", "Import sessions…"), {},
                [](SessionsPage* page, const CommandContext& context) {
                    const bool hasProgram = context.args.contains(u"program"_s);
                    const bool hasPath = context.args.contains(u"path"_s);
                    if (!hasProgram && !hasPath) {
                        page->chooseImport();
                        return true;
                    }
                    if (!hasProgram)
                        return false;
                    std::optional<QString> path;
                    if (hasPath)
                        path = context.args.value(u"path"_s).toString();
                    return page->startImport(context.args.value(u"program"_s).toString(), path);
                },
                {{u"program"_s, CommandArgument::Type::Text,
                  QCoreApplication::translate("Muxora", "Program to import sessions from; asks when omitted."),
                  importPrograms()},
                 {u"path"_s, CommandArgument::Type::Text,
                  QCoreApplication::translate("Muxora", "Folder with .xsh files or MobaXterm file to import from; asks when omitted.")}},
                true, false, {moreMenu});
    windows.commands().add({.id = u"ssh.config.undoLastWrite"_s, .title = QCoreApplication::translate("Muxora", "Undo last OpenSSH configuration change…"), .category = u"ssh"_s,
                            .enabled = [&settings = windows.settings()](const CommandContext&) { return ConfigEditor::allowed(settings); },
                            .execute = [&hosts](const CommandContext&) {
                                hosts.undo();
                                return true;
                            }});
}

} // namespace muxora
