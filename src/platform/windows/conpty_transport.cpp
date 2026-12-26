#include "conpty_transport.hpp"

#include "handles.hpp"

#include <QDir>
#include <QFileInfo>
#include <QScopeGuard>
#include <QSet>
#include <QThread>
#include <QUuid>
#include <algorithm>
#include <atomic>
#include <conpty.h>
#include <mutex>
#include <optional>
#include <shellapi.h>
#include <tlhelp32.h>
#include <utility>
#include <vector>

namespace muxora {

using terminal_core::Size;
using windows::ownFile;
using windows::UniqueHandle;

namespace {

constexpr DWORD bufferSize = 64 * 1024;
// Input a program does not read. A single longer paste is still taken whole.
constexpr qsizetype queueLimit = 16 * 1024 * 1024;

QString systemError(DWORD code)
{
    return qt_error_string(int(code));
}

COORD toCoordinate(const Size& size)
{
    return {SHORT(std::clamp(size.columns, 1, 32767)), SHORT(std::clamp(size.rows, 1, 32767))};
}

// Threads that take the output of all programs and parse it. Never destroyed:
// programs may still be ending while the application does.
PTP_CALLBACK_ENVIRON ioThreads()
{
    static TP_CALLBACK_ENVIRON* const environment = [] {
        auto* created = new TP_CALLBACK_ENVIRON;
        InitializeThreadpoolEnvironment(created);
        PTP_POOL pool = CreateThreadpool(nullptr);
        SetThreadpoolThreadMaximum(pool, DWORD(std::clamp(QThread::idealThreadCount(), 1, 4)));
        SetThreadpoolCallbackPool(created, pool);
        return created;
    }();
    return environment;
}

bool hasParent(DWORD process)
{
    const auto snapshot = ownFile(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W entry{sizeof(entry)};
    QSet<DWORD> running;
    DWORD parent = 0;
    for (BOOL more = Process32FirstW(snapshot.get(), &entry); more; more = Process32NextW(snapshot.get(), &entry)) {
        running << entry.th32ProcessID;
        if (entry.th32ProcessID == process)
            parent = entry.th32ParentProcessID;
    }
    return running.contains(parent);
}

QSet<DWORD> childrenOf(DWORD process)
{
    const auto snapshot = ownFile(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W entry{sizeof(entry)};
    QSet<DWORD> children;
    for (BOOL more = Process32FirstW(snapshot.get(), &entry); more; more = Process32NextW(snapshot.get(), &entry)) {
        if (entry.th32ParentProcessID == process)
            children << entry.th32ProcessID;
    }
    return children;
}

bool isSuspended(DWORD process)
{
    const auto snapshot = ownFile(CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0));
    THREADENTRY32 entry{sizeof(entry)};
    for (BOOL more = Thread32First(snapshot.get(), &entry); more; more = Thread32Next(snapshot.get(), &entry)) {
        if (entry.th32OwnerProcessID != process)
            continue;
        const UniqueHandle thread(OpenThread(THREAD_SUSPEND_RESUME, FALSE, entry.th32ThreadID));
        if (!thread)
            return false;
        // Only this tells how often it was suspended before.
        const DWORD before = SuspendThread(thread.get());
        ResumeThread(thread.get());
        if (before == 0 || before == DWORD(-1))
            return false;
    }
    return true;
}

struct Pipe {
    UniqueHandle ours;   // For overlapped use.
    UniqueHandle theirs; // For the console, which reads and writes blocking.
};

// Anonymous pipes cannot be used overlapped, and a thread for each terminal
// would be too many.
std::optional<Pipe> createPipe(bool toProgram)
{
    const QString name = QStringLiteral("\\\\.\\pipe\\muxora-%1-%2")
                             .arg(GetCurrentProcessId())
                             .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    const auto* wideName = reinterpret_cast<const wchar_t*>(name.utf16());
    Pipe pipe;
    pipe.ours = ownFile(CreateNamedPipeW(
        wideName, (toProgram ? PIPE_ACCESS_OUTBOUND : PIPE_ACCESS_INBOUND) | FILE_FLAG_OVERLAPPED
            | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, bufferSize, bufferSize, 0, nullptr));
    if (!pipe.ours)
        return std::nullopt;
    pipe.theirs = ownFile(CreateFileW(wideName, toProgram ? GENERIC_READ : GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0,
                                      nullptr));
    if (!pipe.theirs)
        return std::nullopt;
    return pipe;
}

// Name=value pairs, each ended by a zero, in the order Windows wants them.
std::wstring environmentBlock(const QProcessEnvironment& environment)
{
    QStringList names = environment.keys();
    std::sort(names.begin(), names.end(), [](const QString& a, const QString& b) {
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });
    std::wstring block;
    for (const QString& name : std::as_const(names)) {
        block += (name + QLatin1Char('=') + environment.value(name)).toStdWString();
        block += L'\0';
    }
    block += L'\0';
    return block;
}

bool isConsoleProgram(const QString& path)
{
    // The kind is in the low word, and the high word is a version only for
    // programs with windows.
    const DWORD_PTR type =
        SHGetFileInfoW(reinterpret_cast<const wchar_t*>(path.utf16()), 0, nullptr, 0, SHGFI_EXETYPE);
    return LOWORD(type) != 0 && HIWORD(type) == 0;
}

} // namespace

// Everything the system may still use after the transport is gone. Each
// operation under way keeps it alive.
class ConptyTransport::Console final : public std::enable_shared_from_this<Console> {
public:
    explicit Console(Callbacks callbacks)
        : callbacks_(std::move(callbacks))
    {
    }

