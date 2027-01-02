#include "common/system_verification.hpp"

#include <QCoreApplication>
#include <QDebug>
#include <QWindow>
#include <future>

#include <windows.h>
#include <UserConsentVerifierInterop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Security.Credentials.UI.h>

using namespace winrt::Windows::Security::Credentials::UI;
using winrt::Windows::Foundation::IAsyncOperation;

namespace muxora {
namespace {

// Comes back to the thread of the interface by itself.
winrt::fire_and_forget ask(HWND window, winrt::hstring message, std::function<void(bool, const QString&)> finished)
{
    auto result = UserConsentVerificationResult::DeviceNotPresent;
    try {
        const auto verifier = winrt::get_activation_factory<UserConsentVerifier, IUserConsentVerifierInterop>();
        result = co_await winrt::capture<IAsyncOperation<UserConsentVerificationResult>>(
            verifier, &IUserConsentVerifierInterop::RequestVerificationForWindowAsync, window, static_cast<HSTRING>(winrt::get_abi(message)));
    } catch (const winrt::hresult_error& error) {
        qWarning().noquote() << QString::fromStdWString(std::wstring(error.message()));
    }
    const bool verified = result == UserConsentVerificationResult::Verified;
    finished(verified, verified || result == UserConsentVerificationResult::Canceled
                           ? QString()
                           : QCoreApplication::translate("Muxora", "Windows Hello could not tell that it is you."));
}

class WindowsHello final : public SystemVerification {
public:
    [[nodiscard]] bool isAvailable() const override
    {
        // The thread of the interface must not wait for it. What WinRT keeps
        // lives as long as some thread is in this apartment.
        static CO_MTA_USAGE_COOKIE cookie;
        static const HRESULT ready = CoIncrementMTAUsage(&cookie);
        return SUCCEEDED(ready) && std::async(std::launch::async, [] {
            try {
                return UserConsentVerifier::CheckAvailabilityAsync().get() == UserConsentVerifierAvailability::Available;
            } catch (const winrt::hresult_error&) {
                return false;
            }
        }).get();
    }

    void verify(QWindow& window, const QString& message, std::function<void(bool, const QString&)> finished) override
    {
        ask(reinterpret_cast<HWND>(window.winId()), winrt::hstring(message.toStdWString()), std::move(finished));
    }
};

} // namespace

std::unique_ptr<SystemVerification> systemVerification() { return std::make_unique<WindowsHello>(); }

} // namespace muxora
