#pragma once

#include <QByteArray>
#include <QScopeGuard>
#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <span>

namespace muxora {

// Fills `key` from a password, slowly, so that nobody can try many. `kind` is
// Argon2d, Argon2i or Argon2id, and `memory` in KiB.
[[nodiscard]] inline bool argon2(const char* kind, const QByteArray& password, const QByteArray& salt, quint32 memory, quint32 passes, quint32 lanes, std::span<unsigned char> key)
{
    auto* kdf = EVP_KDF_fetch(nullptr, kind, nullptr);
    auto* ctx = kdf ? EVP_KDF_CTX_new(kdf) : nullptr;
    const auto cleanup = qScopeGuard([&] {
        EVP_KDF_CTX_free(ctx);
        EVP_KDF_free(kdf);
    });
    const OSSL_PARAM params[] = {
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_PASSWORD, const_cast<char*>(password.data()), password.size()),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT, const_cast<char*>(salt.data()), salt.size()),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_MEMCOST, &memory),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ITER, &passes),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_LANES, &lanes),
        OSSL_PARAM_construct_end()
    };
    return ctx && EVP_KDF_derive(ctx, key.data(), key.size(), params) == 1;
}

} // namespace muxora
