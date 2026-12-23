#include "ppk_key.hpp"

#include <QScopeGuard>
#include <QtEndian>
#include <algorithm>
#include <libssh/libssh.h>
#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>

namespace muxora {
namespace {

struct Reader {
    QByteArrayView rest;
    bool valid = true;

    QByteArrayView line()
    {
        const auto end = rest.indexOf('\n');
        auto value = end < 0 ? rest : rest.first(end);
        rest = end < 0 ? QByteArrayView{} : rest.sliced(end + 1);
        if (value.endsWith('\r'))
            value.chop(1);
        return value;
    }

    QByteArray field(QByteArrayView prefix)
    {
        const auto value = line();
        if (!value.startsWith(prefix)) {
            valid = false;
            return {};
        }
        return value.sliced(prefix.size()).toByteArray();
    }

    QByteArray hex(QByteArrayView prefix)
    {
        const auto text = field(prefix);
        const auto bytes = QByteArray::fromHex(text);
        if (bytes.size() * 2 != text.size())
            valid = false;
        return bytes;
    }

    QByteArray block(QByteArrayView prefix)
    {
        const int count = field(prefix).toInt();
        QByteArray encoded;
        for (int i = 0; i < count; ++i) {
            const auto part = line();
            if (part.isEmpty())
                return {};
            encoded.append(part);
        }
        return QByteArray::fromBase64(encoded, QByteArray::AbortOnBase64DecodingErrors);
    }
};

void putInt(QByteArray& out, quint32 number)
{
    number = qToBigEndian(number);
    out.append(reinterpret_cast<const char*>(&number), 4);
}

void put(QByteArray& out, QByteArrayView value)
{
    putInt(out, quint32(value.size()));
    out.append(value);
}

QByteArrayView take(QByteArrayView& data)
{
    if (data.size() < 4)
        return {};
    const auto size = qFromBigEndian<quint32>(data.data());
    if (size > data.size() - 4)
        return {};
    const auto value = data.sliced(4, size);
    data.slice(4 + qsizetype(size));
    return value;
}

bool decrypt(QByteArray& bytes, const unsigned char* keys)
{
    auto* ctx = EVP_CIPHER_CTX_new();
    const auto cleanup = qScopeGuard([&] { EVP_CIPHER_CTX_free(ctx); });
    auto* data = reinterpret_cast<unsigned char*>(bytes.data());
    int written = 0;
    int last = 0;
    return ctx && EVP_DecryptInit_ex(ctx, EVP_aes_256_cbc(), nullptr, keys, keys + 32)
        && EVP_CIPHER_CTX_set_padding(ctx, 0)
        && EVP_DecryptUpdate(ctx, data, &written, data, int(bytes.size()))
        && EVP_DecryptFinal_ex(ctx, data + written, &last);
}

// By way of the format of OpenSSH, not encrypted and only in memory.
ssh_key importKey(QByteArrayView pub, QByteArrayView secret, bool encrypted)
{
    auto fields = pub;
    const auto algorithm = take(fields);
    QByteArray body;
    QByteArray binary("openssh-key-v1\0", 15);
    body.append(8, '\0'); // The same number twice, by which others see that decrypting worked.
    put(body, algorithm);
    if (algorithm == "ssh-rsa") {
        const auto e = take(fields);
        const auto n = take(fields);
        const auto d = take(secret);
        const auto p = take(secret);
        const auto q = take(secret);
        const auto iqmp = take(secret);
        if (e.empty() || n.empty() || d.empty() || p.empty() || q.empty() || iqmp.empty())
            return nullptr;
        for (auto value : {n, e, d, iqmp, p, q})
            put(body, value);
    } else if (algorithm == "ssh-ed25519") {
        const auto point = take(fields);
        const auto seed = take(secret);
        if (point.size() != 32 || seed.size() != 32)
            return nullptr;
        put(body, point);
        putInt(body, 64);
        body.append(seed);
        body.append(point);
    } else {
        const auto curve = take(fields);
        const auto point = take(fields);
        const auto d = take(secret);
        if (curve.empty() || point.empty() || d.empty())
            return nullptr;
        put(body, curve);
        put(body, point);
        put(body, d);
    }
    if (!fields.empty() || secret.size() >= (encrypted ? 16 : 1))
        return nullptr;
    putInt(body, 0); // Empty comment.
    for (char pad = 1; body.size() % 8; ++pad)
        body.append(pad);

    put(binary, "none");
    put(binary, "none");
    putInt(binary, 0);
    putInt(binary, 1);
    put(binary, pub);
    put(binary, body);
    const QByteArray text = "-----BEGIN OPENSSH PRIVATE KEY-----\n" + binary.toBase64() + "\n-----END OPENSSH PRIVATE KEY-----\n";
    ssh_key key = nullptr;
    ssh_pki_import_privkey_base64(text.constData(), nullptr, nullptr, nullptr, &key);
    return key;
}

} // namespace

bool isPpk(QByteArrayView file)
{
    return file.startsWith("PuTTY-User-Key-File-");
}

PpkKey::PpkKey(QByteArrayView file)
{
    Reader reader{file};
    v2_ = file.startsWith("PuTTY-User-Key-File-2: ");
    algorithm_ = reader.field(v2_ ? "PuTTY-User-Key-File-2: " : "PuTTY-User-Key-File-3: ");
    if (algorithm_ != "ssh-rsa" && algorithm_ != "ssh-ed25519" && algorithm_ != "ecdsa-sha2-nistp256"
        && algorithm_ != "ecdsa-sha2-nistp384" && algorithm_ != "ecdsa-sha2-nistp521")
        return;
    encryption_ = reader.field("Encryption: ");
    if (encryption_ != "none" && encryption_ != "aes256-cbc")
        return;
    comment_ = reader.field("Comment: ");
    public_ = reader.block("Public-Lines: ");
    QByteArrayView pub(public_);
    if (take(pub) != algorithm_)
        return;
    if (!v2_ && encryption_ != "none") {
        kdf_ = reader.field("Key-Derivation: ");
        if (kdf_ != "Argon2d" && kdf_ != "Argon2i" && kdf_ != "Argon2id")
            return;
        memory_ = reader.field("Argon2-Memory: ").toUInt();
        passes_ = reader.field("Argon2-Passes: ").toUInt();
        lanes_ = reader.field("Argon2-Parallelism: ").toUInt();
        salt_ = reader.hex("Argon2-Salt: ");
        if (!memory_ || !passes_ || !lanes_ || salt_.isEmpty())
            return;
    }
    private_ = reader.block("Private-Lines: ");
    if (private_.isEmpty() || (encryption_ != "none" && private_.size() % 16))
        return;
    const auto mac = reader.hex("Private-MAC: ");
    if (reader.valid && reader.rest.trimmed().empty() && mac.size() == (v2_ ? 20 : 32))
        mac_ = mac;
}

ssh_key PpkKey::publicKey() const
{
    ssh_key key = nullptr;
    if (!mac_.isEmpty())
        ssh_pki_import_pubkey_base64(public_.toBase64(), ssh_key_type_from_name(algorithm_), &key);
    return key;
}

// Both versions use the v3 layout here: AES key, IV, MAC key.
bool PpkKey::derive(const QByteArray& passphrase, unsigned char* keys) const
{
    if (v2_) {
        QByteArray input;
        if (encryption_ != "none") {
            input = QByteArray(4, '\0') + passphrase;
            for (int i = 0; i < 2; ++i) {
                input[3] = char(i);
                if (!EVP_Q_digest(nullptr, "SHA1", nullptr, input.constData(), input.size(), keys + i * 20, nullptr))
                    return false;
            }
            std::fill_n(keys + 32, 16, '\0'); // Of the second digest only 12 bytes are used.
        }
        input = "putty-private-key-file-mac-key";
        if (encryption_ != "none")
            input.append(passphrase);
        return EVP_Q_digest(nullptr, "SHA1", nullptr, input.constData(), input.size(), keys + 48, nullptr);
    }
    if (encryption_ == "none")
        return true;

    auto* kdf = EVP_KDF_fetch(nullptr, kdf_.constData(), nullptr);
    auto* ctx = kdf ? EVP_KDF_CTX_new(kdf) : nullptr;
    const auto cleanup = qScopeGuard([&] {
        EVP_KDF_CTX_free(ctx);
        EVP_KDF_free(kdf);
    });
    auto memory = memory_;
    auto passes = passes_;
    auto lanes = lanes_;
    OSSL_PARAM params[] = {
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_PASSWORD, const_cast<char*>(passphrase.data()), passphrase.size()),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT, const_cast<char*>(salt_.data()), salt_.size()),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_MEMCOST, &memory),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ITER, &passes),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_LANES, &lanes),
        OSSL_PARAM_construct_end()
    };
    return ctx && EVP_KDF_derive(ctx, keys, 80, params) == 1;
}

