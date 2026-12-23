#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <cstdint>

struct ssh_key_struct;

namespace muxora {

[[nodiscard]] bool isPpk(QByteArrayView file);

enum class KeyResult { Success, Passphrase, Invalid }; // Passphrase: it needs one, or another one.

// A private key in the format of PuTTY, version 2 or 3, which libssh cannot
// read. See the appendix on the format in PuTTY's manual.
class PpkKey {
public:
    explicit PpkKey(QByteArrayView file);

    // The caller owns the keys. Null for a file that cannot be used.
    [[nodiscard]] ssh_key_struct* publicKey() const;
    [[nodiscard]] KeyResult read(const QByteArray& passphrase, ssh_key_struct*& key) const;

private:
    bool derive(const QByteArray& passphrase, unsigned char* keys) const;

    QByteArray algorithm_;
    QByteArray encryption_;
    QByteArray comment_;
    QByteArray public_;
    QByteArray private_;
    QByteArray mac_;
    QByteArray kdf_;
    QByteArray salt_;
    uint32_t memory_ = 0;
    uint32_t passes_ = 0;
    uint32_t lanes_ = 0;
    bool v2_ = false;
};

} // namespace muxora
