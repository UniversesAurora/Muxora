#include "common/secret_store.hpp"

#include <windows.h>

#include <wincred.h>

namespace muxora {
namespace {

std::wstring target(const QString& name)
{
    return (QStringLiteral("Muxora/") + name).toStdWString();
}

} // namespace

std::optional<QString> SystemSecretStore::read(const QString& name, QString* error) const
{
    CREDENTIALW* found = nullptr;
    if (!CredReadW(target(name).c_str(), CRED_TYPE_GENERIC, 0, &found)) {
        if (const DWORD code = GetLastError(); code != ERROR_NOT_FOUND && error)
            *error = qt_error_string(int(code));
        return {};
    }
    const QString secret = QString::fromUtf8(reinterpret_cast<const char*>(found->CredentialBlob), found->CredentialBlobSize);
    CredFree(found);
    return secret;
}

QStringList SystemSecretStore::list(const QString& prefix, QString* error) const
{
    const std::wstring filter = target(prefix) + L"*";
    DWORD count = 0;
    CREDENTIALW** credentials = nullptr;
    if (!CredEnumerateW(filter.c_str(), 0, &count, &credentials)) {
        if (const DWORD code = GetLastError(); code != ERROR_NOT_FOUND && error)
            *error = qt_error_string(int(code));
        return {};
    }
    QStringList names;
    names.reserve(qsizetype(count));
    const QString rootPrefix = QStringLiteral("Muxora/");
    for (DWORD i = 0; i < count; ++i) {
        if (!credentials[i] || !credentials[i]->TargetName)
            continue;
        const QString full = QString::fromWCharArray(credentials[i]->TargetName);
        if (full.startsWith(rootPrefix))
            names.append(full.sliced(rootPrefix.size()));
    }
    CredFree(credentials);
    return names;
}

bool SystemSecretStore::write(const QString& name, const QString& secret, QString* error)
{
    std::wstring targetName = target(name);
    QByteArray bytes = secret.toUtf8();
    CREDENTIALW credential{};
    credential.Type = CRED_TYPE_GENERIC;
    credential.TargetName = targetName.data();
    credential.CredentialBlob = reinterpret_cast<BYTE*>(bytes.data());
    credential.CredentialBlobSize = DWORD(bytes.size());
    credential.Persist = CRED_PERSIST_LOCAL_MACHINE; // Of this user, but not on other computers.
    if (CredWriteW(&credential, 0))
        return true;
    *error = qt_error_string(int(GetLastError()));
    return false;
}

void SystemSecretStore::remove(const QString& name)
{
    CredDeleteW(target(name).c_str(), CRED_TYPE_GENERIC, 0);
}

} // namespace muxora
