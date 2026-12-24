#include "sessions_page.hpp"

#include "agent_control.hpp"
#include "config_editor.hpp"
#include "config_sync.hpp"
#include "sessions/session_options.hpp"
#include "ssh/ssh_config.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QLocale>
#include <QPointer>
#include <QUuid>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;
using Session = AppSessionStore::Session;

namespace {

const auto nameField = u"name"_s;
const auto hostField = u"host"_s;
const auto userField = u"user"_s;
const auto portField = u"port"_s;
const auto jumpsField = u"jumps"_s;
const auto proxyField = u"proxy"_s;
const auto optionsField = u"options"_s;
const auto aliasField = u"alias"_s;
const auto syncedField = u"synced"_s;
const auto direct = u"none"_s; // As ProxyJump has it.

// What was typed about a session; with a problem, not all of it.
Session entered(Session session, const QVariantMap& values, QString* problem)
{
    const auto text = [&](const QString& field) { return values.value(field).toString().trimmed(); };
    session.name = text(nameField);
    session.target.host = text(hostField);
    session.target.user = text(userField);
    bool number = true;
    session.target.port = text(portField).isEmpty() ? 0 : text(portField).toUShort(&number);
    if (!number)
        *problem = QCoreApplication::translate("Muxora", "The port is a number up to 65535.");
    session.target.proxy = text(proxyField);
    session.target.jumps.reset();
    if (const QString jumps = text(jumpsField); jumps == direct)
        session.target.jumps = QStringList();
    else if (!jumps.isEmpty())
        session.target.jumps = QString(jumps).remove(u' ').split(u',');
    if (const auto options = session_options::read(values.value(optionsField).toString(), problem))
        session.options = *options;
    if (values.contains(aliasField)) {
        session.synced = values.value(syncedField).toBool();
        session.alias = text(aliasField);
        if (!session.alias.isEmpty() && !ssh::isAlias(session.alias))
            *problem = QCoreApplication::translate("Muxora", "ssh cannot use this name: %1").arg(session.alias);
    }
    return session;
}

} // namespace

SessionsPage::SessionsPage(WindowManager& windows, QuickWorkspace& workspace, SessionCatalog& catalog, ConfigEditor& hosts, Open open, QObject* parent)
    : QAbstractListModel(parent), windows_(windows), workspace_(workspace), catalog_(catalog), hosts_(hosts), open_(std::move(open))
{
    connect(&catalog_, &SessionCatalog::changed, this, &SessionsPage::read);
    connect(&catalog_, &SessionCatalog::changed, this, &SessionsPage::problemChanged);
    read();
}

QVariantMap SessionsPage::texts()
{
    return {{u"connect"_s, QCoreApplication::translate("Muxora", "Connect to a server…")},
            {u"create"_s, QCoreApplication::translate("Muxora", "New session…")},
            {u"filter"_s, QCoreApplication::translate("Muxora", "Search for a name or an address…")},
            {u"empty"_s, QCoreApplication::translate("Muxora", "Sessions that you make here and hosts from the OpenSSH configuration (.ssh/config) appear here.")}};
}

void SessionsPage::read()
{
    const QString kept = row() ? row()->key : QString();
    beginResetModel();
    current_ = -1;
    rows_.clear();
    const auto group = [this](const QString& name, const auto& add) {
        const auto header = rows_.size();
        rows_.append({.kind = Kind::Group, .name = name, .key = name});
        add();
        if (rows_.size() == header + 1)
            rows_.removeLast();
    };
    group(QCoreApplication::translate("Muxora", "Sessions of Muxora"), [this] { addRows(catalog_.sessions().tree(), {}); });
    group(u"SSH config"_s, [this] {
        for (const QString& host : catalog_.hosts().names()) {
            if (host.contains(filter_, Qt::CaseInsensitive))
                rows_.append({.kind = Kind::Host, .name = host, .reference = SessionCatalog::hostReference(host), .key = host});
        }
    });
    endResetModel(); // The view chooses a line of its own.
    const auto found = std::ranges::find(rows_, kept, &Row::key);
    current_ = kept.isEmpty() || found == rows_.end() ? -1 : int(found - rows_.begin());
    emit currentChanged();
}

