#include "managed_config_sync.hpp"

#include "common/save_file.hpp"
#include "sessions/session_options.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>
#include <QUuid>
#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora::ssh {

QString aliasFor(QString name, const QSet<QString>& taken)
{
    name = name.simplified().toLower().replace(u' ', u'-');
    name.remove(QRegularExpression(uR"([^\p{L}\p{N}._-])"_s));
    name.remove(QRegularExpression(u"^-+"_s));
    if (name.isEmpty())
        name = u"session"_s;
    auto candidate = name;
    for (int suffix = 2; taken.contains(candidate); ++suffix)
        candidate = name + u'-' + QString::number(suffix);
    return candidate;
}

ManagedMerge mergeManaged(const QJsonObject& base, const QJsonObject& app, const QJsonObject& file)
{
    if (app == base || app == file)
        return {file, {}};
    if (file == base)
        return {app, {}};
    if (app.isEmpty() || file.isEmpty())
        return {{}, {QString()}};

    ManagedMerge result;
    auto keys = app.keys() + file.keys();
    keys.removeDuplicates();
    for (const auto& key : keys) {
        if (app[key] == base[key] || app[key] == file[key])
            result.values.insert(key, file[key]);
        else if (file[key] == base[key])
            result.values.insert(key, app[key]);
        else
            result.conflicts << key;
    }
    return result;
}

QStringList exportedKeys(const QString& path)
{
    QStringList result;
    for (const QFileInfo& file : QDir(QFileInfo(path).absolutePath() + u"/keys"_s).entryInfoList({u"*.pub"_s}, QDir::Files)) {
        if (!QUuid(file.completeBaseName()).isNull())
            result << file.filePath();
    }
    return result;
}

namespace {

using Session = AppSessionStore::Session;
using Deleted = AppSessionStore::Deleted;

const QByteArray marker = "# muxora-session: ";
const QByteArray keyNote = "# muxora-key: ";
const QString identityKey = u"IdentityFile"_s;
const QString agentKey = u"IdentityAgent"_s;
const QString onlyKey = u"IdentitiesOnly"_s;
const QString aliasKey = u"Host"_s;
const QStringList single{u"HostName"_s, u"User"_s, u"Port"_s, u"ProxyJump"_s};

QString keyword(const Line& line)
{
    const auto name = QString::fromLatin1(line.keyword);
    static const auto supported = single + session_options::keywords();
    for (const auto& key : supported) {
        if (key.compare(name, Qt::CaseInsensitive) == 0)
            return key;
    }
    return {};
}

// What a session has in the file for the keys of the vault, which only the
// agent can use: their public parts, and where it listens.
class VaultKeys {
public:
    VaultKeys(const KeyVault& vault, const KeyAgent& agent, const QString& configFile)
        : agent_(agent), configFile_(configFile), directory_(QFileInfo(configFile).absolutePath() + u"/keys/"_s)
    {
        for (const auto& entry : vault.list().entries) {
            if (agent.enabled && !entry.needsPassphrase) // The agent cannot ask for one.
                offered_.insert(entry.id, entry.key.text + u' ' + entry.key.comment);
        }
    }

    // Of the values that a session has.
    [[nodiscard]] QJsonObject written(QJsonObject values) const
    {
        QJsonArray files;
        bool any = false;
        for (const QJsonValue value : values[identityKey].toArray()) {
            const QUuid id = KeyVault::idIn(word(value));
            if (id.isNull())
                files.append(value);
            else if (offered_.contains(id))
                files.append(session_options::quoted(path(id)));
            any |= offered_.contains(id);
        }
        if (files.isEmpty())
            values.remove(identityKey);
        else
            values.insert(identityKey, files);
        if (any) {
            values.insert(agentKey, QJsonArray{session_options::quoted(agent_.pipe)});
            values.insert(onlyKey, QJsonArray{u"yes"_s});
        }
        return values;
    }
    // The options for `file`, when the session had those of `own` before.
    [[nodiscard]] QJsonObject read(QJsonObject file, const QJsonObject& own) const
    {
        QJsonArray files;
        for (const QJsonValue value : file[identityKey].toArray()) {
            const QFileInfo named(word(value));
            const QUuid id = named.path() + u'/' == directory_ ? QUuid(named.completeBaseName()) : QUuid();
            files.append(id.isNull() ? value : session_options::quoted(KeyVault::reference(id)));
        }
        // Those that were not in the file stay behind what they followed: ssh tries them in order.
        qsizetype next = 0;
        for (const QJsonValue value : own[identityKey].toArray()) {
            const QUuid id = KeyVault::idIn(word(value));
            if (const auto at = std::ranges::find(files, value); at != files.end())
                next = at - files.begin() + 1;
            else if (!id.isNull() && !offered_.contains(id))
                files.insert(next++, value);
        }
        if (usesAgent(file)) {
            for (const auto& key : {agentKey, onlyKey}) {
                file.remove(key);
                if (own.contains(key))
                    file.insert(key, own[key]);
            }
        }
        if (files.isEmpty())
            file.remove(identityKey);
        else
            file.insert(identityKey, files);
        return file;
    }