    ~Console()
    {
        if (readIo_)
            CloseThreadpoolIo(readIo_);
        if (writeIo_)
            CloseThreadpoolIo(writeIo_);
        if (exitWait_)
            CloseThreadpoolWait(exitWait_);
        if (console_)
            ConptyClosePseudoConsole(console_);
    }

    // Returns what went wrong, or nothing.
    QString start(const LocalProgram& program, const Size& size)
    {
        auto input = createPipe(true);
        auto output = createPipe(false);
        if (!input || !output)
            return systemError(GetLastError());
        input_ = std::move(input->ours);
        output_ = std::move(output->ours);
        // The console and the terminal have to agree on how wide characters are.
        const HRESULT created = ConptyCreatePseudoConsole(toCoordinate(size), input->theirs.get(), output->theirs.get(),
                                                          PSEUDOCONSOLE_GLYPH_WIDTH_WCSWIDTH, &console_);
        if (FAILED(created))
            return systemError(DWORD(created));

        readIo_ = CreateThreadpoolIo(output_.get(), &Console::onRead, this, ioThreads());
        writeIo_ = CreateThreadpoolIo(input_.get(), &Console::onWritten, this, ioThreads());
        // Closing a console may wait until its output was read, so that must
        // not take the threads that read it.
        exitWait_ = CreateThreadpoolWait(&Console::onExit, this, nullptr);
        if (!readIo_ || !writeIo_ || !exitWait_)
            return systemError(GetLastError());

        if (const DWORD failure = launch(program); failure != ERROR_SUCCESS)
            return systemError(failure);
        exitKeep_ = shared_from_this();
        SetThreadpoolWait(exitWait_, process_.get(), nullptr);
        readKeep_ = shared_from_this();
        read();
        return {};
    }

    void detach()
    {
        const std::lock_guard lock(callbackMutex_);
        callbacks_ = {};
    }

    bool write(QByteArrayView bytes)
    {
        if (bytes.isEmpty())
            return true;
        const std::lock_guard lock(writeMutex_);
        if (queued_.size() > queueLimit)
            return false;
        queued_ += bytes;
        if (!writeKeep_) {
            writeKeep_ = shared_from_this();
            writeQueued();
        }
        return true;
    }

    void resize(const Size& size)
    {
        const std::lock_guard lock(consoleMutex_);
        if (console_)
            ConptyResizePseudoConsole(console_, toCoordinate(size));
    }

    void clear()
    {
        const std::lock_guard lock(consoleMutex_);
        if (console_)
            ConptyClearPseudoConsole(console_, true);
    }

    // May take a moment; not for the interface thread.
    void closeConsole()
    {
        HPCON console = nullptr;
        {
            const std::lock_guard lock(consoleMutex_);
            console = std::exchange(console_, nullptr);
        }
        if (console)
            ConptyClosePseudoConsole(console);
    }

    void closeLater()
    {
        auto keep = std::make_unique<std::shared_ptr<Console>>(shared_from_this());
        const auto close = [](PTP_CALLBACK_INSTANCE, void* context) {
            const std::unique_ptr<std::shared_ptr<Console>> self(static_cast<std::shared_ptr<Console>*>(context));
            (*self)->closeConsole();
        };
        if (TrySubmitThreadpoolCallback(close, keep.get(), nullptr))
            (void)keep.release();
    }

    DWORD processId() const { return processId_; }