void SessionsPage::addRows(const QList<session_tree::Node>& nodes, const session_tree::Path& path)
{
    for (int i = 0; i < nodes.size(); ++i) {
        const session_tree::Path here = path + session_tree::Path{i};
        if (nodes[i].id.isEmpty()) {
            const QString key = u"folder:"_s + session_tree::names(catalog_.sessions().tree(), here).join(u'\n');
            const bool open = !filter_.isEmpty() || !closed_.contains(key);
            const auto before = rows_.size();
            rows_.append({.kind = Kind::Folder, .name = nodes[i].name, .path = here, .key = key, .open = open});
            if (open)
                addRows(nodes[i].children, here);
            if (!filter_.isEmpty() && rows_.size() == before + 1) // Nothing in it was found.
                rows_.removeLast();
            continue;
        }
        const Session session = catalog_.sessions().sessions()[nodes[i].id];
        const QString address = session.target.text();
        const QString reference = SessionCatalog::reference(session.id);
        if (session.name.contains(filter_, Qt::CaseInsensitive) || address.contains(filter_, Qt::CaseInsensitive))
            rows_.append({.kind = Kind::Session, .name = session.name, .reference = reference, .address = address, .path = here, .key = reference});
    }
}

int SessionsPage::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : int(rows_.size());
}

QHash<int, QByteArray> SessionsPage::roleNames() const
{
    return {{Qt::UserRole, "kind"}, {Qt::UserRole + 1, "name"}, {Qt::UserRole + 2, "address"},
            {Qt::UserRole + 3, "depth"}, {Qt::UserRole + 4, "open"}};
}

