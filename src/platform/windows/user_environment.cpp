#include "platform/windows/user_environment.hpp"

#include <QScopeGuard>

#include <qt_windows.h>
#include <userenv.h>

namespace muxora {

QProcessEnvironment userEnvironment()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_DUPLICATE, &token))
        return QProcessEnvironment::systemEnvironment();
    const auto closeToken = qScopeGuard([&] { CloseHandle(token); });
    void* block = nullptr;
    if (!CreateEnvironmentBlock(&block, token, FALSE))
        return QProcessEnvironment::systemEnvironment();
    const auto destroyBlock = qScopeGuard([&] { DestroyEnvironmentBlock(block); });
    QProcessEnvironment environment;
    for (auto* entry = static_cast<const wchar_t*>(block); *entry; entry += wcslen(entry) + 1) {
        const QString variable = QString::fromWCharArray(entry);
        // The names of the current directories of drives begin with "=".
        if (const qsizetype equals = variable.indexOf(u'=', 1); equals > 0)
            environment.insert(variable.first(equals), variable.sliced(equals + 1));
    }
    return environment;
}

} // namespace muxora
