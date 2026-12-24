#pragma once

#include <QString>

#include <qt_windows.h>

#include <aclapi.h>

namespace muxora {

// Whether nobody but the current user has any right to the file.
inline bool isPrivateFile(const QString& path)
{
    ACL* access = nullptr;
    void* descriptor = nullptr;
    if (GetNamedSecurityInfoW(path.toStdWString().c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &access,
                              nullptr, &descriptor) != ERROR_SUCCESS)
        return false;
    ACCESS_ALLOWED_ACE* entry = nullptr;
    alignas(TOKEN_USER) BYTE user[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    DWORD size = 0;
    const bool own = access->AceCount == 1 && GetAce(access, 0, reinterpret_cast<void**>(&entry))
        && GetTokenInformation(GetCurrentProcessToken(), TokenUser, user, sizeof user, &size)
        && EqualSid(&entry->SidStart, reinterpret_cast<TOKEN_USER*>(user)->User.Sid);
    LocalFree(descriptor);
    return own;
}

} // namespace muxora
