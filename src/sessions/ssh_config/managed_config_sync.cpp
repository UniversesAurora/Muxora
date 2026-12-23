#include "managed_config_sync.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>
#include <QUuid>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora::ssh {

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

namespace {

using Session = AppSessionStore::Session;
using Deleted = AppSessionStore::Deleted;

const QByteArray marker = "# muxora-session: ";
const QString aliasKey = u"Host"_s;
const QStringList single{u"HostName"_s, u"User"_s, u"Port"_s, u"ProxyJump"_s};
const QStringList additional = u"IdentityFile IdentitiesOnly ProxyCommand ForwardAgent ForwardX11 "
                               "ForwardX11Trusted LocalForward RemoteForward DynamicForward ServerAliveInterval "
                               "ServerAliveCountMax ConnectTimeout Compression StrictHostKeyChecking "
                               "UserKnownHostsFile RequestTTY RemoteCommand SetEnv"_s.split(u' ');

QString keyword(const Line& line)
{
    const auto name = QString::fromLatin1(line.keyword);
    static const auto supported = single + additional;
    for (const auto& key : supported) {
        if (key.compare(name, Qt::CaseInsensitive) == 0)
            return key;
    }
    return {};
}

QString generatedAlias(QString name, const QSet<QString>& taken)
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

QJsonObject parameters(const Session& session)
{
    auto values = session.options;
    values.insert(aliasKey, session.alias);
    const auto& target = session.target;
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
    static const QRegularExpression invalid(uR"([\s*?!,#"'\\\x00=])"_s);
    if (session.alias.isEmpty() || session.alias.contains(invalid) || session.alias.startsWith(u'-'))
        return false;
    auto& target = session.target;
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
    session.options = values;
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
        auto text = value.toString().toUtf8();
        if (text.contains('#') || text.contains('"') || text.contains('\'') || text.contains('\\'))
            text = '"' + text.replace("\\", "\\\\").replace("\"", "\\\"") + '"';
        result << text;
    } else {
        for (const auto& entry : value.toArray())
            result << entry.toString().toUtf8();
    }
    return result;
}

// The ID of a session that cannot be written, or empty.
QString render(const Document& doc, const QMap<QString, Item>& items, QByteArray& bytes)
{
    const auto& nl = doc.newline;
    QList<QByteArray> rows;
    for (const auto& line : doc.lines)
        rows << line.raw;
    QByteArray added;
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
            if (!single.contains(key) && (!additional.contains(key) || values[key].toArray().isEmpty()))
                return item.after.id;
            changed[key] = linesFor(key, values[key]);
            for (const auto& value : std::as_const(changed[key])) {
                const auto parsed = Document::parse(key.toLatin1() + ' ' + value);
                if (value.isEmpty() || value.contains('\0') || value.contains('\r')
                    || parsed.lines.size() != 1 || parsed.lines.first().value() != value)
                    return item.after.id;
            }
        }
        QMap<QString, qsizetype> last;
        const auto alias = item.after.alias.toUtf8();
        if (header < 0) {
            added += tag + "Host " + alias + nl;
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
    }
    bytes = doc.bom ? "\xef\xbb\xbf" : "";
    if (doc.lines.isEmpty())
        bytes += "# This file is managed by Muxora. Changes made here are synced back to Muxora." + nl
               + "# Muxora keeps comments that it does not own. See ssh.config.syncAppSessions." + nl + nl;
    // A preceding wildcard could supply the first value for a new host.
    for (qsizetype i = 0; !added.isEmpty() && i < rows.size(); ++i) {
        const auto& line = doc.lines[i];
        if (line.kind == Kind::Match || (line.kind == Kind::Host && line.value().contains('*'))) {
            rows[i].prepend(added);
            added.clear();
        }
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

ManagedConfigSync::ManagedConfigSync(AppSessionStore& store, const QString& path, WriteOptions options, QObject* parent)
    : QObject(parent), store_(store), path_(path), options_(std::move(options))
{
    pending_.setSingleShot(true);
    connect(&pending_, &QTimer::timeout, this, &ManagedConfigSync::sync);
    connect(&store_, &AppSessionStore::changed, this, [this] { pending_.start(); });
    connect(&watched_, &WatchedFiles::changed, this, [this] { pending_.start(); });
    pending_.start();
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
    for (const auto& s : store_.sessions())
        items[s.id] = {s, s};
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

    for (const auto& s : store_.sessions())
        taken.insert(s.alias.toLower());
    QList<ManagedConflict> current;
    for (auto& item : items) {
        QJsonObject app;
        if (!item.before.id.isEmpty() && item.deleted.file.isEmpty()) {
            if (item.after.alias.isEmpty()) {
                item.after.alias = generatedAlias(item.before.name, taken);
                taken.insert(item.after.alias.toLower());
            }
            app = parameters(item.after);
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
        }
    }

    QByteArray bytes;
    if (const auto id = render(doc, items, bytes); !id.isEmpty())
        return invalid(id);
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

    for (const auto& item : std::as_const(items)) {
        const auto& after = item.after;
        const bool removed = item.merge.values.isEmpty();
        if (item.before.id.isEmpty()) {
            if (!store_.insert(after, &error))
                return error;
        } else if (!item.deleted.file.isEmpty()) {
            if (!store_.updateDeleted(item.deleted, after, &error))
                return error;
            if (!removed && !store_.restore(item.deleted, &error))
                return error;
        } else {
            if (after != item.before && !store_.update(item.before, after, &error))
                return error;
            if (removed && !store_.remove(after.id, &error))
                return error;
        }
    }
    conflicts_.clear();
    return {};
}

} // namespace muxora::ssh
