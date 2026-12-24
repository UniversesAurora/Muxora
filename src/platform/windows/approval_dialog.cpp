#include "agent/approval_dialog.hpp"

#include <QCoreApplication>
#include <mutex>
#include <thread>

#include <windows.h>
#include <commctrl.h>
#include <wtsapi32.h>

namespace muxora {

struct ApprovalDialog::Shown {
    std::mutex mutex;
    HWND window = nullptr;
    bool over = false;
    std::thread thread;
};

// It has a loop of its own, so it gets a thread of its own too.
ApprovalDialog::ApprovalDialog(const QString& question, const QString& text, const QString& more, std::function<void(bool, bool)> answered)
    : shown_(std::make_shared<Shown>())
{
    shown_->thread = std::thread([shown = shown_.get(), later = std::weak_ptr(shown_), question = question.toStdWString(), text = text.toStdWString(),
                                  more = more.toStdWString(),
                                  allow = QCoreApplication::translate("Muxora", "Allow").toStdWString(),
                                  refuse = QCoreApplication::translate("Muxora", "Don't Allow").toStdWString(), answered = std::move(answered)] {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        const TASKDIALOG_BUTTON buttons[] = {{IDYES, allow.c_str()}, {IDCANCEL, refuse.c_str()}};
        TASKDIALOGCONFIG config{.cbSize = sizeof config};
        config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT;
        config.pszWindowTitle = L"Muxora";
        config.pszMainInstruction = question.c_str();
        config.pszContent = text.c_str();
        config.pszVerificationText = more.empty() ? nullptr : more.c_str();
        config.cButtons = ARRAYSIZE(buttons);
        config.pButtons = buttons;
        config.nDefaultButton = IDCANCEL; // It may come up while the user types.
        config.lpCallbackData = reinterpret_cast<LONG_PTR>(shown);
        config.pfCallback = [](HWND window, UINT message, WPARAM, LPARAM, LONG_PTR data) -> HRESULT {
            // Windows does not let a program in the background come to the front.
            if (message == TDN_CREATED)
                SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            auto* self = reinterpret_cast<Shown*>(data);
            const std::lock_guard lock(self->mutex);
            if (message == TDN_CREATED) {
                self->window = window;
                if (self->over)
                    PostMessageW(window, TDM_CLICK_BUTTON, IDCANCEL, 0);
            } else if (message == TDN_DESTROYED) {
                self->window = nullptr;
            }
            return S_OK;
        };
        int button = IDCANCEL;
        BOOL ticked = FALSE;
        if (const HRESULT result = TaskDialogIndirect(&config, &button, nullptr, &ticked); FAILED(result))
            qWarning("Could not ask the user: %08lx", result);
        QMetaObject::invokeMethod(qApp, [later, answered, allowed = button == IDYES, ticked = ticked != FALSE] {
            if (!later.expired())
                answered(allowed, ticked);
        }, Qt::QueuedConnection);
    });
}

ApprovalDialog::~ApprovalDialog()
{
    {
        const std::lock_guard lock(shown_->mutex);
        shown_->over = true;
        if (shown_->window)
            PostMessageW(shown_->window, TDM_CLICK_BUTTON, IDCANCEL, 0);
    }
    shown_->thread.join();
}

bool callWhenLocked(std::function<void()> function)
{
    static std::function<void()> call;
    call = std::move(function);
    WNDCLASSW type{};
    type.lpszClassName = L"MuxoraAgentSession";
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpfnWndProc = [](HWND window, UINT message, WPARAM what, LPARAM more) -> LRESULT {
        if (message == WM_WTSSESSION_CHANGE && what == WTS_SESSION_LOCK)
            call();
        return DefWindowProcW(window, message, what, more);
    };
    RegisterClassW(&type);
    const HWND window = CreateWindowW(type.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, type.hInstance, nullptr);
    return window && WTSRegisterSessionNotification(window, NOTIFY_FOR_THIS_SESSION);
}

} // namespace muxora
