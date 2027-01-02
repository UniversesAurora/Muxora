#include "ai_network.hpp"

#include "ai_access.hpp"

#include "common/lan_addresses.hpp"
#include "common/secret_store.hpp"
#include "mcp/tool_catalog.hpp"

#include <window_system/settings_registry.hpp>

#include <QCoreApplication>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <chrono>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

const auto networkSetting = u"ai.network"_s;
const auto portSetting = u"ai.port"_s;
const auto off = u"off"_s;
const auto local = u"local"_s;
const auto lan = u"lan"_s;
const auto keyName = u"ai-network"_s;

constexpr std::chrono::seconds mostEndTime{5}; // muxora-mcp gives its last answers two.

} // namespace

void AiNetwork::declareSettings(SettingsRegistry& settings)
{
    const auto category = u"ai/network"_s;
    settings.addCategory({.id = category,
                          .title = QCoreApplication::translate("Muxora", "Network access"),
                          .description = QCoreApplication::translate("Muxora", "For AI programs on other computers, in virtual machines and containers, and for those that take an address. They may do the same as AI programs on this computer. On the local network nothing is encrypted, not even the key: where you do not trust everyone, use a VPN or an SSH tunnel.")});
    settings.add({.category = category,
                  .id = networkSetting,
                  .title = QCoreApplication::translate("Muxora", "Can be reached from"),
                  .kind = SettingDefinition::Kind::Choice,
                  .defaultValue = off,
                  .choices = {{QCoreApplication::translate("Muxora", "Nowhere"), off, {}},
                              {QCoreApplication::translate("Muxora", "This computer"), local, {}},
                              {QCoreApplication::translate("Muxora", "Local network"), lan, {}}},
                  .enabled = [&settings] { return AiAccess::isOn(settings); }});
    settings.add({.category = category,
                  .id = portSetting,
                  .title = QCoreApplication::translate("Muxora", "Port"),
                  .kind = SettingDefinition::Kind::Integer,
                  .defaultValue = 38460,
                  .minimum = 1,
                  .maximum = 65535,
                  .enabled = [&settings] { return AiAccess::isOn(settings) && settings.value(networkSetting) != off; }});
}

AiNetwork::AiNetwork(SettingsRegistry& settings, std::unique_ptr<SecretStore> secrets, QString program, QObject* parent)
    : QObject(parent), settings_(settings), secrets_(std::move(secrets)), program_(std::move(program))
{
    connect(&process_, &QProcess::readyReadStandardOutput, this, [this] {
        if (!process_.canReadLine())
            return;
        process_.readAllStandardOutput(); // That it listens. It says nothing else.
        open_ = !ending_;
        emit changed();
    });
    const auto ended = [this](const QString& why) {
        patience_.stop();
        if (std::exchange(ending_, false)) {
            start();
        } else {
            open_ = false;
            error_ = why;
        }
        emit changed();
    };
    connect(&process_, &QProcess::finished, this, [this, ended] { ended(QString::fromUtf8(process_.readAllStandardError()).trimmed()); });
    connect(&process_, &QProcess::errorOccurred, this, [this, ended](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            ended(process_.errorString());
    });
    patience_.setSingleShot(true);
    connect(&patience_, &QTimer::timeout, &process_, &QProcess::kill);
    connect(&settings_, &SettingsRegistry::changed, this, &AiNetwork::apply);
    followLanAddresses(this, [this] {
        if (const QStringList hosts = lanAddresses(); hosts != lanHosts_) {
            lanHosts_ = hosts;
            emit changed();
        }
    });
    apply();
}

AiNetwork::~AiNetwork()
{
    const QSignalBlocker quiet(process_);
    process_.kill(); // It keeps nothing.
    process_.waitForFinished();
}

QString AiNetwork::wanted() const
{
    const QString network = settings_.value(networkSetting).toString();
    if (!AiAccess::isOn(settings_) || network == off)
        return {};
    return (network == local ? u"127.0.0.1:%1"_s : u":%1"_s).arg(settings_.value(portSetting).toInt());
}

QStringList AiNetwork::addresses() const
{
    const QStringList hosts = settings_.value(networkSetting) == lan ? lanHosts_ : QStringList{u"127.0.0.1"_s};
    QStringList addresses;
    for (const QString& host : hosts)
        addresses << u"http://%1:%2/mcp"_s.arg(host).arg(settings_.value(portSetting).toInt());
    return addresses;
}

bool AiNetwork::isKey(const QString& text)
{
    // What RFC 6750 allows behind "Bearer".
    static const QRegularExpression allowed(QRegularExpression::anchoredPattern(u"[A-Za-z0-9._~+/-]+=*"_s));
    return allowed.match(text).hasMatch();
}

void AiNetwork::setKey(const QString& key)
{
    Q_ASSERT(isKey(key));
    QString error;
    if (secrets_->write(keyName, key, &error)) {
        key_ = key;
        restart();
    } else {
        error_ = std::move(error);
        emit changed();
    }
}

void AiNetwork::apply()
{
    if (const QString where = wanted(); where != where_) {
        where_ = where;
        restart();
    }
}

void AiNetwork::restart()
{
    open_ = false;
    error_.clear();
    if (process_.state() == QProcess::NotRunning) {
        start();
    } else {
        // What changes the settings may be a call that came through it, and
        // it has to send the answer. The port is free once it has ended.
        ending_ = true;
        process_.closeWriteChannel();
        patience_.start(mostEndTime);
    }
    emit changed();
}

void AiNetwork::start()
{
    if (where_.isEmpty() || (key_.isEmpty() && !takeKey()))
        return;
    lanHosts_ = lanAddresses();
    process_.start(program_, {u"--http"_s, where_, u"--pipe"_s, aiPipeName(QCoreApplication::applicationPid())});
    process_.write(key_.toLatin1() + '\n'); // Others can read the command line.
}

bool AiNetwork::takeKey()
{
    QString error;
    key_ = secrets_->read(keyName, &error).value_or(QString());
    if (key_.isEmpty() && error.isEmpty()) {
        if (const QString key = newSecret(); secrets_->write(keyName, key, &error))
            key_ = key;
    }
    if (!key_.isEmpty())
        return true;
    error_ = std::move(error);
    return false;
}

} // namespace muxora
