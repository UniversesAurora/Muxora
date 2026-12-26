// SPDX-License-Identifier: MIT
#include "platform/input_method_state.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick_tabs.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <QGuiApplication>
#include <QHash>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QTest>
#include "support/test_main.hpp"
#include <iterator>
#include <memory>
#ifdef Q_OS_WIN
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <imm.h>
#include <msctf.h>
#include <oleauto.h>
#include <ole2.h>
#endif

using namespace window_system;

#ifdef Q_OS_WIN
namespace {
class TsfTestSession {
public:
    TsfTestSession()
    {
        CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_ALL,
            IID_PPV_ARGS(&manager_));
    }

    ~TsfTestSession() { close(); }

    bool open()
    {
        if (!manager_ || failed_) return false;
        const auto activateResult = manager_->Activate(&client_);
        const auto activated = SUCCEEDED(activateResult);
        const auto profilesResult = activated ? CoCreateInstance(
            CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_ALL,
            IID_PPV_ARGS(&profiles_)) : E_FAIL;
        const auto compartmentsResult = activated
            ? manager_->QueryInterface(IID_PPV_ARGS(&compartments_)) : E_FAIL;
        failed_ = !activated
            || FAILED(profilesResult) || FAILED(compartmentsResult);
        return !failed_;
    }

    bool activeProfile(TF_INPUTPROCESSORPROFILE& value)
    {
        return !failed_
            && SUCCEEDED(profiles_->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &value))
            && (value.dwFlags & TF_IPP_FLAG_ACTIVE);
    }

    bool activate(const TF_INPUTPROCESSORPROFILE& value)
    {
        return !failed_ && SUCCEEDED(profiles_->ActivateProfile(
            value.dwProfileType, value.langid, value.clsid, value.guidProfile, value.hkl,
            TF_IPPMF_FORPROCESS));
    }

    QVector<TF_INPUTPROCESSORPROFILE> inputProcessors()
    {
        IEnumTfInputProcessorProfiles* profiles = nullptr;
        if (failed_ || FAILED(profiles_->EnumProfiles(0, &profiles)))
            return {};
        TF_INPUTPROCESSORPROFILE candidates[128]{};
        ULONG count = 0;
        const auto next = profiles->Next(ULONG(std::size(candidates)), candidates, &count);
        profiles->Release();
        if (FAILED(next)) return {};
        QVector<TF_INPUTPROCESSORPROFILE> result;
        for (ULONG index = 0; index < count; ++index) {
            const auto& candidate = candidates[index];
            if (candidate.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR)
                result.append(candidate);
        }
        return result;
    }

private:
    void close()
    {
        if (profiles_) profiles_->Release();
        profiles_ = nullptr;
        if (compartments_) compartments_->Release();
        compartments_ = nullptr;
        if (manager_ && client_ != TF_CLIENTID_NULL) manager_->Deactivate();
        if (manager_) manager_->Release();
        manager_ = nullptr;
    }

    ITfThreadMgr* manager_ = nullptr;
    ITfInputProcessorProfileMgr* profiles_ = nullptr;
    ITfCompartmentMgr* compartments_ = nullptr;
    TfClientId client_ = TF_CLIENTID_NULL;
    bool failed_ = false;
};
} // namespace
#endif

namespace {
// Two tabs of QML text editors in one Quick window, driven by real clicks.
struct Editors {
    Editors() : component(&engine), workspace(std::make_unique<QuickWorkspace>(manager))
    {
        component.setData("import QtQuick; TextEdit { width: 200; height: 100 }", QUrl());
        workspace->setContentFactory([this](const TabOptions&, PaneId pane) {
            auto* item = qobject_cast<QQuickItem*>(component.create());
            items.insert(pane, item);
            return item;
        });
        window = manager.createWindow();
        first = manager.addTab(window, {"First", "test.input", {}});
        second = manager.addTab(window, {"Second", "test.input", {}});
        manager.showWindow(window);
    }
    [[nodiscard]] QQuickWindow* view() const { return workspace->window(window); }
    [[nodiscard]] QQuickItem* editor(TabId tab) const { return items.value(manager.model().tab(tab)->activePane); }
    // Clicks the tab's title, then its editor, as a user would.
    bool select(TabId tab)
    {
        quick::GroupItem* group = nullptr;
        if (!QTest::qWaitFor([&] {
                auto* dock = view() ? view()->contentItem()->findChild<quick::DockSurfaceItem*>() : nullptr;
                group = dock ? dock->group(manager.model().groupForTab(tab)) : nullptr;
                return test::tabReady(group, tab);
            }))
            return false;
        QTest::mouseClick(view(), Qt::LeftButton, {}, view()->mapFromGlobal(test::tabPoint(group, tab)));
        if (!QTest::qWaitFor([&] { return editor(tab) && editor(tab)->isVisible(); })) return false;
        QTest::mouseClick(view(), Qt::LeftButton, {}, editor(tab)->mapToScene(QPointF(10, 10)).toPoint());
        return QTest::qWaitFor([&] { return editor(tab)->hasActiveFocus(); });
    }
    WindowManager manager;
    QQmlEngine engine;
    QQmlComponent component;
    std::unique_ptr<QuickWorkspace> workspace;
    QHash<PaneId, QPointer<QQuickItem>> items;
    WindowId window;
    TabId first, second;
};
} // namespace

