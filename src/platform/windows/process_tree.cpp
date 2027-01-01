#include "process_tree.hpp"

#include "platform/windows/handles.hpp"

#include <QProcess>
#include <cstddef>
#include <vector>

namespace muxora {
namespace {

class WindowsProcessTree final : public ProcessTree {
public:
    WindowsProcessTree(windows::UniqueHandle job, std::vector<std::byte> attributeStorage)
        : job_(std::move(job))
        , jobHandle_(job_.get())
        , attributeStorage_(std::move(attributeStorage))
    {
    }

    ~WindowsProcessTree() override
    {
        terminate();
        if (attributeListInitialized_)
            DeleteProcThreadAttributeList(attributeList());
    }

    bool bindJobAttribute(QString* error)
    {
        SIZE_T listSize = attributeStorage_.size();
        if (!InitializeProcThreadAttributeList(attributeList(), 1, 0, &listSize)) {
            if (error)
                *error = qt_error_string();
            return false;
        }
        attributeListInitialized_ = true;
        // PROC_THREAD_ATTRIBUTE_JOB_LIST assigns the new process to the job
        // atomically inside CreateProcessW before its main thread runs.
        if (!UpdateProcThreadAttribute(attributeList(), 0, PROC_THREAD_ATTRIBUTE_JOB_LIST,
                                       &jobHandle_, sizeof(jobHandle_), nullptr, nullptr)) {
            if (error)
                *error = qt_error_string();
            return false;
        }
        return true;
    }

    void terminate() override
    {
        if (job_) {
            TerminateJobObject(job_.get(), 1);
            job_.reset();
        }
    }

    void apply(QProcess::CreateProcessArguments* cpargs)
    {
        Q_ASSERT(cpargs && cpargs->startupInfo);
        Q_ASSERT(!(cpargs->flags & EXTENDED_STARTUPINFO_PRESENT));
        startupInfoEx_ = {};
        startupInfoEx_.StartupInfo = *cpargs->startupInfo;
        startupInfoEx_.StartupInfo.cb = sizeof(STARTUPINFOEXW);
        startupInfoEx_.lpAttributeList = attributeList();
        cpargs->startupInfo = &startupInfoEx_.StartupInfo;
        cpargs->flags |= EXTENDED_STARTUPINFO_PRESENT;
    }

private:
    LPPROC_THREAD_ATTRIBUTE_LIST attributeList()
    {
        return reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeStorage_.data());
    }

    windows::UniqueHandle job_;
    HANDLE jobHandle_ = nullptr; // Stable address for PROC_THREAD_ATTRIBUTE_JOB_LIST until CreateProcessW returns.
    std::vector<std::byte> attributeStorage_;
    bool attributeListInitialized_ = false;
    STARTUPINFOEXW startupInfoEx_{};
};

} // namespace

std::unique_ptr<ProcessTree> attachProcessTree(QProcess& process, QString* error)
{
    windows::UniqueHandle job(CreateJobObjectW(nullptr, nullptr));
    if (!job) {
        if (error)
            *error = qt_error_string();
        return nullptr;
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
        if (error)
            *error = qt_error_string();
        return nullptr;
    }
    SIZE_T listSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &listSize);
    if (listSize == 0) {
        if (error)
            *error = qt_error_string();
        return nullptr;
    }
    auto tree = std::make_unique<WindowsProcessTree>(std::move(job), std::vector<std::byte>(listSize));
    if (!tree->bindJobAttribute(error))
        return nullptr;
    process.setCreateProcessArgumentsModifier([raw = tree.get()](QProcess::CreateProcessArguments* cpargs) {
        raw->apply(cpargs);
    });
    return tree;
}

} // namespace muxora
