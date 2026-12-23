#include "agent/agent.hpp"

#include <windows.h>
#include <sddl.h>

namespace muxora {

QString agentPipeName()
{
    alignas(TOKEN_USER) BYTE user[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    DWORD size = 0;
    LPWSTR sid = nullptr;
    if (!GetTokenInformation(GetCurrentProcessToken(), TokenUser, user, sizeof user, &size)
        || !ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user)->User.Sid, &sid))
        return {};
    const QString name = QStringLiteral("muxora-agent-") + QString::fromWCharArray(sid);
    LocalFree(sid);
    return name;
}

} // namespace muxora
