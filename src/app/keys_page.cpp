#include "keys_page.hpp"

#include "common/table_state.hpp"

#include <window_system/settings_registry.hpp>

#include <QClipboard>
#include <QCollator>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLocale>
#include <QPointer>
#include <QSysInfo>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;
using Place = SessionKeys::Place;

namespace {

const auto nameField = u"name"_s;
const auto kindField = u"kind"_s;
const auto placeField = u"place"_s;
const auto fileField = u"file"_s;
const auto commentField = u"comment"_s;
const auto passphraseField = u"passphrase"_s;
const auto againField = u"again"_s;
const auto keepField = u"keep"_s;

enum Role { Reference = Qt::UserRole, Name, Type, Fingerprint, Where, Sessions, Used };

QString placeName(Place place)
{
    return place == Place::Vault ? QCoreApplication::translate("Muxora", "In Muxora") : u"~/.ssh"_s;
}

} // namespace

const QString KeysPage::storage = u"ssh.keys.storage"_s;

void KeysPage::declareSettings(SettingsRegistry& settings)
{
    settings.add({.category = u"ssh/keys"_s,
                  .id = storage,
                  .title = QCoreApplication::translate("Muxora", "New private keys go to"),
                  .description = QCoreApplication::translate("Muxora", "Other programs such as ssh and git can use files in ~/.ssh as well. In Muxora they are encrypted for your account."),
                  .kind = SettingDefinition::Kind::Choice,
                  .defaultValue = u"sshDirectory"_s,
                  .choices = {{placeName(Place::Files), u"sshDirectory"_s}, {placeName(Place::Vault), u"vault"_s}}});
}

Place KeysPage::place(const SettingsRegistry& settings)
{
    return settings.value(storage).toString() == "vault"_L1 ? Place::Vault : Place::Files;
}

KeysPage::KeysPage(WindowManager& windows, SessionCatalog& catalog, QString runtimeFile, QObject* parent)
    : ListModel(parent), windows_(windows), catalog_(catalog), runtimeFile_(std::move(runtimeFile))
{
    const TableState saved = loadTableState(runtimeFile_, u"keys"_s, u"name"_s);
    columns_ = saved.columns;
    if (!saved.sortRole.isEmpty()) {
        sortRole_ = saved.sortRole;
        sortDescending_ = saved.sortDescending;
    }
    connect(&catalog_, &SessionCatalog::changed, this, &KeysPage::read); // For the sessions that use them.
    read();
}

int KeysPage::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : int(keys_.size());
}

QVariant KeysPage::data(const QModelIndex& index, int role) const
{
    const SessionKeys::Key& key = keys_[index.row()];
    switch (role) {
    case Reference:
        return key.reference;
    case Name:
        return key.name;
    case Type:
        return key.publicKey.type();
    case Fingerprint:
        return key.publicKey.fingerprint();
    case Where:
        return whereText(key);
    case Sessions:
        return sessionNames(key);
    case Used: {
        const auto use = uses_.constFind(KeyVault::idIn(key.reference));
        return use == uses_.cend() ? QString() : QLocale().toString(use->time.toLocalTime(), QLocale::ShortFormat) + u"  "_s + use->program;
    }
    default:
        return {};
    }
}

QHash<int, QByteArray> KeysPage::roleNames() const
{
    return {{Reference, "reference"}, {Name, "name"}, {Type, "type"}, {Fingerprint, "fingerprint"}, {Where, "where"}, {Sessions, "sessions"}, {Used, "used"}};
}

void KeysPage::read()
{
    auto listing = catalog_.keys().list();
    uses_ = catalog_.keys().vault().uses();
    sortKeys(listing.keys);
    update(keys_, listing.keys, [](const SessionKeys::Key& a, const SessionKeys::Key& b) { return a.reference == b.reference; });
    if (!listing.problems.isEmpty())
        windows_.setStatus(windows_.context().window, listing.problems.join(u'\n'));
}

void KeysPage::sortBy(const QString& role, bool descending)
{
    if (role.isEmpty())
        return;
    sortRole_ = role;
    sortDescending_ = descending;
    saveTableState(runtimeFile_, u"keys"_s, {columns_, sortRole_, sortDescending_}, u"name"_s);
    emit sortChanged();
    QList<SessionKeys::Key> sorted = keys_;
    sortKeys(sorted);
    update(keys_, sorted, [](const SessionKeys::Key& a, const SessionKeys::Key& b) { return a.reference == b.reference; });
}

