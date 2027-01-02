#pragma once

#include <QObject>
#include <QProcess>
#include <QStringList>
#include <QTimer>
#include <memory>

namespace window_system {
class SettingsRegistry;
}

namespace muxora {

class SecretStore;

// Lets AI programs in over the network too, as far as the user allows it:
// runs muxora-mcp, which answers on an address to those that have the key and
// passes on what they want like the one that an AI program starts itself.
class AiNetwork final : public QObject {
    Q_OBJECT

public:
    static void declareSettings(window_system::SettingsRegistry& settings);

    // `program` is the path of muxora-mcp.
    AiNetwork(window_system::SettingsRegistry& settings, std::unique_ptr<SecretStore> secrets, QString program, QObject* parent = nullptr);
    ~AiNetwork() override;

    [[nodiscard]] bool isOpen() const { return open_; }
    [[nodiscard]] QString error() const { return error_; } // Why it is not open although it should be.
    // Where it can be reached, the most likely first. Empty without a network.
    [[nodiscard]] QStringList addresses() const;
    [[nodiscard]] QString key() const { return key_; } // Empty until it has been opened.
    // Whether programs can send it, and commands and files can hold it, as it is.
    [[nodiscard]] static bool isKey(const QString& text);
    void setKey(const QString& key); // Those that have the old one are out.

signals:
    void changed();

private:
    [[nodiscard]] QString wanted() const;
    void apply();
    void restart();
    void start();
    bool takeKey();

    window_system::SettingsRegistry& settings_;
    std::unique_ptr<SecretStore> secrets_;
    QString program_;
    QProcess process_;
    QTimer patience_; // Until one that should end is made to.
    QString where_; // What it should listen on, as last seen.
    QStringList lanHosts_;
    QString key_;
    QString error_;
    bool open_ = false;
    bool ending_ = false; // So that another can take its place.
};

} // namespace muxora