class InputMethodNativeTest final : public QObject {
    Q_OBJECT
private slots:
    void installedLayoutsRoundTrip() {
#ifdef Q_OS_WIN
        Editors editors;
        QTRY_VERIFY(editors.view());
        QVERIFY(QTest::qWaitForWindowActive(editors.view()));
        QVERIFY(editors.select(editors.first));
        auto backend = createInputMethodBackend();
        auto* window = editors.view();
        const auto original = backend->capture(window);
        const auto restore = qScopeGuard([&] { backend->restore(original, window); });
        const auto count = GetKeyboardLayoutList(0, nullptr);
        if (count < 2) QSKIP("Needs two installed keyboard layouts.");
        QVector<HKL> layouts(count);
        QCOMPARE(GetKeyboardLayoutList(count, layouts.data()), count);
        qInfo() << "Installed keyboard layouts tested:" << count;
        for (const auto layout : layouts) {
            QVERIFY(ActivateKeyboardLayout(layout, 0));
            QCOMPARE(GetKeyboardLayout(0), layout);
            const auto saved = backend->capture(window);
            backend->restore(original, window);
            backend->restore(saved, window);
            QCOMPARE(GetKeyboardLayout(0), layout);
        }
#endif
    }
    void inputProcessorModeFollowsTabScope() {
#ifdef Q_OS_WIN
        Editors editors;
        QTRY_VERIFY(editors.view());
        QVERIFY(QTest::qWaitForWindowActive(editors.view()));
        QVERIFY(editors.select(editors.first));

        TsfTestSession tsf;
        QVERIFY(tsf.open());
        TF_INPUTPROCESSORPROFILE originalProfile{};
        const bool hadOriginalProfile = tsf.activeProfile(originalProfile);
        const auto profileRestore = qScopeGuard([&] {
            if (hadOriginalProfile) tsf.activate(originalProfile);
        });
        const auto windowHandle = reinterpret_cast<HWND>(editors.view()->winId());
        const auto context = ImmGetContext(windowHandle);
        QVERIFY(context);
        const auto releaseContext = qScopeGuard([&] { ImmReleaseContext(windowHandle, context); });
        DWORD originalConversion = 0;
        DWORD originalSentence = 0;
        QVERIFY(ImmGetConversionStatus(context, &originalConversion, &originalSentence));
        const auto originalRestore = qScopeGuard([&] {
            ImmSetConversionStatus(context, originalConversion, originalSentence);
        });
        bool foundWritableProcessor = false;
        DWORD testedConversion = originalConversion;
        DWORD testedSentence = originalSentence;
        const auto candidates = tsf.inputProcessors();
        for (const auto& candidate : candidates) {
            if (!tsf.activate(candidate)) continue;
            QCoreApplication::processEvents();
            DWORD probeConversion = 0;
            DWORD probeSentence = 0;
            if (!ImmGetConversionStatus(context, &probeConversion, &probeSentence)) continue;
            if (ImmSetConversionStatus(
                    context, probeConversion & ~DWORD(IME_CMODE_NATIVE), probeSentence)
                && ImmSetConversionStatus(
                    context, probeConversion | DWORD(IME_CMODE_NATIVE), probeSentence)) {
                foundWritableProcessor = true;
                testedConversion = probeConversion;
                testedSentence = probeSentence;
                break;
            }
        }
        if (!foundWritableProcessor) QSKIP("Needs an installed input method whose conversion mode can be set.");
        const auto alpha = testedConversion & ~DWORD(IME_CMODE_NATIVE);
        const auto native = testedConversion | DWORD(IME_CMODE_NATIVE);
        QVERIFY(ImmSetConversionStatus(context, alpha, testedSentence));

        QVERIFY(editors.select(editors.second));
        QVERIFY(ImmSetConversionStatus(context, native, testedSentence));

        QVERIFY(editors.select(editors.first));
        DWORD restoredConversion = 0;
        DWORD restoredSentence = 0;
        QTRY_VERIFY(ImmGetConversionStatus(context, &restoredConversion, &restoredSentence)
            && restoredConversion == alpha);

        QVERIFY(editors.select(editors.second));
        QTRY_VERIFY(ImmGetConversionStatus(context, &restoredConversion, &restoredSentence)
            && restoredConversion == native);
#endif
    }
};
WINDOW_SYSTEM_TEST_MAIN(InputMethodNativeTest, "input-method-native", Gui)
#include "input_method_native_test.moc"
