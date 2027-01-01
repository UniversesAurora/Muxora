#include "agent/agent.hpp"
#include "keys/agent_pipe.hpp"

#include "handles.hpp"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QTimer>
#include <QWinEventNotifier>

#include <windows.h>
#include <sddl.h>
#include <shellapi.h>
#include <tlhelp32.h>

namespace muxora {

QString agentPipeName(const QString& userDirectory)
{
    alignas(TOKEN_USER) BYTE user[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    DWORD size = 0;
    LPWSTR sid = nullptr;
    if (!GetTokenInformation(GetCurrentProcessToken(), TokenUser, user, sizeof user, &size)
        || !ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user)->User.Sid, &sid))
        return {};
    const QString name = agentPipePrefix + QString::fromWCharArray(sid);
    LocalFree(sid);
    // A path itself may be too long for the name of a pipe.
    const QString directory = QDir::cleanPath(QDir(userDirectory).absolutePath()).toLower();
    return name + QLatin1Char('-') + QUuid::createUuidV5(QUuid(), directory).toString(QUuid::WithoutBraces);
}

namespace {

struct Program {
    windows::UniqueHandle handle;
    QString path;
    quint64 started = 0;
};

Program programOf(DWORD process)
{
    Program program{windows::UniqueHandle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process)), {}, 0};
    std::wstring path(32768, L'\0'); // As long as a path may be.
    DWORD size = DWORD(path.size());
    FILETIME started, ended, kernel, user;
    if (program.handle && QueryFullProcessImageNameW(program.handle.get(), 0, path.data(), &size)
        && GetProcessTimes(program.handle.get(), &started, &ended, &kernel, &user)) {
        program.path = QString::fromWCharArray(path.data(), size);
        program.started = quint64(started.dwHighDateTime) << 32 | started.dwLowDateTime;
    }
    return program;
}

QHash<DWORD, DWORD> parents()
{
    QHash<DWORD, DWORD> result;
    const windows::UniqueHandle all = windows::ownFile(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W entry{.dwSize = sizeof entry};
    for (BOOL more = all && Process32FirstW(all.get(), &entry); more; more = Process32NextW(all.get(), &entry))
        result.insert(entry.th32ProcessID, entry.th32ParentProcessID);
    return result;
}

// Such as the desktop: the start of a program, not what it belongs to.
bool isStarter(DWORD process, const QString& path)
{
    DWORD session = 0, ours = 0, shell = 0;
    ProcessIdToSessionId(process, &session);
    ProcessIdToSessionId(GetCurrentProcessId(), &ours);
    GetWindowThreadProcessId(GetShellWindow(), &shell);
    return session != ours || (shell && path.compare(programOf(shell).path, Qt::CaseInsensitive) == 0)
        || path.endsWith(QStringLiteral("\\System32\\sihost.exe"), Qt::CaseInsensitive);
}

bool hasWindows(const QString& path)
{
    // The high word is only there for programs that are not of the console.
    return HIWORD(SHGetFileInfoW(path.toStdWString().c_str(), 0, nullptr, 0, SHGFI_EXETYPE)) != 0;
}

} // namespace

AgentClient agentClient(qintptr pipe)
{
    ULONG process = 0;
    if (!GetNamedPipeClientProcessId(reinterpret_cast<HANDLE>(pipe), &process))
        return {};
    Program program = programOf(process);
    if (program.path.isEmpty())
        return {};
    AgentClient client{QFileInfo(program.path).completeBaseName(), {}, {}};
    // The closest one with windows; without any, the one that began it all.
    const QHash<DWORD, DWORD> parentOf = parents();
    while (!hasWindows(program.path)) {
        process = parentOf.value(process);
        Program parent = programOf(process);
        // The number of one that has ended may belong to a later one.
        if (parent.path.isEmpty() || parent.started >= program.started || isStarter(process, parent.path))
            break;
        program = std::move(parent);
    }
    client.applicationName = QFileInfo(program.path).completeBaseName();
    client.applicationPath = QDir::toNativeSeparators(program.path);
    return client;
}

namespace {

// Waits for the event with which an agent says that it is ready, and then for
// the end of its process.
class AgentWatch final : public QObject {
public:
    AgentWatch(const QString& pipe, std::function<void(bool)> changed)
        : pipe_((QStringLiteral("\\\\.\\pipe\\") + pipe).toStdWString())
        , ready_((QStringLiteral("Global\\") + pipe + QStringLiteral("-ready")).toStdWString())
        , changed_(std::move(changed))
    {
        connect(&notifier_, &QWinEventNotifier::activated, this, &AgentWatch::look);
        look();
    }
    ~AgentWatch() override { notifier_.setHandle(nullptr); }

private:
    void look()
    {
        // Not kept while an agent runs: the event has to go when that ends.
        watch(windows::UniqueHandle(CreateEventW(nullptr, TRUE, FALSE, ready_.c_str())));
        if (WaitForSingleObject(handle_.get(), 0) != WAIT_OBJECT_0)
            return tell(false);
        watch({});
        const auto pipe = windows::ownFile(CreateFileW(pipe_.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr));
        ULONG id = 0;
        windows::UniqueHandle process(pipe && GetNamedPipeServerProcessId(pipe.get(), &id) ? OpenProcess(SYNCHRONIZE, FALSE, id) : nullptr);
        // It serves somebody else just now, or is about to end.
        if (!process)
            return QTimer::singleShot(200, this, &AgentWatch::look);
        watch(std::move(process));
        tell(true);
    }
    void watch(windows::UniqueHandle handle)
    {
        notifier_.setHandle(nullptr);
        handle_ = std::move(handle);
        if (handle_) {
            notifier_.setHandle(handle_.get());
            notifier_.setEnabled(true);
        }
    }
    void tell(bool running)
    {
        if (std::exchange(running_, running) != running)
            changed_(running);
    }

    std::wstring pipe_;
    std::wstring ready_;
    std::function<void(bool)> changed_;
    windows::UniqueHandle handle_;
    QWinEventNotifier notifier_;
    bool running_ = false;
};

} // namespace

std::unique_ptr<QObject> watchAgent(const QString& pipe, std::function<void(bool running)> changed)
{
    return std::make_unique<AgentWatch>(pipe, std::move(changed));
}

} // namespace muxora