QVariant SessionsPage::data(const QModelIndex& index, int role) const
{
    if (!index.isValid())
        return {};
    const Row& row = rows_[index.row()];
    switch (role - Qt::UserRole) {
    case 0: return QStringList{u"group"_s, u"folder"_s, u"session"_s, u"host"_s}[int(row.kind)];
    case 1: return row.name;
    case 2: return row.address;
    case 3: return std::max(0, int(row.path.size()) - 1);
    case 4: return row.open;
    }
    return {};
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
    read();
    emit filterChanged();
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
    } else if (is({Kind::Folder})) {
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

void SessionsPage::change(QList<session_tree::Node> tree, const std::function<void(QList<session_tree::Node>&)>& change)
{
    QString error = QCoreApplication::translate("Muxora", "The folders have changed meanwhile.");
    const bool same = tree == catalog_.sessions().tree(); // Else what is to change may be another one.
    change(tree);
    if (!same || !catalog_.sessions().setTree(tree, &error))
        tell(windows_, error);
}

void SessionsPage::edit(WindowManager& windows, SessionCatalog& catalog, const Session& session, const session_tree::Path& folder)
{
    const bool isNew = session.id.isEmpty();
    const SshTarget& target = session.target;
    DialogRequest request;
    request.name = u"SessionDialog"_s;
    request.title = isNew ? QCoreApplication::translate("Muxora", "New session") : QCoreApplication::translate("Muxora", "Edit the session");
    request.text = QCoreApplication::translate("Muxora", "What you leave empty comes from the OpenSSH configuration, or else is as usual.");
    request.fields = {
        {nameField, QCoreApplication::translate("Muxora", "Name"), DialogField::Kind::Text, session.name},
        {hostField, QCoreApplication::translate("Muxora", "Address"), DialogField::Kind::Text, target.host},
        {userField, QCoreApplication::translate("Muxora", "User"), DialogField::Kind::Text, target.user},
        {portField, QCoreApplication::translate("Muxora", "Port"), DialogField::Kind::Text, target.port ? QString::number(target.port) : QString()},
        {jumpsField, QCoreApplication::translate("Muxora", "Through these servers (user@host:port, separated by commas; none for directly)"),
         DialogField::Kind::Text, !target.jumps ? QString() : target.jumps->isEmpty() ? direct : target.jumps->join(u", "_s)},
        {proxyField, QCoreApplication::translate("Muxora", "Proxy (socks5://host:port, socks4:// or http://)"), DialogField::Kind::Text, target.proxy},
        {optionsField, QCoreApplication::translate("Muxora", "Further options as in an OpenSSH configuration, one in each line"),
         DialogField::Kind::Lines, session_options::lines(session.options).join(u'\n')}};
    if (ConfigSync::wanted(windows.settings())) {
        request.fields << DialogField{syncedField, QCoreApplication::translate("Muxora", "Other programs can use the session"), DialogField::Kind::Check, session.synced}
                       << DialogField{aliasField, QCoreApplication::translate("Muxora", "Its name for ssh (empty: made from the name)"), DialogField::Kind::Text, session.alias};
        const auto keys = catalog.keys().list().keys;
        const bool inMuxora = std::ranges::any_of(keys, [&](const SessionKeys::Key& key) {
            return key.place() == SessionKeys::Place::Vault && key.sessions.contains(session.id);
        });
        if (session.synced && inMuxora && !AgentControl::wanted(windows.settings()))
            request.text += u"\n\n"_s + QCoreApplication::translate("Muxora", "Other programs cannot use the key of this session. Turn on “Let other programs use the keys in Muxora” in the settings, or move the key to ~/.ssh.");
    }
    request.acceptText = QCoreApplication::translate("Muxora", "Save");
    request.minimumSize = QSize(460, 0);
    request.problem = [session, catalog = QPointer(&catalog)](const QVariantMap& values) {
        QString problem;
        const Session now = entered(session, values, &problem);
        const auto taken = [&](const Session& other) { return other.id != session.id && other.alias.compare(now.alias, Qt::CaseInsensitive) == 0; };
        if (catalog && !now.alias.isEmpty() && now.alias != session.alias
            && (std::ranges::any_of(catalog->sessions().sessions(), taken) || catalog->hosts().names().contains(now.alias, Qt::CaseInsensitive)))
            problem = QCoreApplication::translate("Muxora", "ssh already knows another host by this name: %1").arg(now.alias);
        const bool complete = !now.name.isEmpty() && !now.target.host.isEmpty();
        if (problem.isEmpty() && complete && !AppSessionStore::valid(now.name, now.target))
            problem = QCoreApplication::translate("Muxora", "The address, the user, the servers in between or the proxy are not written as they should be.");
        return problem;
    };
    request.acceptable = [](const QVariantMap& values) {
        return !values.value(nameField).toString().trimmed().isEmpty() && !values.value(hostField).toString().trimmed().isEmpty();
    };
    request.accepted = [&windows, catalog = QPointer(&catalog), session, folder, isNew](const QVariantMap& values) {
        if (!catalog)
            return;
        AppSessionStore& store = catalog->sessions();
        QString error;
        Session after = entered(session, values, &error);
        if (!isNew) {
            if (!store.update(session, after, &error))
                tell(windows, error);
            return;
        }
        after.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        if (!store.insert({after}, &error)) {
            tell(windows, error);
            return;
        }
        QList<session_tree::Node> tree = store.tree();
        const auto* place = session_tree::at(tree, folder);
        session_tree::move(tree, session_tree::find(tree, after.id), place && place->id.isEmpty() ? folder : session_tree::Path());
        if (!store.setTree(tree, &error))
            tell(windows, error);
    };
    windows.openDialog(windows.context().window, std::move(request));
}

void SessionsPage::create()
{
    edit(windows_, catalog_, {}, folder());
}

void SessionsPage::edit()
{
    if (is({Kind::Host})) {
        hosts_.edit(row()->name);
        return;
    }
    edit(windows_, catalog_, catalog_.sessions().sessions()[SessionCatalog::sessionId(row()->reference)]);
}

// Of a host, what its configuration says now. That may run commands, so it
// takes a while.
void SessionsPage::copy()
{
    if (is({Kind::Session})) {
        Session session = catalog_.sessions().sessions()[SessionCatalog::sessionId(row()->reference)];
        session = {.name = session.name, .target = session.target, .options = session.options, .settings = session.settings};
        edit(windows_, catalog_, session, folder());
        return;
    }
    const auto server = catalog_.find(row()->reference);
    copying_ = std::jthread([self = QPointer(this), server = *server](const std::stop_token& stop) {
        Session session = session_options::copyOf(SshConfig::resolve(server.target, stop));
        session.name = server.name;
        session.settings = server.settings;
        QMetaObject::invokeMethod(qApp, [self, session] {
            if (self)
                edit(self->windows_, self->catalog_, session);
        });
    });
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
        change(before, [&](auto& tree) { session_tree::rename(tree, folder, name); });
    });
}

void SessionsPage::renameHost()
{
    hosts_.rename(row()->name);
}

