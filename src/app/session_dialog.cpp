#include "session_dialog.hpp"

#include "agent_control.hpp"
#include "config_sync.hpp"
#include "devices/serial_transport.hpp"
#include "sessions/session_options.hpp"
#include "sessions/ssh_config/ssh_config_edit.hpp"
#include "terminal_text.hpp"

#include <QCoreApplication>
#include <QJsonArray>
#include <QPointer>
#include <QSet>
#include <QUuid>
#include <memory>
#include <type_traits>
#include <variant>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;
using Session = AppSessionStore::Session;

namespace {

const auto nameField = u"name"_s;
const auto kindField = u"kind"_s;
const auto encodingField = u"encoding"_s;
// Of servers.
const auto hostField = u"host"_s;
const auto portField = u"port"_s;
// Of SSH.
const auto userField = u"user"_s;
const auto jumpsField = u"jumps"_s;
const auto proxyField = u"proxy"_s;
const auto x11Field = u"forwardX11"_s;
const auto x11Option = u"ForwardX11"_s;
const auto optionsField = u"options"_s;
const auto aliasField = u"alias"_s;
const auto syncedField = u"synced"_s;
const auto direct = u"none"_s; // As ProxyJump has it.
// Of serial ports.
const auto serialPortField = u"serialPort"_s;
const auto baudRateField = u"baudRate"_s;
const auto dataBitsField = u"dataBits"_s;
const auto parityField = u"parity"_s;
const auto stopBitsField = u"stopBits"_s;
const auto flowControlField = u"flowControl"_s;
// Of all but SSH.
const auto enterField = u"enterSends"_s;
const auto echoField = u"localEcho"_s;

enum Kind { Ssh, Telnet, Raw, Serial };
static_assert(std::is_same_v<std::variant_alternative_t<Ssh, SessionTarget>, SshTarget>);
static_assert(std::is_same_v<std::variant_alternative_t<Telnet, SessionTarget>, TelnetTarget>);
static_assert(std::is_same_v<std::variant_alternative_t<Raw, SessionTarget>, RawTarget>);
static_assert(std::is_same_v<std::variant_alternative_t<Serial, SessionTarget>, SerialTarget>);

Kind kindOf(const QVariantMap& values) { return Kind(values.value(kindField).toInt()); }

QString text(const QVariantMap& values, const QString& field) { return values.value(field).toString().trimmed(); }

// Nothing, with the reason, when it is not a port.
std::optional<int> port(const QVariantMap& values, int usual, QString* problem)
{
    bool number = true;
    const int port = text(values, portField).isEmpty() ? usual : text(values, portField).toUShort(&number);
    if (!number)
        *problem = QCoreApplication::translate("Muxora", "The port is a number up to 65535.");
    return number ? std::optional(port) : std::nullopt;
}

void readSsh(Session& session, const QVariantMap& values, const QJsonObject& beforeOptions, bool effectiveX11,
             const ssh::Documents& docs, QString* problem)
{
    SshTarget target{.host = text(values, hostField), .user = text(values, userField),
                     .port = port(values, 0, problem).value_or(0), .proxy = text(values, proxyField)};
    if (const QString jumps = text(values, jumpsField); jumps == direct)
        target.jumps = QStringList();
    else if (!jumps.isEmpty())
        target.jumps = QString(jumps).remove(u' ').split(u',');
    session.target = target;
    if (const auto options = session_options::read(values.value(optionsField).toString(), problem)) {
        session.options = *options;
        session_options::applyX11(session.options, beforeOptions, values.value(x11Field).toBool(), effectiveX11, docs, target.host);
    }
    if (values.contains(aliasField)) {
        session.synced = values.value(syncedField).toBool();
        session.alias = text(values, aliasField);
        if (!session.alias.isEmpty() && !ssh::isAlias(session.alias))
            *problem = QCoreApplication::translate("Muxora", "ssh cannot use this name: %1").arg(session.alias);
    }
}

// What was typed about a session; with a problem, not all of it.
Session entered(Session session, const QVariantMap& values, bool effectiveX11, const ssh::Documents& docs, QString* problem)
{
    const QJsonObject beforeOptions = session.options;
    session.name = text(values, nameField);
    const Kind kind = kindOf(values);
    if (kind == Ssh) {
        readSsh(session, values, beforeOptions, effectiveX11, docs, problem);
        return session;
    }
    // What only SSH has. The snapshot of the synchronization stays, which
    // takes the session out of the file for others.
    session.options = {};
    session.alias.clear();
    if (kind == Telnet) {
        session.target = TelnetTarget{text(values, hostField), port(values, TelnetTarget::usualPort, problem).value_or(TelnetTarget::usualPort)};
        return session;
    }
    if (kind == Raw) {
        session.target = RawTarget{text(values, hostField), port(values, 0, problem).value_or(0)};
        return session;
    }
    session.target = SerialTarget{.port = text(values, serialPortField),
                                  .baudRate = text(values, baudRateField).toInt(),
                                  .dataBits = values.value(dataBitsField).toInt(),
                                  .parity = SerialTarget::Parity(values.value(parityField).toInt()),
                                  .stopBits = SerialTarget::StopBits(values.value(stopBitsField).toInt()),
                                  .flowControl = SerialTarget::FlowControl(values.value(flowControlField).toInt())};
    return session;
}

QString invalid(Kind kind)
{
    switch (kind) {
    case Ssh: return QCoreApplication::translate("Muxora", "The address, the user, the servers in between or the proxy are not written as they should be.");
    case Telnet:
    case Raw: return QCoreApplication::translate("Muxora", "The address or the port is not written as it should be.");
    case Serial: return QCoreApplication::translate("Muxora", "The serial port is a name without spaces, such as COM3, and the baud rate a number.");
    }
    Q_UNREACHABLE_RETURN({});
}

// Settings of terminals that a session often needs for itself, by field.
const QMap<QString, QString>& ownSettings()
{
    static const QMap<QString, QString> ids{
        {encodingField, terminal_text::encoding}, {enterField, terminal_text::enterSends}, {echoField, terminal_text::localEcho}};
    return ids;
}

DialogField settingField(const SettingsRegistry& settings, const QJsonObject& own, const QString& field)
{
    const QString id = ownSettings()[field];
    const SettingDefinition& setting = *settings.find(id);
    DialogField result{field, setting.title, setting.kind == SettingDefinition::Kind::Toggle ? DialogField::Kind::Check : DialogField::Kind::Choice,
                       settings.value(id, own).toVariant()};
    for (const auto& choice : setting.choices)
        result.choices.append({choice.label, choice.value.toVariant()});
    return result;
}

// One that is as for all terminals goes on following them.
void readSettings(const SettingsRegistry& settings, QJsonObject& own, const QVariantMap& values)
{
    for (const auto& [field, id] : ownSettings().asKeyValueRange()) {
        if (const auto value = QJsonValue::fromVariant(values.value(field)); value == settings.value(id))
            own.remove(id);
        else
            own.insert(id, value);
    }
}

QVector<DialogField> fields(const SettingsRegistry& settings, const Session& session, bool forwardX11)
{
    const auto of = [](std::initializer_list<Kind> kinds) {
        return [kinds = QList<Kind>(kinds)](const QVariantMap& values) { return kinds.contains(kindOf(values)); };
    };
    using Field = DialogField::Kind;
    const auto add = [](QVector<DialogField>& all, DialogField field, const auto& shown) {
        field.shown = shown;
        all.append(std::move(field));
    };
    // What the other kinds show when the user changes to them.
    const auto* ssh = std::get_if<SshTarget>(&session.target);
    const auto* telnet = std::get_if<TelnetTarget>(&session.target);
    const auto* raw = std::get_if<RawTarget>(&session.target);
    const auto* serial = std::get_if<SerialTarget>(&session.target);
    const SshTarget server = ssh ? *ssh : SshTarget{.host = telnet ? telnet->host : raw ? raw->host : QString()};
    const SerialTarget device = serial ? *serial : SerialTarget();
    const int portNumber = telnet ? telnet->port : raw ? raw->port : server.port;

    QVector<DialogField> all{
        {nameField, QCoreApplication::translate("Muxora", "Name"), Field::Text, session.name},
        {.id = kindField, .label = QCoreApplication::translate("Muxora", "Connection"), .kind = Field::Choice, .value = int(session.target.index()),
         .choices = {{u"SSH"_s, Ssh},
                     {u"Telnet"_s, Telnet},
                     {QCoreApplication::translate("Muxora", "Raw TCP"), Raw},
                     {QCoreApplication::translate("Muxora", "Serial port"), Serial}}}};
    add(all, {hostField, QCoreApplication::translate("Muxora", "Address"), Field::Text, server.host}, of({Ssh, Telnet, Raw}));
    add(all, {userField, QCoreApplication::translate("Muxora", "User"), Field::Text, server.user}, of({Ssh}));
    add(all, {portField, QCoreApplication::translate("Muxora", "Port"), Field::Text, portNumber ? QString::number(portNumber) : QString()}, of({Ssh, Telnet, Raw}));
    add(all, {jumpsField, QCoreApplication::translate("Muxora", "Through these servers (user@host:port, separated by commas; none for directly)"),
              Field::Text, !server.jumps ? QString() : server.jumps->isEmpty() ? direct : server.jumps->join(u", "_s)}, of({Ssh}));
    add(all, {proxyField, QCoreApplication::translate("Muxora", "Proxy (socks5://host:port, socks4:// or http://)"), Field::Text, server.proxy}, of({Ssh}));
    QJsonObject furtherOptions = session.options;
    furtherOptions.remove(x11Option);
    add(all, {x11Field, QCoreApplication::translate("Muxora", "X11 forwarding"), Field::Check, forwardX11}, of({Ssh}));
    add(all, {optionsField, QCoreApplication::translate("Muxora", "Further options as in an OpenSSH configuration, one in each line"),
              Field::Lines, session_options::lines(furtherOptions).join(u'\n')}, of({Ssh}));

    DialogField port{serialPortField, QCoreApplication::translate("Muxora", "Serial port"), Field::Text, device.port};
    for (const auto& [name, description] : serialPorts())
        port.choices.append({description.isEmpty() ? name : u"%1 · %2"_s.arg(name, description), name});
    if (device.port.isEmpty() && !port.choices.isEmpty())
        port.value = port.choices.first().second;
    add(all, port, of({Serial}));
    DialogField baudRate{baudRateField, QCoreApplication::translate("Muxora", "Baud rate"), Field::Text, QString::number(device.baudRate)};
    for (const int rate : SerialTarget::usualBaudRates())
        baudRate.choices.append({QString::number(rate), QString::number(rate)});
    add(all, baudRate, of({Serial}));
    add(all, {.id = dataBitsField, .label = QCoreApplication::translate("Muxora", "Data bits"), .kind = Field::Choice, .value = device.dataBits,
              .choices = {{u"8"_s, 8}, {u"7"_s, 7}, {u"6"_s, 6}, {u"5"_s, 5}}}, of({Serial}));
    using Parity = SerialTarget::Parity;
    add(all, {.id = parityField, .label = QCoreApplication::translate("Muxora", "Parity"), .kind = Field::Choice, .value = int(device.parity),
              .choices = {{QCoreApplication::translate("Muxora", "None", "serial port"), int(Parity::None)},
                          {QCoreApplication::translate("Muxora", "Even"), int(Parity::Even)},
                          {QCoreApplication::translate("Muxora", "Odd"), int(Parity::Odd)},
                          {QCoreApplication::translate("Muxora", "Always 0 (space)"), int(Parity::Space)},
                          {QCoreApplication::translate("Muxora", "Always 1 (mark)"), int(Parity::Mark)}}}, of({Serial}));
    DialogField stopBits{.id = stopBitsField, .label = QCoreApplication::translate("Muxora", "Stop bits"), .kind = Field::Choice, .value = int(device.stopBits)};
    for (int i = 0; i < SerialTarget::stopBitCounts().size(); ++i)
        stopBits.choices.append({SerialTarget::stopBitCounts()[i], i});
    add(all, stopBits, of({Serial}));
    using FlowControl = SerialTarget::FlowControl;
    add(all, {.id = flowControlField, .label = QCoreApplication::translate("Muxora", "Flow control"), .kind = Field::Choice, .value = int(device.flowControl),
              .choices = {{QCoreApplication::translate("Muxora", "None", "serial port"), int(FlowControl::None)},
                          {QCoreApplication::translate("Muxora", "Hardware (RTS/CTS)"), int(FlowControl::Hardware)},
                          {QCoreApplication::translate("Muxora", "Software (XON/XOFF)"), int(FlowControl::Software)}}}, of({Serial}));

    all.append(settingField(settings, session.settings, encodingField));
    add(all, settingField(settings, session.settings, enterField), of({Telnet, Raw, Serial}));
    add(all, settingField(settings, session.settings, echoField), of({Raw, Serial}));

    if (ConfigSync::wanted(settings)) {
        add(all, {syncedField, QCoreApplication::translate("Muxora", "Other programs can use the session"), Field::Check, session.synced || !ssh}, of({Ssh}));
        add(all, {aliasField, QCoreApplication::translate("Muxora", "Its name for ssh (empty: made from the name)"), Field::Text, session.alias}, of({Ssh}));
    }
    return all;
}

void tell(WindowManager& windows, const QString& problem)
{
    windows.setStatus(windows.context().window, problem);
}

Session withSyncState(Session before, const AppSessionStore& store)
{
    const auto current = store.sessions().constFind(before.id);
    if (current == store.sessions().cend())
        return before;
    Session synced = before;
    synced.bytes = current->bytes;
    synced.syncSnapshot = current->syncSnapshot;
    synced.syncConflict = current->syncConflict;
    return synced == *current ? *current : before;
}

struct DialogState {
    Session session;
    QSet<QString> vaultKeys;
    QString error;
    quint64 dialog = 0;