    [[nodiscard]] bool usesAgent(const QJsonObject& values) const
    {
        return values[agentKey].toArray() == QJsonArray{session_options::quoted(agent_.pipe)};
    }
    // Whether it has a key that is not in the file.
    [[nodiscard]] bool lacks(const Session& session) const
    {
        return std::ranges::any_of(session.options[identityKey].toArray(), [&](const QJsonValue& value) {
            const QUuid id = KeyVault::idIn(word(value));
            return !id.isNull() && !offered_.contains(id);
        });
    }
    [[nodiscard]] const QString& program() const { return agent_.program; }

    // The public parts of those that `sessions` use, next to the file.
    [[nodiscard]] QString save(const QList<Session>& sessions) const
    {
        for (const QUuid& id : used(sessions)) {
            const QByteArray text = offered_[id].toUtf8() + '\n';
            QFile file(path(id));
            if (file.open(QIODevice::ReadOnly) && file.readAll() == text)
                continue;
            file.close();
            if (const QString error = saveFile(path(id), text); !error.isEmpty())
                return error;
        }
        return {};
    }
    // The others, once the file does not name them any more.
    void removeUnused(const QList<Session>& sessions) const
    {
        QStringList kept;
        for (const QUuid& id : used(sessions))
            kept << path(id);
        for (const QString& file : exportedKeys(configFile_)) {
            if (!kept.contains(file))
                QFile::remove(file);
        }
    }

private:
    [[nodiscard]] static QString word(const QJsonValue& value)
    {
        const auto line = Document::parse("IdentityFile " + value.toString().toUtf8()).lines.first();
        return line.args.isEmpty() ? QString() : line.args.first().text;
    }
    [[nodiscard]] QSet<QUuid> used(const QList<Session>& sessions) const
    {
        QSet<QUuid> result;
        for (const Session& session : sessions) {
            for (const QJsonValue value : session.options[identityKey].toArray()) {
                if (const QUuid id = KeyVault::idIn(word(value)); offered_.contains(id))
                    result.insert(id);
            }
        }
        return result;
    }
    [[nodiscard]] QString path(const QUuid& id) const { return directory_ + id.toString(QUuid::WithoutBraces) + u".pub"_s; }

