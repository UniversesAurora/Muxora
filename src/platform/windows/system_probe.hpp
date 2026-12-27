#pragma once

#include <QString>
#include <QStringList>

namespace muxora {

// What detecting shells asks the system. Tests answer for it, so they do not
// depend on what is installed.
class SystemProbe {
public:
    enum class Root { CurrentUser, LocalMachine };

    virtual ~SystemProbe() = default;
    [[nodiscard]] virtual QString environment(const QString& name) const;
    [[nodiscard]] virtual bool fileExists(const QString& path) const;
    // The program that an alias of the Microsoft Store starts; empty when
    // `path` is none.
    [[nodiscard]] virtual QString executionAliasTarget(const QString& path) const;
    [[nodiscard]] virtual QStringList directories(const QString& path) const;
    // Empty when missing or not a text.
    [[nodiscard]] virtual QString registryText(Root root, const QString& key, const QString& value) const;
    [[nodiscard]] virtual QStringList registryKeys(Root root, const QString& key) const;
};

} // namespace muxora
