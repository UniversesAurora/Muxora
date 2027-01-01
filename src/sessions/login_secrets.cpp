#include "login_secrets.hpp"

namespace muxora {

std::optional<QString> LoginSecrets::find(const QString& name, Held& held)
{
    const auto usable = [&](const QString& secret) { return !refused_.contains(name) || refused_[name] != secret; };
    if (const auto known = known_.value(name).lock(); known && usable(*known)) {
        held[name] = known;
        return *known;
    }
    QString error; // Then the user is asked.
    const auto saved = store_->read(name, &error);
    if (!saved || !usable(*saved))
        return {};
    know(name, *saved, held);
    return saved;
}

void LoginSecrets::hold(const QString& name, const QString& secret, bool save, Held& held)
{
    know(name, secret, held);
    if (save) {
        toSave_[name] = secret;
    } else {
        toSave_.remove(name);
        store_->remove(name);
    }
}

bool LoginSecrets::accept(const QString& name, const QString& secret, QString* error)
{
    if (!toSave_.contains(name) || toSave_[name] != secret)
        return true;
    toSave_.remove(name);
    return store_->write(name, secret, error);
}

void LoginSecrets::know(const QString& name, const QString& secret, Held& held)
{
    const auto known = std::make_shared<const QString>(secret);
    held[name] = known;
    known_[name] = known;
    refused_.remove(name);
}

bool LoginSecrets::saved(const QString& name) const
{
    QString error;
    return store_->read(name, &error).has_value();
}

QStringList LoginSecrets::listSaved(const QString& prefix) const
{
    QString error;
    return store_->list(prefix, &error);
}

std::optional<QString> LoginSecrets::readSaved(const QString& name) const
{
    QString error;
    return store_->read(name, &error);
}

} // namespace muxora