    KeyAgent agent_;
    QString configFile_;
    QString directory_;
    QHash<QUuid, QString> offered_; // The public part of those that the agent can use.
};

QJsonObject parameters(const Session& session)
{
    auto values = session.options;
    values.insert(aliasKey, session.alias);
    const auto& target = std::get<SshTarget>(session.target);
    if (target.host != session.alias || session.syncSnapshot.contains("HostName"_L1))
        values.insert("HostName"_L1, target.host);
    if (!target.user.isEmpty())
        values.insert("User"_L1, target.user);
    if (target.port)
        values.insert("Port"_L1, QString::number(target.port));
    if (target.jumps)
        values.insert("ProxyJump"_L1, target.jumps->isEmpty() ? u"none"_s : target.jumps->join(u','));
    return values;
}

bool assign(Session& session, QJsonObject values)
{
    session.syncSnapshot = values;
    session.syncConflict = {};
    session.alias = values.take(aliasKey).toString();
    if (!isAlias(session.alias))
        return false;
    if (!std::holds_alternative<SshTarget>(session.target))
        session.target = SshTarget(); // The user has made it something else here, but takes what the file has.
    auto& target = std::get<SshTarget>(session.target);
    target.host = values.take("HostName"_L1).toString(session.alias);
    target.user = values.take("User"_L1).toString();
    const auto port = values.take("Port"_L1);
    target.port = port.toString().toInt();
    if (!port.isUndefined() && target.port <= 0)
        return false;
    target.jumps.reset();
    const auto jumps = values.take("ProxyJump"_L1);
    if (!jumps.isUndefined())
        target.jumps = jumps.toString() == "none"_L1 ? QStringList{} : jumps.toString().split(u',');
    session.options = std::move(values);
    return AppSessionStore::valid(session.name, target);
}

struct Block {
    qsizetype header = -1;
    qsizetype mark = -1;
    QJsonObject values;
};

struct Item {
    Session before, after;
    Deleted deleted;
    Block block;
    ManagedMerge merge;
    QJsonObject app; // As the file would have it.
    QJsonObject pending;
};

// The first line that cannot be used, or -1. Aliases, in lower case, are
// those of the file.
qsizetype readBlocks(const Document& doc, QMap<QString, Item>& items, QSet<QString>& aliases)
{
    struct Found {
        Block block;
        QString marked; // The session that the marker names.
    };
    QList<Found> found;
    static const QRegularExpression pattern(u"[*!?]"_s);
    for (qsizetype i = 0; i < doc.lines.size(); ++i) {
        const auto& line = doc.lines[i];
        if (line.kind != Kind::Host)
            continue;
        qsizetype mark = i - 1;
        while (mark >= 0 && doc.lines[mark].kind == Kind::Comment && !doc.lines[mark].comment.startsWith(marker))
            --mark;
        if (mark < 0 || !doc.lines[mark].comment.startsWith(marker))
            mark = -1;
        if (line.args.size() != 1 || line.args.first().text.contains(pattern)) {
            if (mark >= 0)
                return i;
            continue;
        }
        const auto alias = line.args.first().text;
        if (aliases.contains(alias.toLower()))
            return i;
        aliases.insert(alias.toLower());
        Block block{i, mark, {{aliasKey, alias}}};
        for (qsizetype j = i + 1; j < doc.lines.size() && !doc.lines[j].header(); ++j) {
            const auto& option = doc.lines[j];
            const auto key = keyword(option);
            if (key.isEmpty())
                continue;
            if (option.args.isEmpty() || !option.value().isValidUtf8())
                return j;
            if (single.contains(key)) {
                if (option.args.size() != 1 || block.values.contains(key))
                    return j;
                block.values.insert(key, option.args.first().text);
            } else {
                auto all = block.values[key].toArray();
                all.append(QString::fromUtf8(option.value()));
                block.values.insert(key, all);
            }
        }
        found.append({block, mark < 0 ? QString() : QString::fromUtf8(doc.lines[mark].comment.mid(marker.size())).trimmed()});
    }

    QHash<QString, QString> byAlias;
    for (const auto& item : std::as_const(items))
        byAlias.insert(item.before.syncSnapshot.value(aliasKey).toString(item.before.alias).toLower(), item.before.id);
    const auto known = [&](const Found& block) { return byAlias.value(block.block.values[aliasKey].toString().toLower()); };
    // A block that was copied has the marker of the original, which is the
    // one that still has the name.
    const auto take = [&](const auto& idOf) {
        found.removeIf([&](const Found& block) {
            const auto item = items.find(idOf(block));
            if (item == items.end() || item->block.header >= 0)
                return false;
            item->block = block.block;
            return true;
        });
    };
    take([&](const Found& block) { return block.marked == known(block) ? block.marked : QString(); });
    take([](const Found& block) { return block.marked; });
    take(known);
    for (const auto& block : std::as_const(found)) {
        const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        items[id].after = {.id = id, .name = block.block.values[aliasKey].toString()};
        items[id].block = block.block;
    }
    return -1;
}

QList<QByteArray> linesFor(const QString& key, const QJsonValue& value)
{
    QList<QByteArray> result;
    if (single.contains(key)) {
        result << session_options::quoted(value.toString()).toUtf8();
    } else {
        for (const auto& entry : value.toArray())
            result << entry.toString().toUtf8();
    }
    return result;
}

// The ID of a session that cannot be written, or empty.
QString render(const Document& doc, const QMap<QString, Item>& items, const VaultKeys& keys, QByteArray& bytes)
{
    const auto starts = [](const Line& line) { return line.kind == Kind::Match && line.raw.contains(" --ensure-running\""); };
    const auto& nl = doc.newline;
    QList<QByteArray> rows;
    for (const auto& line : doc.lines) // What says something about keys is written anew.
        rows << (line.comment.startsWith(keyNote) && line.kind == Kind::Comment || starts(line) ? QByteArray() : line.raw);
    QByteArray added;
    QByteArrayList startedFor;
    for (const auto& item : items) {
        const auto& block = item.block;
        const auto& values = item.merge.values;
        const auto header = block.header;
        const auto tag = marker + item.after.id.toUtf8() + nl;
        if (values.isEmpty()) {
            if (header < 0)
                continue;
            if (block.mark >= 0)
                rows[block.mark].clear();
            for (auto i = header; i < rows.size() && doc.lines[i].block == header; ++i) {
                const auto& line = doc.lines[i];
                if (line.kind != Kind::Comment && line.kind != Kind::Blank)
                    rows[i] = line.comment.isEmpty() ? QByteArray() : line.indent + line.comment + nl;
            }
            continue;
        }

        QMap<QString, QByteArrayList> changed;
        for (const auto& key : values.keys()) {
            if (key == aliasKey || block.values[key] == values[key])
                continue;
            if (!single.contains(key) && (!session_options::keywords().contains(key) || values[key].toArray().isEmpty()))
                return item.after.id;
            changed[key] = linesFor(key, values[key]);
            for (const auto& value : std::as_const(changed[key])) {
                const auto parsed = Document::parse(key.toLatin1() + ' ' + value);
                if (value.isEmpty() || value.contains('\0') || value.contains('\r')
                    || (!single.contains(key) && !session_options::isValid(key, QString::fromUtf8(value)))
                    || parsed.lines.size() != 1 || parsed.lines.first().value() != value)
                    return item.after.id;
            }
        }
        if (keys.usesAgent(values))
            startedFor << item.after.alias.toUtf8();
        const QByteArray note = keys.lacks(item.after) ? "    " + keyNote
            + "Muxora keeps a key of this session. Others can only use it with ssh.agent.enabled, and without a passphrase." + nl : QByteArray();
        QMap<QString, qsizetype> last;
        const auto alias = item.after.alias.toUtf8();
        if (header < 0) {
            added += tag + "Host " + alias + nl + note;
        } else {
            if (block.mark >= 0) {
                if (doc.lines[block.mark].comment.trimmed() != tag.trimmed())
                    rows[block.mark] = tag;
            } else {
                rows[header].prepend(tag);
            }
            if (values[aliasKey] != block.values[aliasKey]) {
                const auto& token = doc.lines[header].args.first();
                rows[header].replace(token.start + (block.mark < 0 ? tag.size() : 0), token.end - token.start, alias);
            }
            for (auto i = header + 1; i < rows.size() && doc.lines[i].block == header; ++i) {
                const auto& line = doc.lines[i];
                const auto key = keyword(line);
                if (key.isEmpty() || values[key] == block.values[key])
                    continue;
                last[key] = i;
                if (changed[key].isEmpty())
                    rows[i] = line.comment.isEmpty() ? QByteArray() : line.indent + line.comment + nl;
                else
                    rows[i].replace(line.args.first().start, line.value().size(), changed[key].takeFirst());
            }
        }
        for (auto it = changed.cbegin(); it != changed.cend(); ++it) {
            auto& dest = header < 0 ? added : rows[last.value(it.key(), header)];
            for (const auto& value : it.value()) {
                if (!dest.endsWith('\n'))
                    dest += nl;
                dest += "    " + it.key().toLatin1() + ' ' + value + nl;
            }
        }
        if (header >= 0 && !note.isEmpty()) {
            if (!rows[header].endsWith('\n'))
                rows[header] += nl;
            const auto at = rows[header].indexOf('\n', block.mark < 0 ? tag.size() : 0) + 1;
            rows[header].insert(at, note);
        }
    }
    bytes = doc.bom ? "\xef\xbb\xbf" : "";
    const auto notice = std::ranges::find_if(doc.lines, [](const Line& line) {
        return line.kind == Kind::Comment && (line.comment.startsWith(managedNotice) || line.comment.startsWith(stoppedNotice));
    });
    if (notice == doc.lines.end())
        bytes += managedNotice + nl;
    else if (notice->comment.startsWith(stoppedNotice))
        rows[notice - doc.lines.begin()] = managedNotice + nl;
    if (doc.lines.isEmpty())
        bytes += "# Muxora keeps comments that it does not own. See ssh.config.syncAppSessions." + nl + nl;
    // A preceding wildcard could supply the first value for a new host.
    for (qsizetype i = 0; !added.isEmpty() && i < rows.size(); ++i) {
        const auto& line = doc.lines[i];
        if ((line.kind == Kind::Match && !starts(line)) || (line.kind == Kind::Host && line.value().contains('*'))) {
            rows[i].prepend(added);
            added.clear();
        }
    }
    if (!startedFor.isEmpty() && !keys.program().isEmpty()) {
        // Before the first block: what is there for all hosts must not become part of it.
        const auto first = std::ranges::find_if(doc.lines, [&](const Line& line) { return line.header() && !starts(line); });
        auto at = first - doc.lines.begin();
        while (at > 0 && at < rows.size() + 1 && doc.lines[at - 1].kind == Kind::Comment)
            --at;
        (at < rows.size() ? rows[at] : added).prepend("Match originalhost " + startedFor.join(',') + " exec \""
                                                     + keys.program().toUtf8() + " --ensure-running\"" + nl);
    }
    for (const auto& row : rows)
        bytes += row;
    if (!added.isEmpty() && !bytes.endsWith('\n'))
        bytes += nl;
    bytes += added;
    if (!doc.lines.isEmpty() && !doc.finalNewline && bytes.endsWith('\n'))
        bytes.chop(bytes.endsWith("\r\n") ? 2 : 1);
    return {};
}

} // namespace

