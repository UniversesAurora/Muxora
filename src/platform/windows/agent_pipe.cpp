#include "agent/agent.hpp"

#include "handles.hpp"

#include <QDir>
#include <QFileInfo>

#include <windows.h>
#include <sddl.h>

namespace muxora {

QString agentPipeName(const QString& userDirectory)
{
    alignas(TOKEN_USER) BYTE user[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    DWORD size = 0;
    LPWSTR sid = nullptr;
    if (!GetTokenInformation(GetCurrentProcessToken(), TokenUser, user, sizeof user, &size)
        || !ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user)->User.Sid, &sid))
        return {};
    const QString name = QStringLiteral("muxora-agent-") + QString::fromWCharArray(sid);
    LocalFree(sid);
    // A path itself may be too long for the name of a pipe.
    const QString directory = QDir::cleanPath(QDir(userDirectory).absolutePath()).toLower();
    return name + QLatin1Char('-') + QUuid::createUuidV5(QUuid(), directory).toString(QUuid::WithoutBraces);
}

QString agentClient(qintptr pipe)
{
    ULONG process = 0;
    if (!GetNamedPipeClientProcessId(reinterpret_cast<HANDLE>(pipe), &process))
        return {};
    const windows::UniqueHandle client(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process));
    std::wstring path(32768, L'\0'); // As long as a path may be.
    DWORD size = DWORD(path.size());
    if (!client || !QueryFullProcessImageNameW(client.get(), 0, path.data(), &size))
        return {};
    return QFileInfo(QString::fromWCharArray(path.data(), size)).completeBaseName();
}

} // namespace muxora
