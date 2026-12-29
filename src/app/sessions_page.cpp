#include "sessions_page.hpp"

#include "config_editor.hpp"
#include "icon_picker.hpp"
#include "session_dialog.hpp"
#include "sessions/session_options.hpp"
#include "ssh/ssh_config.hpp"
#include "terminal/connection_icons.hpp"

#include <window_system/settings_registry.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QLocale>
#include <QPointer>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;
using Session = AppSessionStore::Session;

namespace {

const auto nameField = u"name"_s;

} // namespace

SessionsPage::SessionsPage(WindowManager& windows, QuickWorkspace& workspace, SessionCatalog& catalog, ConfigEditor& hosts, Open open, SystemOf systemOf, QObject* parent)
    : ListModel(parent), windows_(windows), workspace_(workspace), catalog_(catalog), hosts_(hosts), open_(std::move(open)), systemOf_(std::move(systemOf))
{
    connect(&catalog_, &SessionCatalog::changed, this, &SessionsPage::read);
    connect(&catalog_, &SessionCatalog::changed, this, &SessionsPage::problemChanged);
    connect(&windows_.settings(), &SettingsRegistry::changed, this, [this](const QStringList& ids) {
        if (ids.contains(u"ssh.config.allowEditing"_s) || ids.contains(u"ssh.config.protectedFiles"_s))
            read();
    });
    read();
}

void SessionsPage::read()
{
    const QString kept = row() ? row()->key : QString();
    QList<Row> rows;
    const auto group = [&rows](const QString& name, const auto& add) {
        const auto header = rows.size();
        rows.append({.kind = Kind::Group, .name = name, .key = name});
        add();
        if (rows.size() == header + 1)
            rows.removeLast();
    };
    group(QCoreApplication::translate("Muxora", "Sessions of Muxora"), [&] { addRows(rows, catalog_.sessions().tree(), {}); });
    const QHash<QString, QString> readOnlyHosts = ConfigEditor::allowed(windows_.settings()) ? hosts_.protectedHosts() : QHash<QString, QString>{};
    group(u"SSH config"_s, [&] {
        for (const QString& host : catalog_.hosts().names()) {
            if (host.contains(filter_, Qt::CaseInsensitive)) {
                const QString reference = SessionCatalog::hostReference(host);
                const bool readOnly = readOnlyHosts.contains(host);
                rows.append({.kind = Kind::Host, .name = host, .reference = reference,
                             .address = readOnly ? QCoreApplication::translate("Muxora", "Read-only") : QString(),
                             .symbol = symbol(SshTarget(), catalog_.hostIcon(host), systemOf_(reference)), .key = host, .readOnly = readOnly});
            }
        }
    });
    current_ = -1;
    update(rows_, rows, [](const Row& a, const Row& b) { return a.kind == b.kind && a.key == b.key; }); // The view chooses a line of its own.
    const auto connectable = [](const Row& row) { return row.kind == Kind::Session || row.kind == Kind::Host; };
    const auto found = std::ranges::find(rows_, kept, &Row::key);
    if (!kept.isEmpty() && found != rows_.end() && (filter_.isEmpty() || connectable(*found))) {
        current_ = int(found - rows_.begin());
    } else if (!filter_.isEmpty()) {
        const auto first = std::ranges::find_if(rows_, connectable);
        current_ = first == rows_.end() ? -1 : int(first - rows_.begin());
    }
    emit currentChanged();
}

void SessionsPage::addRows(QList<Row>& rows, const QList<session_tree::Node>& nodes, const session_tree::Path& path)
{
    for (int i = 0; i < nodes.size(); ++i) {
        const session_tree::Path here = path + session_tree::Path{i};
        if (nodes[i].id.isEmpty()) {
            const QString key = u"folder:"_s + session_tree::names(catalog_.sessions().tree(), here).join(u'\n');
            const bool open = !filter_.isEmpty() || !closed_.contains(key);
            const auto before = rows.size();
            rows.append({.kind = Kind::Folder, .name = nodes[i].name, .symbol = u"folder"_s, .path = here, .key = key, .open = open});
            if (open)
                addRows(rows, nodes[i].children, here);
            if (!filter_.isEmpty() && rows.size() == before + 1) // Nothing in it was found.
                rows.removeLast();
            continue;
        }
        const Session session = catalog_.sessions().sessions()[nodes[i].id];
        const QString address = session_target::text(session.target);
        const QString reference = SessionCatalog::reference(session.id);
        if (session.name.contains(filter_, Qt::CaseInsensitive) || address.contains(filter_, Qt::CaseInsensitive))
            rows.append({.kind = Kind::Session, .name = session.name, .reference = reference, .address = address,
                         .symbol = symbol(session.target, session.icon, systemOf_(reference)), .path = here, .key = reference});
    }
}