ManagedConfigSync::ManagedConfigSync(AppSessionStore& store, const KeyVault& vault, const SshHosts& hosts, const QString& path,
                                     const KeyAgent& agent, WriteOptions options, QObject* parent)
    : QObject(parent), store_(store), vault_(vault), hosts_(hosts), agent_(agent), path_(path), options_(std::move(options))
{
    pending_.setSingleShot(true);
    connect(&pending_, &QTimer::timeout, this, &ManagedConfigSync::sync);
    connect(&store_, &AppSessionStore::changed, this, [this] { pending_.start(); });
    connect(&watched_, &WatchedFiles::changed, this, [this] { pending_.start(); });
    pending_.start();
}

void ManagedConfigSync::setAgent(const KeyAgent& agent)
{
    if (std::exchange(agent_, agent) != agent)
        pending_.start();
}

void ManagedConfigSync::setOptions(const WriteOptions& options)
{
    options_ = options;
}

void ManagedConfigSync::sync()
{
    resolve({});
}

void ManagedConfigSync::resolve(const QList<Use>& choices)
{
    pending_.stop();
    const auto before = conflicts_;
    const auto error = apply(choices);
    if (before != conflicts_)
        emit conflictsChanged();
    if (!error.isEmpty())
        emit failed(error);
}