    QStringList runningPrograms() const
    {
        const auto pathOf = [](DWORD id) {
            const UniqueHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id));
            wchar_t path[MAX_PATH * 4];
            DWORD length = DWORD(std::size(path));
            return process && QueryFullProcessImageNameW(process.get(), 0, path, &length)
                ? QString::fromWCharArray(path, int(length))
                : QString();
        };
        // Some shells are started through a program of the same name in another
        // place, which does nothing more.
        const QString starter = pathOf(processId_);
        const QSet<DWORD> started = childrenOf(processId_);
        QStringList programs;
        for (const DWORD id : processes()) {
            if (id == processId_)
                continue;
            const QString path = pathOf(id);
            const QString name = QFileInfo(path).fileName();
            const bool shell = started.contains(id) && path.compare(starter, Qt::CaseInsensitive) != 0
                && name.compare(QFileInfo(starter).fileName(), Qt::CaseInsensitive) == 0;
            if (!name.isEmpty() && !shell && isConsoleProgram(path))
                programs += name;
        }
        return programs;
    }

private:
    // The program and all that it started, with or without a console.
    std::vector<DWORD> processes() const
    {
        std::vector<char> memory(sizeof(JOBOBJECT_BASIC_PROCESS_ID_LIST) + 1024 * sizeof(ULONG_PTR));
        auto* list = reinterpret_cast<JOBOBJECT_BASIC_PROCESS_ID_LIST*>(memory.data());
        if (!QueryInformationJobObject(job_.get(), JobObjectBasicProcessIdList, list, DWORD(memory.size()), nullptr)
            && GetLastError() != ERROR_MORE_DATA)
            return {};
        return {list->ProcessIdList, list->ProcessIdList + list->NumberOfProcessIdsInList};
    }