void SessionsPage::move()
{
    const QList<session_tree::Node> tree = catalog_.sessions().tree();
    const QList<session_tree::Path> folders = session_tree::folders(tree);
    PickRequest request;
    request.name = u"FolderPicker"_s;
    request.title = QCoreApplication::translate("Muxora", "Move to a folder");
    request.placeholder = QCoreApplication::translate("Muxora", "Search for a folder…");
    request.acceptText = QCoreApplication::translate("Muxora", "Move");
    request.columns = {QCoreApplication::translate("Muxora", "Folder")};
    for (int i = 0; i < folders.size(); ++i)
        request.items.append({QString::number(i), {folders[i].isEmpty() ? QCoreApplication::translate("Muxora", "No folder")
                                                                        : session_tree::names(tree, folders[i]).join(u" / "_s)}});
    request.picked = [self = QPointer(this), tree, folders, from = row()->path](const QString& id) {
        if (self)
            self->change(tree, [&](auto& nodes) { session_tree::move(nodes, from, folders[id.toInt()]); });
    };
    workspace_.pick(windows_.context().window, std::move(request));
}

void SessionsPage::remove()
{
    if (is({Kind::Folder})) {
        change(catalog_.sessions().tree(), [this](auto& tree) { session_tree::dissolve(tree, row()->path); });
        return;
    }
    if (is({Kind::Host})) {
        if (ConfigEditor::allowed(windows_.settings()))
            hosts_.remove(row()->name);
        return;
    }
    QString error;
    if (!catalog_.sessions().remove(SessionCatalog::sessionId(row()->reference), &error))
        tell(windows_, error);
}

void SessionsPage::restore()
{
    PickRequest request;
    request.name = u"DeletedPicker"_s;
    request.title = QCoreApplication::translate("Muxora", "Deleted sessions");
    request.placeholder = texts()[u"filter"_s].toString();
    request.acceptText = QCoreApplication::translate("Muxora", "Restore");
    request.columns = {QCoreApplication::translate("Muxora", "Name"), QCoreApplication::translate("Muxora", "Address"),
                       QCoreApplication::translate("Muxora", "Deleted")};
    const QList<AppSessionStore::Deleted> deleted = catalog_.sessions().deleted();
    for (int i = 0; i < deleted.size(); ++i)
        request.items.append({QString::number(i), {deleted[i].session.name, deleted[i].session.target.text(),
                                                   QLocale().toString(deleted[i].at.toLocalTime(), QLocale::ShortFormat)}});
    request.picked = [self = QPointer(this), deleted](const QString& id) {
        QString error;
        if (self && !self->catalog_.sessions().restore(deleted[id.toInt()], &error))
            tell(self->windows_, error);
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
        lines << QCoreApplication::translate("Muxora", "Left out, as they are not for SSH: %1").arg(found.otherKinds);
    if (found.unusable > 0)
        lines << QCoreApplication::translate("Muxora", "Left out, as they have no valid address: %1").arg(found.unusable);
    if (!found.incomplete.isEmpty())
        lines << QString() << QCoreApplication::translate("Muxora", "The proxy of these does not work here and has to be changed: %1").arg(found.incomplete.join(u", "_s));
    DialogRequest request;
    request.name = u"ImportedDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Import sessions");
    request.text = lines.join(u'\n');
    request.cancellable = false;
    windows_.openDialog(windows_.context().window, std::move(request));
}

void SessionsPage::chooseImport()
{
    PickRequest request;
    request.name = u"ImportPicker"_s;
    request.title = QCoreApplication::translate("Muxora", "Import sessions");
    request.placeholder = QCoreApplication::translate("Muxora", "Search for a program…");
    request.acceptText = QCoreApplication::translate("Muxora", "Import");
    request.columns = {QCoreApplication::translate("Muxora", "Program")};
    for (const QString& program : {u"PuTTY"_s, u"Xshell"_s, u"MobaXterm"_s})
        request.items.append({program, {program}});
    request.picked = [self = QPointer(this)](const QString& program) {
        if (!self)
            return;
        if (program == "PuTTY"_L1)
            self->import(program, session_import::putty(u"Software/SimonTatham/PuTTY/Sessions"_s));
        else
            self->importFrom(program);
    };
    workspace_.pick(windows_.context().window, std::move(request));
}

void SessionsPage::importFrom(const QString& program)
{
    const bool xshell = program == "Xshell"_L1;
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
    request.accepted = [self = QPointer(this), program, xshell](const QVariantMap& values) {
        const QString place = values.value(nameField).toString().trimmed();
        if (self)
            self->import(program, xshell ? session_import::xshell(place) : session_import::mobaXterm(place));
    };
    windows_.openDialog(windows_.context().window, std::move(request));
}