void KeysPage::setColumns(const QVariantList& columns)
{
    const QVariantList normalized = normalizeTableColumns(columns, u"name"_s);
    if (columns_ == normalized)
        return;
    columns_ = normalized;
    saveTableState(runtimeFile_, u"keys"_s, {columns_, sortRole_, sortDescending_}, u"name"_s);
    emit columnsChanged();
}

QString KeysPage::whereText(const SessionKeys::Key& key) const
{
    return key.place() == Place::Vault ? placeName(Place::Vault) : QDir::toNativeSeparators(QFileInfo(key.reference).path());
}

void KeysPage::sortKeys(QList<SessionKeys::Key>& keys) const
{
    if (keys.size() < 2)
        return;
    QCollator order;
    order.setCaseSensitivity(Qt::CaseInsensitive);
    order.setNumericMode(true);
    std::ranges::stable_sort(keys, [&](const SessionKeys::Key& a, const SessionKeys::Key& b) {
        if (sortRole_ == u"used"_s) {
            const auto left = uses_.constFind(KeyVault::idIn(a.reference));
            const auto right = uses_.constFind(KeyVault::idIn(b.reference));
            const bool hasLeft = left != uses_.cend(), hasRight = right != uses_.cend();
            if (hasLeft != hasRight)
                return hasLeft;
            if (hasLeft && left->time != right->time)
                return sortDescending_ ? left->time > right->time : left->time < right->time;
            return order.compare(a.name, b.name) < 0;
        }
        const auto text = [&](const SessionKeys::Key& key) {
            if (sortRole_ == u"type"_s) return key.publicKey.type();
            if (sortRole_ == u"fingerprint"_s) return key.publicKey.fingerprint();
            if (sortRole_ == u"where"_s) return whereText(key);
            if (sortRole_ == u"sessions"_s) return sessionNames(key);
            return key.name;
        };
        const QString left = text(a), right = text(b);
        if (left.isEmpty() != right.isEmpty())
            return right.isEmpty();
        if (const int cmp = order.compare(left, right); cmp != 0)
            return sortDescending_ ? cmp > 0 : cmp < 0;
        return order.compare(a.name, b.name) < 0;
    });
}

int KeysPage::rowOf(const QString& reference) const
{
    const auto* key = find(reference);
    return key ? int(key - keys_.data()) : -1;
}

const SessionKeys::Key* KeysPage::find(const QString& reference) const
{
    const auto key = std::ranges::find(keys_, reference, &SessionKeys::Key::reference);
    return key == keys_.end() ? nullptr : &*key;
}

QString KeysPage::sessionNames(const SessionKeys::Key& key) const
{
    QStringList names;
    for (const QString& id : key.sessions)
        names << catalog_.sessions().sessions().value(id).name;
    return names.join(u", "_s);
}

QVector<DialogField> KeysPage::placeFields(const QString& name) const
{
    return {{nameField, QCoreApplication::translate("Muxora", "Name"), DialogField::Kind::Text, name},
            {.id = placeField, .label = QCoreApplication::translate("Muxora", "Place"), .kind = DialogField::Kind::Choice,
             .value = int(place(windows_.settings())),
             .choices = {{placeName(Place::Files), int(Place::Files)}, {placeName(Place::Vault), int(Place::Vault)}}}};
}

void KeysPage::done(bool worked, const QString& error)
{
    read();
    if (!worked)
        windows_.setStatus(windows_.context().window, error);
}

void KeysPage::add(const QVariantMap& values, const SshKey& key)
{
    QString error;
    const bool added = !catalog_.keys().add(values.value(nameField).toString().trimmed(), key, Place(values.value(placeField).toInt()), &error).isEmpty();
    done(added, error);
}