    void readVault(const SessionKeys& keys)
    {
        vaultKeys.clear();
        for (const auto& entry : keys.vault().list().entries)
            vaultKeys.insert(KeyVault::reference(entry.id));
    }

    [[nodiscard]] QStringList vaultKeysIn(const QVariantMap& values) const
    {
        QString ignored;
        const QJsonObject options = session_options::read(values.value(optionsField).toString(), &ignored).value_or(session.options);
        QStringList keys = SessionKeys::vaultReferences(options);
        keys.removeIf([this](const QString& key) { return !vaultKeys.contains(key); });
        return keys;
    }
};

} // namespace

void editSession(WindowManager& windows, SessionCatalog& catalog, const Session& session, const session_tree::Path& folder,
                 AgentControl* agent)
{
    const bool isNew = session.id.isEmpty();
    const ssh::Documents docs = ssh::Documents::read(catalog.configFile());
    const bool effectiveX11 = session_options::effectiveX11(session, docs);
    const auto state = std::make_shared<DialogState>();
    state->session = session;
    state->readVault(catalog.keys());
    DialogRequest request;
    request.name = u"SessionDialog"_s;
    request.title = isNew ? QCoreApplication::translate("Muxora", "New session") : QCoreApplication::translate("Muxora", "Edit the session");
    request.fields = fields(windows.settings(), session, effectiveX11);
    request.text = QCoreApplication::translate("Muxora", "Other programs cannot use the key of this session. Turn on “Let other programs use the keys in Muxora” in the settings, or move the key to ~/.ssh.");
    request.textShown = [&windows, state](const QVariantMap& values) {
        return ConfigSync::wanted(windows.settings()) && kindOf(values) == Ssh && values.value(syncedField).toBool()
            && !AgentControl::wanted(windows.settings()) && !state->vaultKeysIn(values).isEmpty();
    };
    request.textActions = {
        {u"turnOnAgent"_s, QCoreApplication::translate("Muxora", "Turn on agent"),
         [agent = QPointer(agent), state](const QVariantMap&) {
             state->error.clear();
             if (agent)
                 agent->turnOn();
         }},
        {u"exportKey"_s, QCoreApplication::translate("Muxora", "Export to ~/.ssh"),
         [&windows, catalog = QPointer(&catalog), state](const QVariantMap& values) {
             if (!catalog)
                 return;
             state->error.clear();
             QString ignored;
             auto options = session_options::read(values.value(optionsField).toString(), &ignored);
             if (!options)
                 return;
             for (const QString& key : state->vaultKeysIn(values)) {
                 QString error;
                 const QString moved = catalog->keys().move(key, true, &error);
                 if (moved.isEmpty()) {
                     state->error = std::move(error);
                     return;
                 }
                 SessionKeys::replace(*options, key, moved);
             }
             if (!state->session.id.isEmpty())
                 state->session = catalog->sessions().sessions().value(state->session.id, state->session);
             state->readVault(catalog->keys());
             windows.setDialogField(state->dialog, optionsField, session_options::lines(*options).join(u'\n'));
         }}};
    request.acceptText = QCoreApplication::translate("Muxora", "Save");
    request.minimumSize = QSize(460, 0);
    const auto complete = [](const QVariantMap& values) {
        const Kind kind = kindOf(values);
        return !text(values, nameField).isEmpty()
            && !text(values, kind == Serial ? serialPortField : hostField).isEmpty()
            && (kind != Raw || !text(values, portField).isEmpty());
    };
    request.problem = [state, effectiveX11, docs, complete, catalog = QPointer(&catalog)](const QVariantMap& values) {
        QString problem;
        const Session& base = state->session;
        const Session now = entered(base, values, effectiveX11, docs, &problem);
        if (catalog && !now.alias.isEmpty() && now.alias != base.alias && catalog->aliasTaken(now.alias, base.id))
            problem = QCoreApplication::translate("Muxora", "ssh already knows another host by this name: %1").arg(now.alias);
        if (problem.isEmpty() && complete(values) && !AppSessionStore::valid(now.name, now.target))
            problem = invalid(kindOf(values));
        return problem;
    };
    request.acceptable = complete;
    request.note = [state](const QVariantMap& values) -> QString {
        if (!state->error.isEmpty())
            return state->error;
        switch (kindOf(values)) {
        case Ssh: return QCoreApplication::translate("Muxora", "What you leave empty comes from the OpenSSH configuration, or else is as usual.");
        case Telnet: return QCoreApplication::translate("Muxora", "Without a port it is %1.").arg(TelnetTarget::usualPort);
        case Raw:
        case Serial: return QString();
        }
        Q_UNREACHABLE_RETURN({});
    };
    request.changed = [state](const QString&, const QVariantMap&) { state->error.clear(); };
    request.accepted = [&windows, catalog = QPointer(&catalog), state, effectiveX11, docs, folder, isNew](const QVariantMap& values) {
        if (!catalog)
            return;
        AppSessionStore& store = catalog->sessions();
        const Session base = isNew ? state->session : withSyncState(state->session, store);
        QString error;
        Session after = entered(base, values, effectiveX11, docs, &error);
        readSettings(windows.settings(), after.settings, values);
        if (!isNew) {
            if (!store.update(base, after, &error))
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
    state->dialog = windows.openDialog(windows.context().window, std::move(request));
}

} // namespace muxora
