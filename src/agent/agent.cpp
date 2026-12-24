#include "agent.hpp"

#include <QtEndian>
#include <libssh/libssh.h>
#include <openssl/ecdsa.h>
#include <openssl/pem.h>
#include <memory>

namespace muxora {
namespace {

// Of the protocol: draft-ietf-sshm-ssh-agent.
constexpr char UserAuthRequest = 50; // Of RFC 4252.
constexpr char Failure = 5, Success = 6, RequestIdentities = 11, IdentitiesAnswer = 12, SignRequest = 13, SignResponse = 14, Extension = 27;
constexpr quint32 RsaSha256 = 2, RsaSha512 = 4;

QByteArray number(quint32 value)
{
    value = qToBigEndian(value);
    return QByteArray(reinterpret_cast<const char*>(&value), 4);
}

QByteArray field(const QByteArray& value)
{
    return number(quint32(value.size())) + value;
}

bool takeField(QByteArrayView& input, QByteArrayView& value)
{
    if (input.size() < 4)
        return false;
    const auto size = qFromBigEndian<quint32>(input.data());
    input.slice(4);
    if (size > input.size())
        return false;
    value = input.first(size);
    input.slice(size);
    return true;
}

QByteArray mpint(const BIGNUM* value)
{
    QByteArray bytes(BN_num_bits(value) / 8 + 1, Qt::Uninitialized);
    BN_bn2binpad(value, reinterpret_cast<unsigned char*>(bytes.data()), int(bytes.size()));
    return field(bytes);
}

// Empty when that is not possible.
QByteArray signatureOf(const SshKey& key, QByteArrayView data, quint32 flags)
{
    QByteArray algorithm = key.publicKey.type().toLatin1();
    const EVP_MD* digest = nullptr;
    if (algorithm == "ssh-rsa" && (flags == RsaSha256 || flags == RsaSha512)) {
        algorithm = flags == RsaSha256 ? "rsa-sha2-256" : "rsa-sha2-512";
        digest = flags == RsaSha256 ? EVP_sha256() : EVP_sha512();
    } else if (flags != 0) {
        return {};
    } else if (algorithm == "ecdsa-sha2-nistp256") {
        digest = EVP_sha256();
    } else if (algorithm == "ecdsa-sha2-nistp384") {
        digest = EVP_sha384();
    } else if (algorithm == "ecdsa-sha2-nistp521") {
        digest = EVP_sha512();
    } else if (algorithm != "ssh-ed25519") {
        return {};
    }

    // libssh reads OpenSSH files but only exposes the signing key through PEM.
    ssh_key ssh = nullptr;
    if (ssh_pki_import_privkey_base64(key.privateKey, "", nullptr, nullptr, &ssh) != SSH_OK)
        return {};
    char* pem = nullptr;
    const int result = ssh_pki_export_privkey_base64_format(ssh, nullptr, nullptr, nullptr, &pem, SSH_FILE_FORMAT_PEM);
    ssh_key_free(ssh);
    if (result != SSH_OK)
        return {};
    BIO* input = BIO_new_mem_buf(pem, -1);
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> pkey(PEM_read_bio_PrivateKey(input, nullptr, nullptr, nullptr), EVP_PKEY_free);
    BIO_free(input);
    ssh_string_free_char(pem);
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!pkey || EVP_DigestSignInit(context.get(), nullptr, digest, nullptr, pkey.get()) != 1)
        return {};
    size_t size = EVP_PKEY_get_size(pkey.get());
    QByteArray signature(qsizetype(size), Qt::Uninitialized);
    if (EVP_DigestSign(context.get(), reinterpret_cast<unsigned char*>(signature.data()), &size,
                       reinterpret_cast<const unsigned char*>(data.data()), data.size()) != 1)
        return {};
    signature.resize(qsizetype(size));
    if (algorithm.startsWith("ecdsa-")) {
        // SSH encodes r and s separately, not as a DER sequence.
        auto* bytes = reinterpret_cast<const unsigned char*>(signature.constData());
        ECDSA_SIG* pair = d2i_ECDSA_SIG(nullptr, &bytes, long(size));
        Q_ASSERT(pair);
        signature = mpint(ECDSA_SIG_get0_r(pair)) + mpint(ECDSA_SIG_get0_s(pair));
        ECDSA_SIG_free(pair);
    }
    return QByteArray(1, SignResponse) + field(field(algorithm) + field(signature));
}

QByteArray blob(const SshPublicKey& key)
{
    return QByteArray::fromBase64(key.text.section(u' ', 1).toLatin1());
}

AgentConnection::Purpose purposeOf(QByteArrayView data)
{
    using enum AgentConnection::Purpose;
    constexpr QByteArrayView signature = "SSHSIG"; // As in PROTOCOL.sshsig of OpenSSH, for what is signed.
    if (data.startsWith(signature)) {
        QByteArrayView use;
        data.slice(signature.size());
        return takeField(data, use) && use == "git" ? Git : Other;
    }
    // RFC 4252, section 7: a session and what is sent to its server.
    QByteArrayView session, user, service, method;
    if (!takeField(data, session) || !data.startsWith(UserAuthRequest))
        return Other;
    data.slice(1);
    return takeField(data, user) && takeField(data, service) && service == "ssh-connection" && takeField(data, method)
            && method.startsWith("publickey") ? Login : Other;
}

} // namespace

QByteArray AgentConnection::failure()
{
    return QByteArray(1, Failure);
}

std::variant<QByteArray, AgentConnection::Wish> AgentConnection::take(QByteArrayView request)
{
    if (request.isEmpty())
        return failure();
    if (request.front() == RequestIdentities && request.size() == 1) {
        QByteArray identities;
        quint32 count = 0;
        for (const auto& entry : vault_.list().entries) {
            if (!entry.needsPassphrase) {
                identities += field(blob(entry.key)) + field(entry.key.comment.toUtf8());
                ++count;
            }
        }
        return QByteArray(1, IdentitiesAnswer) + number(count) + identities;
    }
    if (request.front() == Extension) {
        request.slice(1);
        QByteArrayView name, hostKey, session, signature;
        if (!takeField(request, name) || name != "session-bind@openssh.com" || !takeField(request, hostKey)
            || !takeField(request, session) || session.isEmpty() || !takeField(request, signature) || request.size() != 1)
            return failure();
        // ssh says so before it lets a server ask, which cannot take it back.
        // The signature would prove which server that is.
        if (request.front() != 0 && server_.isEmpty())
            server_ = session.toByteArray();
        return QByteArray(1, Success);
    }
    if (request.front() != SignRequest)
        return failure();
    request.slice(1);
    QByteArrayView publicKey, data;
    if (!takeField(request, publicKey) || !takeField(request, data) || request.size() != 4)
        return failure();
    for (const auto& entry : vault_.list().entries) {
        if (!entry.needsPassphrase && blob(entry.key) == publicKey)
            return Wish{entry, purposeOf(data), server_, data.toByteArray(), qFromBigEndian<quint32>(request.data())};
    }
    return failure();
}

QByteArray AgentConnection::sign(const Wish& wish) const
{
    QString error;
    const auto key = vault_.find(wish.key.id, &error);
    const QByteArray signature = key ? signatureOf(*key, wish.data, wish.flags) : QByteArray();
    return signature.isEmpty() ? failure() : signature;
}

} // namespace muxora
