#pragma once

#include "common/secret_store.hpp"

#include <QHash>

// Instead of where the system keeps the passwords of the user.
class MemorySecrets final : public muxora::SecretStore {
public:
    // Of the test, and so still there when the program is started again.
    struct Kept {
        QHash<QString, QString> secrets;
        bool failRead = false;
        bool failWrite = false;
    };

    explicit MemorySecrets(Kept& kept) : kept_(kept) {}

    [[nodiscard]] std::optional<QString> read(const QString& name, QString* error) const override
    {
        if (kept_.failRead) {
            if (error)
                *error = QStringLiteral("Secret store unavailable.");
            return {};
        }
        const auto secret = kept_.secrets.constFind(name);
        return secret == kept_.secrets.cend() ? std::nullopt : std::optional(*secret);
    }
    [[nodiscard]] QStringList list(const QString& prefix, QString*) const override
    {
        QStringList names;
        for (const QString& name : kept_.secrets.keys()) {
            if (name.startsWith(prefix))
                names << name;
        }
        names.sort();
        return names;
    }
    bool write(const QString& name, const QString& secret, QString* error) override
    {
        if (kept_.failWrite) {
            *error = QStringLiteral("Secret store write refused.");
            return false;
        }
        kept_.secrets.insert(name, secret);
        return true;
    }
    void remove(const QString& name) override { kept_.secrets.remove(name); }

private:
    Kept& kept_;
};