QString ManagedConfigSync::apply(const QList<Use>& choices)
{
    if (!store_.problems().isEmpty())
        return store_.problems().first();
    watched_.watch({path_});
    const auto docs = Documents::read(path_);
    if (docs.unreadable.contains(docs.root))
        return QCoreApplication::translate("Muxora", "Cannot read %1.").arg(path_);
    const auto doc = docs.files.value(docs.root);
    QMap<QString, Item> items;
    QSet<QString> taken;
    // One that is left out has nothing to do with a block of the same name.
    for (const auto& s : store_.sessions()) {
        if (s.synced || !s.syncSnapshot.isEmpty())
            items[s.id] = {s, s};
    }
    for (const auto& d : store_.deleted()) {
        if (!d.session.syncSnapshot.isEmpty() && !items.contains(d.session.id))
            items[d.session.id] = {d.session, d.session, d};
    }
    if (const auto line = readBlocks(doc, items, taken); line >= 0) {
        return QCoreApplication::translate("Muxora", "Sessions are not synchronized: line %1 of %2 is wrong or repeats an earlier one.")
            .arg(line + 1).arg(path_);
    }
    const auto invalid = [&items](const QString& id) {
        return QCoreApplication::translate("Muxora", "Sessions are not synchronized: the settings of %1 are wrong, or another one has its name.")
            .arg(items[id].after.name);
    };

    const VaultKeys keys(vault_, agent_, path_);
    for (const auto& s : store_.sessions())
        taken.insert(s.alias.toLower());
    for (const auto& host : hosts_.names())
        taken.insert(host.toLower());
    QList<ManagedConflict> current;
    for (auto& item : items) {
        QJsonObject& app = item.app;
        if (!item.before.id.isEmpty() && item.deleted.file.isEmpty() && item.before.synced) {
            if (item.after.alias.isEmpty()) {
                item.after.alias = aliasFor(item.before.name, taken);
                taken.insert(item.after.alias.toLower());
            }
            app = keys.written(parameters(item.after));
        }
        // Without the file nobody has deleted anything: it is written anew.
        const auto base = docs.targets.contains(docs.root) ? item.before.syncSnapshot : QJsonObject();
        const auto& file = item.block.values;
        item.merge = mergeManaged(base, app, file);
        for (const auto& key : std::as_const(item.merge.conflicts)) {
            const auto value = [&](const QJsonObject& obj) { return key.isEmpty() ? QJsonValue(obj) : obj[key]; };
            current.append({item.after.id, key, value(base), value(app), value(file)});
        }
        if (!item.merge.conflicts.isEmpty())
            item.pending = {{"keys", QJsonArray::fromStringList(item.merge.conflicts)},
                            {"base", base}, {"app", app}, {"file", file}};
    }

    QString error;
    if (!current.isEmpty() && (current != conflicts_ || choices.size() != current.size())) {
        conflicts_ = current;
        for (const auto& item : std::as_const(items)) {
            auto after = item.before;
            if (after.syncConflict == item.pending)
                continue;
            after.syncConflict = item.pending;
            if (!(item.deleted.file.isEmpty() ? store_.update(item.before, after, &error)
                                             : store_.updateDeleted(item.deleted, after, &error)))
                return error;
        }
        return {};
    }
    for (qsizetype i = 0; i < current.size(); ++i) {
        const auto& conflict = current[i];
        auto& values = items[conflict.id].merge.values;
        const auto& selected = choices[i] == Use::App ? conflict.app : conflict.file;
        if (conflict.key.isEmpty())
            values = selected.toObject();
        else
            values.insert(conflict.key, selected);
    }
    taken.clear();
    for (auto& item : items) {
        if (item.merge.values.isEmpty()) {
            item.after.syncSnapshot = {};
            item.after.syncConflict = {};
        } else {
            if (!assign(item.after, item.merge.values) || taken.contains(item.after.alias.toLower()))
                return invalid(item.after.id);
            taken.insert(item.after.alias.toLower());
            item.after.options = item.merge.values == item.app ? item.before.options : keys.read(item.after.options, item.before.options);
        }
    }

    QByteArray bytes;
    if (const auto id = render(doc, items, keys, bytes); !id.isEmpty())
        return invalid(id);
    QList<Session> written;
    for (const auto& item : std::as_const(items)) {
        if (!item.merge.values.isEmpty())
            written << item.after;
    }
    if (error = keys.save(written); !error.isEmpty())
        return error;
    if (bytes != doc.toText()) {
        QDir().mkpath(QFileInfo(path_).absolutePath());
        auto options = options_;
        if (!options.now.isValid())
            options.now = QDateTime::currentDateTimeUtc();
        const auto status = writeManaged(docs, bytes, options).status;
        if (status == Status::Conflict) { // Someone else was faster, whose change comes first.
            pending_.start();
            return {};
        }
        if (status != Status::Written)
            return QCoreApplication::translate("Muxora", "Cannot write %1.").arg(path_);
        watched_.watch({path_});
    }
    keys.removeUnused(written);

    for (const auto& item : std::as_const(items)) {
        const auto& after = item.after;
        const bool removed = item.merge.values.isEmpty();
        if (item.before.id.isEmpty()) {
            if (!store_.insert({after}, &error))
                return error;
        } else if (!item.deleted.file.isEmpty()) {
            if (!store_.updateDeleted(item.deleted, after, &error))
                return error;
            if (!removed && !store_.restore(item.deleted, &error))
                return error;
        } else {
            if (after != item.before && !store_.update(item.before, after, &error))
                return error;
            if (removed && item.before.synced && !store_.remove(after.id, &error))
                return error;
        }
    }
    conflicts_.clear();
    emit synced();
    return {};
}

} // namespace muxora::ssh
