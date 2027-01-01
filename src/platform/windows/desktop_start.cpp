#include "platform/windows/desktop_start.hpp"

#include "platform/windows/handles.hpp"
#include "platform/windows/user_environment.hpp"

#include <QProcess>

#include <vector>

namespace muxora {

bool startFromDesktop(QProcess& program)
{
    program.setProcessEnvironment(userEnvironment());
    // A process belongs to the job of its parent, which can be another than
    // the one that starts it: the shell, which draws the desktop, has none.
    DWORD shellProcess = 0;
    GetWindowThreadProcessId(GetShellWindow(), &shellProcess);
    const windows::UniqueHandle shell(OpenProcess(PROCESS_CREATE_PROCESS, FALSE, shellProcess));
    if (!shell)
        return program.startDetached(); // None runs, or this program may not use it.

    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<std::byte> memory(size);
    STARTUPINFOEXW startup{};
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
    HANDLE parent = shell.get();
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size))
        return program.startDetached();
    UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PARENT_PROCESS, &parent, sizeof(parent), nullptr, nullptr);
    program.setCreateProcessArgumentsModifier([&startup](QProcess::CreateProcessArguments* arguments) {
        startup.StartupInfo = *arguments->startupInfo;
        startup.StartupInfo.cb = sizeof(startup);
        // Handles would be those of the parent.
        startup.StartupInfo.dwFlags &= ~STARTF_USESTDHANDLES;
        arguments->inheritHandles = false;
        arguments->startupInfo = &startup.StartupInfo;
        arguments->flags |= EXTENDED_STARTUPINFO_PRESENT;
    });
    const bool started = program.startDetached();
    program.setCreateProcessArgumentsModifier({});
    DeleteProcThreadAttributeList(startup.lpAttributeList);
    return started;
}

} // namespace muxora