void KeysPage::create()
{
    if (generating())
        return;
    using Algorithm = SshKey::Algorithm;
    DialogRequest request;
    request.name = u"NewKeyDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "New private key");
    request.fields = placeFields({});
    request.fields << DialogField{.id = kindField, .label = QCoreApplication::translate("Muxora", "Type"), .kind = DialogField::Kind::Choice,
                                  .value = int(Algorithm::Ed25519),
                                  .choices = {{u"Ed25519"_s, int(Algorithm::Ed25519)}, {u"ECDSA"_s, int(Algorithm::Ecdsa)},
                                              {QCoreApplication::translate("Muxora", "RSA (for old servers)"), int(Algorithm::Rsa)}}}
                   << DialogField{commentField, QCoreApplication::translate("Muxora", "Comment"), DialogField::Kind::Text,
                                  QString(qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER")) + u'@' + QSysInfo::machineHostName())}
                   << DialogField{passphraseField, QCoreApplication::translate("Muxora", "Passphrase (may be empty)"), DialogField::Kind::Password, QString()}
                   << DialogField{againField, QCoreApplication::translate("Muxora", "Passphrase again"), DialogField::Kind::Password, QString()};
    request.acceptText = QCoreApplication::translate("Muxora", "Create");
    request.minimumSize = QSize(420, 0);
    request.acceptable = [](const QVariantMap& values) { return !values.value(nameField).toString().trimmed().isEmpty(); };
    request.problem = [](const QVariantMap& values) {
        const QString again = values.value(againField).toString();
        const bool same = values.value(passphraseField).toString() == again;
        return same ? QString() : QCoreApplication::translate("Muxora", "The passphrases differ.");
    };
    request.accepted = [self = QPointer(this)](const QVariantMap& values) {
        if (!self || self->generating())
            return;
        const auto algorithm = Algorithm(values.value(kindField).toInt());
        const QString comment = values.value(commentField).toString().trimmed();
        const QByteArray passphrase = values.value(passphraseField).toString().toUtf8();
        self->generateJob_ = std::make_shared<BackgroundJobs>();
        emit self->generatingChanged();
        self->generateJob_->add([self, run = std::weak_ptr(self->generateJob_), values, algorithm, comment, passphrase](const std::stop_token& stop) {
            SshKey key = SshKey::generate(algorithm, comment, passphrase);
            if (stop.stop_requested())
                return;
            QMetaObject::invokeMethod(qApp, [self, run, values, key = std::move(key)] {
                if (!self || run.expired())
                    return;
                self->generateJob_.reset();
                emit self->generatingChanged();
                self->add(values, key);
            }, Qt::QueuedConnection);
        });
    };
    windows_.openDialog(windows_.context().window, std::move(request));
}

void KeysPage::import()
{
    DialogRequest request;
    request.name = u"ImportKeyDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Import a private key");
    request.text = QCoreApplication::translate("Muxora", "The file stays as it is; the key is copied.");
    request.fields = {{fileField, QCoreApplication::translate("Muxora", "File")},
                      {passphraseField, QCoreApplication::translate("Muxora", "Passphrase, if it has one"), DialogField::Kind::Password, QString()}};
    request.fields << placeFields({});
    request.acceptText = QCoreApplication::translate("Muxora", "Import");
    request.minimumSize = QSize(420, 0);
    request.acceptable = [](const QVariantMap& values) {
        return !values.value(fileField).toString().trimmed().isEmpty() && !values.value(nameField).toString().trimmed().isEmpty();
    };
    request.accepted = [self = QPointer(this)](const QVariantMap& values) {
        if (!self)
            return;
        QString file = values.value(fileField).toString().trimmed();
        if (file.size() > 1 && file.startsWith(u'"') && file.endsWith(u'"')) // As Explorer copies a path.
            file = file.sliced(1, file.size() - 2);
        QString error;
        if (const auto key = SshKey::read(QDir::fromNativeSeparators(file), values.value(passphraseField).toString().toUtf8(), &error))
            self->add(values, *key);
        else
            self->done(false, error);
    };
    windows_.openDialog(windows_.context().window, std::move(request));
}

void KeysPage::copyPublicKey(const QString& reference)
{
    if (const auto* key = find(reference))
        QGuiApplication::clipboard()->setText((key->publicKey.text + u' ' + key->publicKey.comment).trimmed());
}

void KeysPage::move(const QString& reference)
{
    const auto* key = find(reference);
    if (!key)
        return;
    const bool toVault = key->place() == Place::Files;
    DialogRequest request;
    request.name = u"MoveKeyDialog"_s;
    request.title = toVault ? QCoreApplication::translate("Muxora", "Move “%1” into Muxora?").arg(key->name)
                            : QCoreApplication::translate("Muxora", "Move “%1” to ~/.ssh?").arg(key->name);
    if (key->usedElsewhere)
        request.text = QCoreApplication::translate("Muxora", "The file stays as well, as ssh uses it too.");
    else
        request.fields = {{keepField, QCoreApplication::translate("Muxora", "Also keep it where it is"), DialogField::Kind::Check, true}};
    request.acceptText = QCoreApplication::translate("Muxora", "Move");
    request.accepted = [self = QPointer(this), key = *key](const QVariantMap& values) {
        if (!self)
            return;
        QString error;
        const bool moved = !self->catalog_.keys().move(key.reference, values.value(keepField).toBool(), &error).isEmpty();
        self->done(moved, error);
    };
    windows_.openDialog(windows_.context().window, std::move(request));
}

void KeysPage::rename(const QString& reference)
{
    const auto* key = find(reference);
    if (!key || key->place() != Place::Vault)
        return;
    DialogRequest request;
    request.name = u"RenameKeyDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Rename the key");
    request.fields = {{nameField, QCoreApplication::translate("Muxora", "Name"), DialogField::Kind::Text, key->name}};
    request.acceptable = [](const QVariantMap& values) { return !values.value(nameField).toString().trimmed().isEmpty(); };
    request.accepted = [self = QPointer(this), key = *key](const QVariantMap& values) {
        if (!self)
            return;
        QString error;
        const bool renamed = self->catalog_.keys().rename(key, values.value(nameField).toString().trimmed(), &error);
        self->done(renamed, error);
    };
    windows_.openDialog(windows_.context().window, std::move(request));
}

