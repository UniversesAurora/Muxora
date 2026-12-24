#include "files/watched_tree.hpp"

#include <qt_windows.h>

#include <QDir>
#include <QWinEventNotifier>

namespace muxora {

struct WatchedTree::System {
    explicit System(const QString& directory)
        : handle(CreateFileW(reinterpret_cast<const wchar_t*>(QDir::toNativeSeparators(directory).utf16()), FILE_LIST_DIRECTORY,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                             FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr))
    {
        overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        notifier.setHandle(overlapped.hEvent);
        watching = handle != INVALID_HANDLE_VALUE && read();
        notifier.setEnabled(watching);
    }
    ~System()
    {
        notifier.setEnabled(false);
        if (watching) {
            // The system writes to the buffer until it has said that it is over.
            CancelIoEx(handle, &overlapped);
            DWORD size = 0;
            GetOverlappedResult(handle, &overlapped, &size, TRUE);
        }
        if (handle != INVALID_HANDLE_VALUE)
            CloseHandle(handle);
        CloseHandle(overlapped.hEvent);
    }

    bool read()
    {
        return ReadDirectoryChangesW(handle, buffer, sizeof buffer, TRUE,
                                     FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE,
                                     nullptr, &overlapped, nullptr);
    }

    [[nodiscard]] QStringList directories(DWORD size) const
    {
        QStringList result;
        for (const char* at = buffer; size > 0;) {
            const auto* entry = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(at);
            const QString name = QDir::fromNativeSeparators(QString::fromWCharArray(entry->FileName, entry->FileNameLength / sizeof(wchar_t)));
            const qsizetype slash = name.lastIndexOf(u'/');
            const QString directory = slash < 0 ? QString() : name.first(slash);
            if (!result.contains(directory))
                result << directory;
            if (!entry->NextEntryOffset)
                break;
            at += entry->NextEntryOffset;
        }
        return result;
    }

    const HANDLE handle;
    bool watching = false;
    OVERLAPPED overlapped{};
    QWinEventNotifier notifier;
    // Over the network it may not be larger.
    alignas(DWORD) char buffer[64 * 1024];
};

WatchedTree::WatchedTree(const QString& directory, QObject* parent)
    : QObject(parent), system_(std::make_unique<System>(directory))
{
    connect(&system_->notifier, &QWinEventNotifier::activated, this, [this] {
        DWORD size = 0;
        const bool read = GetOverlappedResult(system_->handle, &system_->overlapped, &size, FALSE);
        const QStringList directories = system_->directories(read ? size : 0);
        ResetEvent(system_->overlapped.hEvent);
        system_->watching = read && system_->read();
        if (!system_->watching) {
            system_->notifier.setEnabled(false);
            emit lost();
        } else {
            emit changed(directories);
        }
    });
}

WatchedTree::~WatchedTree() = default;

bool WatchedTree::watching() const
{
    return system_->watching;
}

} // namespace muxora
