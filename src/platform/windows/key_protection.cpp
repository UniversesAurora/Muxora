#include "keys/key_protection.hpp"

#include <QDir>

#include <windows.h>

#include <dpapi.h>

namespace muxora {
namespace {

template <typename Call>
QByteArray converted(Call call, const QByteArray& bytes, QString* error)
{
    DATA_BLOB input{DWORD(bytes.size()), reinterpret_cast<BYTE*>(const_cast<char*>(bytes.constData()))};
    DATA_BLOB output{};
    if (!call(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output)) {
        *error = qt_error_string(int(GetLastError()));
        return {};
    }
    const QByteArray result(reinterpret_cast<const char*>(output.pbData), output.cbData);
    LocalFree(output.pbData);
    return result;
}

} // namespace

QByteArray protectForUser(const QByteArray& bytes, QString* error)
{
    return converted(CryptProtectData, bytes, error);
}

QByteArray unprotectForUser(const QByteArray& bytes, QString* error)
{
    return converted(CryptUnprotectData, bytes, error);
}

// The permissions of QFile::open() are not enough: they let everybody read the
// attributes, and for that alone ssh refuses the key.
bool createPrivateFile(const QString& path, QString* error)
{
    alignas(TOKEN_USER) BYTE user[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    alignas(ACL) BYTE storage[sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) + SECURITY_MAX_SID_SIZE];
    auto* access = reinterpret_cast<ACL*>(storage);
    SECURITY_DESCRIPTOR descriptor;
    SECURITY_ATTRIBUTES attributes{sizeof attributes, &descriptor, FALSE};
    DWORD size = 0;
    HANDLE file = INVALID_HANDLE_VALUE;
    if (GetTokenInformation(GetCurrentProcessToken(), TokenUser, user, sizeof user, &size)
        && InitializeAcl(access, sizeof storage, ACL_REVISION)
        && AddAccessAllowedAce(access, ACL_REVISION, FILE_ALL_ACCESS, reinterpret_cast<TOKEN_USER*>(user)->User.Sid)
        && InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION)
        && SetSecurityDescriptorDacl(&descriptor, TRUE, access, FALSE)
        && SetSecurityDescriptorControl(&descriptor, SE_DACL_PROTECTED, SE_DACL_PROTECTED)) // Nothing from the directory.
        file = CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(), GENERIC_WRITE, 0, &attributes, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        *error = qt_error_string(int(GetLastError()));
        return false;
    }
    CloseHandle(file);
    return true;
}

} // namespace muxora