    // MSYS and Cygwin create programs suspended. When a shell of theirs is
    // ended before it lets one go, nobody else will, and the console waits for
    // that program for ever.
    void endStrandedPrograms() const
    {
        for (const DWORD id : processes()) {
            const UniqueHandle process(OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, id));
            if (process && !hasParent(id) && isSuspended(id))
                TerminateProcess(process.get(), 1);
        }
    }

    DWORD launch(const LocalProgram& program)
    {
        // Only to know what runs in the terminal. It ends nothing by itself:
        // closing the console does that for the programs in it.
        job_.reset(CreateJobObjectW(nullptr, nullptr));

        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        std::vector<char> memory(size);
        auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
        if (!InitializeProcThreadAttributeList(attributes, 1, 0, &size))
            return GetLastError();
        const auto release = qScopeGuard([&] { DeleteProcThreadAttributeList(attributes); });
        if (!UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, console_, sizeof(console_),
                                       nullptr, nullptr))
            return GetLastError();

        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb = sizeof(startup);
        startup.lpAttributeList = attributes;
        // Without this the program would write to this application's own
        // output when that is redirected.
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        std::wstring commandLine = program.commandLine.toStdWString();
        std::wstring environment = environmentBlock(program.environment);
        const std::wstring directory = QDir::toNativeSeparators(program.workingDirectory).toStdWString();
        PROCESS_INFORMATION started{};
        if (!CreateProcessW(nullptr, commandLine.data(), nullptr, nullptr, FALSE,
                            EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED,
                            environment.data(), directory.empty() ? nullptr : directory.c_str(), &startup.StartupInfo,
                            &started))
            return GetLastError();
        process_.reset(started.hProcess);
        processId_ = started.dwProcessId;
        const UniqueHandle thread(started.hThread);
        AssignProcessToJobObject(job_.get(), process_.get());
        ResumeThread(thread.get());
        return ERROR_SUCCESS;
    }

    void read()
    {
        StartThreadpoolIo(readIo_);
        if (!ReadFile(output_.get(), readBuffer_, bufferSize, nullptr, &readOperation_)) {
            const DWORD error = GetLastError();
            if (error != ERROR_IO_PENDING) {
                CancelThreadpoolIo(readIo_);
                finishReading();
            }
        }
    }

    static void CALLBACK onRead(PTP_CALLBACK_INSTANCE, void* context, void*, ULONG result, ULONG_PTR count, PTP_IO)
    {
        auto* self = static_cast<Console*>(context);
        if (result != ERROR_SUCCESS)
            return self->finishReading();
        {
            const std::lock_guard lock(self->callbackMutex_);
            if (self->callbacks_.opened)
                std::exchange(self->callbacks_.opened, nullptr)();
            if (self->callbacks_.received && count > 0)
                self->callbacks_.received(QByteArrayView(self->readBuffer_, qsizetype(count)));
        }
        self->read();
    }

    void finishReading()
    {
        const auto keep = std::exchange(readKeep_, nullptr);
        finish();
    }

    static void CALLBACK onExit(PTP_CALLBACK_INSTANCE, void* context, PTP_WAIT, TP_WAIT_RESULT)
    {
        auto* self = static_cast<Console*>(context);
        const auto keep = std::exchange(self->exitKeep_, nullptr);
        DWORD code = 0;
        GetExitCodeProcess(self->process_.get(), &code);
        self->exitCode_ = int(code);
        // What the program still printed comes out before the pipe ends.
        self->closeConsole();
        self->finish();
        // Usually nothing is left by now. What is may take the five seconds that
        // Windows gives it, and then leave a program behind.
        for (int i = 0; i < 100 && self->finished_ < 2; ++i) {
            Sleep(100);
            self->endStrandedPrograms();
        }
    }

    // The program ended and its output was read: the second one to come here
    // reports it.
    void finish()
    {
        if (finished_.fetch_add(1) != 1)
            return;
        const std::lock_guard lock(callbackMutex_);
        if (callbacks_.ended)
            callbacks_.ended({exitCode_, {}});
        callbacks_ = {};
    }

    // With the lock held.
    void writeQueued()
    {
        writing_ = std::exchange(queued_, {});
        StartThreadpoolIo(writeIo_);
        if (!WriteFile(input_.get(), writing_.constData(), DWORD(writing_.size()), nullptr, &writeOperation_)
            && GetLastError() != ERROR_IO_PENDING) {
            CancelThreadpoolIo(writeIo_);
            // Nobody reads any more. The end is reported by the reading side.
            writeKeep_.reset();
        }
    }

    static void CALLBACK onWritten(PTP_CALLBACK_INSTANCE, void* context, void*, ULONG result, ULONG_PTR, PTP_IO)
    {
        auto* self = static_cast<Console*>(context);
        std::shared_ptr<Console> keep; // Outlives the lock.
        const std::lock_guard lock(self->writeMutex_);
        if (result == ERROR_SUCCESS && !self->queued_.isEmpty()) {
            keep = self->writeKeep_;
            self->writeQueued();
        } else {
            keep = std::exchange(self->writeKeep_, nullptr);
        }
    }

    std::mutex callbackMutex_;
    Callbacks callbacks_;

    std::mutex consoleMutex_;
    HPCON console_ = nullptr;
    UniqueHandle job_;
    UniqueHandle process_;
    DWORD processId_ = 0;
    PTP_WAIT exitWait_ = nullptr;
    std::shared_ptr<Console> exitKeep_;
    int exitCode_ = 0;
    std::atomic<int> finished_ = 0;

    UniqueHandle output_;
    PTP_IO readIo_ = nullptr;
    OVERLAPPED readOperation_{};
    std::shared_ptr<Console> readKeep_;
    char readBuffer_[bufferSize];

    std::mutex writeMutex_;
    UniqueHandle input_;
    PTP_IO writeIo_ = nullptr;
    OVERLAPPED writeOperation_{};
    std::shared_ptr<Console> writeKeep_;
    QByteArray writing_;
    QByteArray queued_;
};

ConptyTransport::ConptyTransport(std::shared_ptr<Console> console)
    : console_(std::move(console))
{
}

std::unique_ptr<ConptyTransport> ConptyTransport::start(const LocalProgram& program, const Size& size,
                                                        Callbacks callbacks, QString* error)
{
    const auto console = std::make_shared<Console>(std::move(callbacks));
    if (const QString failure = console->start(program, size); !failure.isEmpty()) {
        *error = failure;
        return nullptr;
    }
    return std::unique_ptr<ConptyTransport>(new ConptyTransport(console));
}

ConptyTransport::~ConptyTransport()
{
    console_->detach();
    console_->closeLater();
}

bool ConptyTransport::write(QByteArrayView bytes)
{
    return console_->write(bytes);
}

void ConptyTransport::resize(const Size& size)
{
    console_->resize(size);
}

void ConptyTransport::clear()
{
    console_->clear();
}

void ConptyTransport::close()
{
    console_->closeLater();
}

qint64 ConptyTransport::processId() const
{
    return console_->processId();
}

QStringList ConptyTransport::runningPrograms() const
{
    return console_->runningPrograms();
}

} // namespace muxora