void KeysPage::remove(const QString& reference)
{
    const auto* key = find(reference);
    if (!key)
        return;
    DialogRequest request;
    request.name = u"RemoveKeyDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Delete the key “%1”?").arg(key->name);
    QStringList text{QCoreApplication::translate("Muxora", "It cannot be brought back. Servers that only know this key will not let you in any more.")};
    if (!key->sessions.isEmpty())
        text << QCoreApplication::translate("Muxora", "These sessions use it: %1").arg(sessionNames(*key));
    if (key->usedElsewhere)
        text << QCoreApplication::translate("Muxora", "Other programs such as ssh and git use it too.");
    request.text = text.join(u"\n\n"_s);
    request.acceptText = QCoreApplication::translate("Muxora", "Delete");
    request.destructive = true;
    request.accepted = [self = QPointer(this), key = *key](const QVariantMap&) {
        if (!self)
            return;
        QString error;
        const bool removed = self->catalog_.keys().remove(key.reference, &error);
        self->done(removed, error);
    };
    windows_.openDialog(windows_.context().window, std::move(request));
}

void KeysPage::offerToMove(WindowManager& windows, SessionCatalog& catalog)
{
    const Place to = place(windows.settings());
    auto keys = catalog.keys().list().keys;
    keys.removeIf([&](const SessionKeys::Key& key) { return key.place() == to || key.sessions.isEmpty(); });
    if (keys.isEmpty())
        return;
    QStringList names, staying;
    for (const auto& key : keys) {
        names << key.name;
        if (key.usedElsewhere)
            staying << key.name;
    }
    DialogRequest request;
    request.name = u"MoveKeysDialog"_s;
    request.title = to == Place::Vault ? QCoreApplication::translate("Muxora", "Also move the keys of your sessions into Muxora?")
                                       : QCoreApplication::translate("Muxora", "Also move the keys of your sessions to ~/.ssh?");
    request.text = names.join(u", "_s);
    if (!staying.isEmpty())
        request.text += u"\n\n"_s + QCoreApplication::translate("Muxora", "The files of these stay as well, as ssh uses them too: %1").arg(staying.join(u", "_s));
    request.fields = {{keepField, QCoreApplication::translate("Muxora", "Also keep them where they are"), DialogField::Kind::Check, true}};
    request.acceptText = QCoreApplication::translate("Muxora", "Move");
    request.cancelText = QCoreApplication::translate("Muxora", "Do not move");
    request.accepted = [&windows, catalog = QPointer(&catalog), keys](const QVariantMap& values) {
        if (!catalog)
            return;
        QStringList problems;
        for (const auto& key : keys) {
            QString error;
            if (catalog->keys().move(key.reference, values.value(keepField).toBool(), &error).isEmpty())
                problems << key.name + u": "_s + error;
        }
        if (!problems.isEmpty())
            windows.setStatus(windows.context().window, problems.join(u'\n'));
    };
    windows.openDialog(windows.context().window, std::move(request));
}

} // namespace muxora