void SessionsPage::addCommands(WindowManager& windows, SessionCatalog& catalog, ConfigEditor& hosts, const QString& contentType,
                               const std::function<SessionsPage*(const CommandContext&)>& at)
{
    // `allowed`: hosts only once the user lets Muxora change them.
    auto add = [&, order = 0](const QString& id, const QString& title, std::initializer_list<Kind> kinds, void (SessionsPage::*run)(), bool allowed = true) mutable {
        windows.commands().add({.id = id, .title = title, .category = u"ssh"_s,
                                .enabled = [at, kinds = std::vector(kinds), allowed, &settings = windows.settings()](const CommandContext& context) {
                                    const SessionsPage* page = at(context);
                                    return page && (kinds.empty() || (page->row() && std::ranges::find(kinds, page->row()->kind) != kinds.end()))
                                        && (allowed || !page->is({Kind::Host}) || ConfigEditor::allowed(settings));
                                },
                                .execute = [at, run](const CommandContext& context) {
                                    (at(context)->*run)();
                                    return true;
                                },
                                .contextMenus = {{ContextMenuTarget::Pane, {}, contentType, order++}}});
    };
    add(u"sessions.open"_s, QCoreApplication::translate("Muxora", "Open the session"), {Kind::Session, Kind::Host}, &SessionsPage::activate);
    add(u"sessions.openInWindow"_s, QCoreApplication::translate("Muxora", "Open the session in a new window"), {Kind::Session, Kind::Host}, &SessionsPage::openInWindow);
    add(u"sessions.openAll"_s, QCoreApplication::translate("Muxora", "Open all sessions in the folder"), {Kind::Folder}, &SessionsPage::openAll);
    add(u"sessions.edit"_s, QCoreApplication::translate("Muxora", "Edit the session…"), {Kind::Session, Kind::Host}, &SessionsPage::edit, false);
    add(u"sessions.renameHost"_s, QCoreApplication::translate("Muxora", "Rename the host…"), {Kind::Host}, &SessionsPage::renameHost, false);
    add(u"sessions.copy"_s, QCoreApplication::translate("Muxora", "Copy as a new session…"), {Kind::Session, Kind::Host}, &SessionsPage::copy);
    add(u"sessions.move"_s, QCoreApplication::translate("Muxora", "Move to a folder…"), {Kind::Session, Kind::Folder}, &SessionsPage::move);
    add(u"sessions.delete"_s, QCoreApplication::translate("Muxora", "Delete the session"), {Kind::Session, Kind::Host}, &SessionsPage::remove, false);
    add(u"sessions.renameFolder"_s, QCoreApplication::translate("Muxora", "Rename the folder…"), {Kind::Folder}, &SessionsPage::rename);
    add(u"sessions.deleteFolder"_s, QCoreApplication::translate("Muxora", "Delete the folder, keep its sessions"), {Kind::Folder}, &SessionsPage::remove);
    add(u"sessions.newFolder"_s, QCoreApplication::translate("Muxora", "New folder…"), {}, &SessionsPage::addFolder);
    add(u"sessions.restore"_s, QCoreApplication::translate("Muxora", "Deleted sessions…"), {}, &SessionsPage::restore);
    add(u"sessions.import"_s, QCoreApplication::translate("Muxora", "Import sessions…"), {}, &SessionsPage::chooseImport);
    windows.commands().add({.id = u"sessions.new"_s, .title = QCoreApplication::translate("Muxora", "New session…"), .category = u"ssh"_s,
                            .execute = [&windows, &catalog, at](const CommandContext& context) {
                                if (SessionsPage* page = at(context))
                                    page->create();
                                else
                                    edit(windows, catalog, {});
                                return true;
                            },
                            .contextMenus = {{ContextMenuTarget::Pane, {}, contentType, 9}}});
    windows.commands().add({.id = u"sessions.newHost"_s, .title = QCoreApplication::translate("Muxora", "New host in the OpenSSH configuration…"), .category = u"ssh"_s,
                            .enabled = [&settings = windows.settings()](const CommandContext&) { return ConfigEditor::allowed(settings); },
                            .execute = [&hosts](const CommandContext&) {
                                hosts.create();
                                return true;
                            },
                            .contextMenus = {{ContextMenuTarget::Pane, {}, contentType, 9}}});
    windows.commands().add({.id = u"ssh.config.undoLastWrite"_s, .title = QCoreApplication::translate("Muxora", "Undo the last change to the OpenSSH configuration…"), .category = u"ssh"_s,
                            .enabled = [&settings = windows.settings()](const CommandContext&) { return ConfigEditor::allowed(settings); },
                            .execute = [&hosts](const CommandContext&) {
                                hosts.undo();
                                return true;
                            }});
}

} // namespace muxora