KeyResult PpkKey::read(const QByteArray& passphrase, ssh_key& key) const
{
    key = nullptr;
    if (mac_.isEmpty())
        return KeyResult::Invalid;
    const bool encrypted = encryption_ != "none";
    if (encrypted && passphrase.isNull())
        return KeyResult::Passphrase;

    unsigned char keys[80]{};
    QByteArray plain = private_;
    QByteArray message;
    if (!derive(passphrase, keys) || (encrypted && !decrypt(plain, keys)))
        return KeyResult::Invalid;
    put(message, algorithm_);
    put(message, encryption_);
    put(message, comment_);
    put(message, public_);
    put(message, plain);
    unsigned char actual[32];
    const int keyLength = v2_ ? 20 : encrypted ? 32 : 0;
    if (!EVP_Q_mac(nullptr, "HMAC", nullptr, v2_ ? "SHA1" : "SHA256", nullptr, keys + 48, keyLength,
                   reinterpret_cast<const unsigned char*>(message.constData()), message.size(), actual, sizeof(actual), nullptr))
        return KeyResult::Invalid;
    if (CRYPTO_memcmp(actual, mac_.constData(), mac_.size()) != 0)
        return encrypted ? KeyResult::Passphrase : KeyResult::Invalid;

    key = importKey(public_, plain, encrypted);
    return key ? KeyResult::Success : KeyResult::Invalid;
}

} // namespace muxora