int SessionsPage::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : int(rows_.size());
}

QHash<int, QByteArray> SessionsPage::roleNames() const
{
    return {{Qt::UserRole, "kind"}, {Qt::UserRole + 1, "name"}, {Qt::UserRole + 2, "address"},
            {Qt::UserRole + 3, "depth"}, {Qt::UserRole + 4, "open"}, {Qt::UserRole + 5, "symbol"}};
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
    case 5: return row.symbol;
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

void SessionsPage::create()
{
    editSession(windows_, catalog_, {}, folder());
}

void SessionsPage::runNewSession()
{
    if (!windows_.execute(u"sessions.new"_s))
        create();
}

void SessionsPage::edit()
{
    if (is({Kind::Host})) {
        hosts_.edit(row()->name);
        return;
    }
    editSession(windows_, catalog_, catalog_.sessions().sessions()[SessionCatalog::sessionId(row()->reference)]);
}

void SessionsPage::chooseIcon()
{
    chooseIcon(windows_, workspace_, catalog_, row()->reference, systemOf_(row()->reference));
}

void SessionsPage::chooseIcon(WindowManager& windows, QuickWorkspace& workspace, SessionCatalog& catalog, const QString& reference, const QString& system)
{
    const auto server = catalog.find(reference);
    if (!server)
        return;
    pickConnectionIcon(workspace, windows.context().window, &catalog, symbol(server->target, {}, system), [&windows, &catalog, reference](const QString& icon) {
        if (QString error; !catalog.setIcon(reference, icon, &error))
            tell(windows, error);
    });
}

// Of a host, what its configuration says now. That may run commands, so it
// takes a while.
void SessionsPage::copy()
{
    if (is({Kind::Session})) {
        Session session = catalog_.sessions().sessions()[SessionCatalog::sessionId(row()->reference)];
        session = {.name = session.name, .target = session.target, .options = session.options, .settings = session.settings, .icon = session.icon};
        editSession(windows_, catalog_, session, folder());
        return;
    }
    const auto server = catalog_.find(row()->reference); // Hosts are always for SSH.
    copying_ = std::jthread([self = QPointer(this), server = *server](const std::stop_token& stop) {
        Session session = session_options::copyOf(SshConfig::resolve(std::get<SshTarget>(server.target), stop));
        session.name = server.name;
        session.settings = server.settings;
        session.icon = server.icon;
        QMetaObject::invokeMethod(qApp, [self, session] {
            if (self)
                editSession(self->windows_, self->catalog_, session);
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
    for (int i = 0; i < folders.size(); ++i)
        request.items.append({QString::number(i), folders[i].isEmpty() ? QCoreApplication::translate("Muxora", "No folder")
                                                                       : session_tree::names(tree, folders[i]).join(u" / "_s), {}, u"folder"_s});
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
        if (ConfigEditor::allowed(windows_.settings()) && !row()->readOnly)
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
    request.placeholder = QCoreApplication::translate("Muxora", "Search for a name or an address…");
    const QList<AppSessionStore::Deleted> deleted = catalog_.sessions().deleted();
    for (int i = 0; i < deleted.size(); ++i)
        request.items.append({QString::number(i), deleted[i].session.name,
                              u"%1 · %2"_s.arg(session_target::text(deleted[i].session.target), QLocale().toString(deleted[i].at.toLocalTime(), QLocale::ShortFormat)),
                              symbol(deleted[i].session.target, deleted[i].session.icon, {})});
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

void SessionsPage::chooseImport()
{
    PickRequest request;
    request.name = u"ImportPicker"_s;
    request.title = QCoreApplication::translate("Muxora", "Import sessions");
    request.placeholder = QCoreApplication::translate("Muxora", "Search for a program…");
    for (const QString& program : {u"PuTTY"_s, u"Xshell"_s, u"MobaXterm"_s})
        request.items.append({program, program, {}, {}});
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
    const QString moreMenu = QCoreApplication::translate("Muxora", "More");
    int order = 0;
    // `allowed`: hosts only once the user lets Muxora change them.
    auto add = [&](const QString& id, const QString& title, std::initializer_list<Kind> kinds, void (SessionsPage::*run)(),
                   bool allowed = true, bool startsGroup = false, QStringList path = {}) {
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
                                .execute = [at, run](const CommandContext& context) {
                                    (at(context)->*run)();
                                    return true;
                                },
                                .contextMenus = {{ContextMenuTarget::Pane, std::move(path), contentType, order++, startsGroup}},
                                .visible = kindMatches});
    };
    add(u"sessions.open"_s, QCoreApplication::translate("Muxora", "Connect"), {Kind::Session, Kind::Host}, &SessionsPage::activate);
    add(u"sessions.openInWindow"_s, QCoreApplication::translate("Muxora", "Connect in new window"), {Kind::Session, Kind::Host}, &SessionsPage::openInWindow);
    add(u"sessions.openAll"_s, QCoreApplication::translate("Muxora", "Connect all in folder"), {Kind::Folder}, &SessionsPage::openAll);
    add(u"sessions.edit"_s, QCoreApplication::translate("Muxora", "Edit…"), {Kind::Session, Kind::Host}, &SessionsPage::edit, false, true);
    add(u"sessions.renameHost"_s, QCoreApplication::translate("Muxora", "Rename host…"), {Kind::Host}, &SessionsPage::renameHost, false);
    add(u"sessions.renameFolder"_s, QCoreApplication::translate("Muxora", "Rename folder…"), {Kind::Folder}, &SessionsPage::rename, true, true);
    add(u"sessions.icon"_s, QCoreApplication::translate("Muxora", "Change icon…"), {Kind::Session, Kind::Host}, &SessionsPage::chooseIcon);
    add(u"sessions.copy"_s, QCoreApplication::translate("Muxora", "Duplicate…"), {Kind::Session, Kind::Host}, &SessionsPage::copy);
    add(u"sessions.move"_s, QCoreApplication::translate("Muxora", "Move to folder…"), {Kind::Session, Kind::Folder}, &SessionsPage::move);
    add(u"sessions.delete"_s, QCoreApplication::translate("Muxora", "Delete"), {Kind::Session, Kind::Host}, &SessionsPage::remove, false);
    add(u"sessions.deleteFolder"_s, QCoreApplication::translate("Muxora", "Delete folder (keep sessions)"), {Kind::Folder}, &SessionsPage::remove);
    windows.commands().add({.id = u"sessions.new"_s, .title = QCoreApplication::translate("Muxora", "New session…"), .category = u"ssh"_s,
                            .execute = [&windows, &catalog, at](const CommandContext& context) {
                                if (SessionsPage* page = at(context))
                                    page->create();
                                else
                                    editSession(windows, catalog, {});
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
    add(u"sessions.restore"_s, QCoreApplication::translate("Muxora", "Deleted sessions…"), {}, &SessionsPage::restore, true, false, {moreMenu});
    add(u"sessions.import"_s, QCoreApplication::translate("Muxora", "Import sessions…"), {}, &SessionsPage::chooseImport, true, false, {moreMenu});
    windows.commands().add({.id = u"ssh.config.undoLastWrite"_s, .title = QCoreApplication::translate("Muxora", "Undo last OpenSSH configuration change…"), .category = u"ssh"_s,
                            .enabled = [&settings = windows.settings()](const CommandContext&) { return ConfigEditor::allowed(settings); },
                            .execute = [&hosts](const CommandContext&) {
                                hosts.undo();
                                return true;
                            }});
}

} // namespace muxora
