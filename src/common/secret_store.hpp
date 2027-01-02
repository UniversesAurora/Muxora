#pragma once

#include <QString>
#include <QStringList>
#include <optional>

namespace muxora {

// Passwords and the like, each under a name of ours, where the system keeps
// those of the user.
class SecretStore {
public:
    virtual ~SecretStore() = default;
    // Nothing also when it cannot be read, but then with an error.
    [[nodiscard]] virtual std::optional<QString> read(const QString& name, QString* error) const = 0;
    // Names starting with `prefix` without reading secret values.
    [[nodiscard]] virtual QStringList list(const QString& prefix, QString* error) const = 0;
    virtual bool write(const QString& name, const QString& secret, QString* error) = 0;
    virtual void remove(const QString& name) = 0;
};

// Nobody can guess it, and it has no characters that shells or addresses treat
// specially.
[[nodiscard]] QString newSecret();

#ifdef Q_OS_WIN
// The credential manager of Windows, where the user can see and delete them.
class SystemSecretStore final : public SecretStore {
public:
    [[nodiscard]] std::optional<QString> read(const QString& name, QString* error) const override;
    [[nodiscard]] QStringList list(const QString& prefix, QString* error) const override;
    bool write(const QString& name, const QString& secret, QString* error) override;
    void remove(const QString& name) override;
};
#endif

} // namespace muxora
