#include "app_lock.hpp"
#include "page_items.hpp"

#include "common/system_verification.hpp"
#include "common/tests/memory_secrets.hpp"
#include "workspace_host/quick_placeholder.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/settings_registry.hpp>
#include <window_system/window_manager.hpp>

#include <QTest>

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;
using namespace muxora;
using namespace window_system;

namespace {

// What the user does when the system asks.
struct User {
    bool known = false; // Whether the system can tell who it is.
    std::function<void(bool verified, const QString& error)> asked;
};

class Verification final : public SystemVerification {
public:
    explicit Verification(User& user) : user_(user) {}
    [[nodiscard]] bool isAvailable() const override { return user_.known; }
    void verify(QWindow&, const QString&, std::function<void(bool, const QString&)> finished) override { user_.asked = std::move(finished); }

private:
    User& user_;
};

} // namespace

class AppLockTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        kept_ = {};
        user_ = {};
        windows_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*windows_);
        workspace_->setContentFactory(quickPlaceholderFactory(*windows_, QuickWorkspace::engine()));
        AppLock::declareSettings(windows_->settings());
        lock_ = std::make_unique<AppLock>(*windows_, std::make_unique<MemorySecrets>(kept_), std::make_unique<Verification>(user_), nullptr, 50ms);
        window_ = windows_->createWindow(WindowKind::Workbench, {u"Workbench"_s, QSize(900, 600)});
        windows_->addTab(window_, {.title = u"production"_s, .contentType = u"note"_s});
        QTRY_VERIFY(shown());
        shown()->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(shown()));
    }
    void cleanup()
    {
        lock_.reset();
        workspace_.reset();
        windows_.reset();
    }

    void showsNothingAndTakesNoInput()
    {
        int ran = 0;
        windows_->commands().add({.id = u"test.run"_s, .title = u"Run"_s, .shortcut = QKeySequence(Qt::Key_F6), .execute = [&](const CommandContext&) { return ++ran > 0; }});
        QTest::keyClick(shown(), Qt::Key_F6);
        QCOMPARE(ran, 1);
        QVERIFY(shown()->title().contains("production"_L1));
        QVERIFY(!isEmpty());

        user_.known = true;
        QVERIFY(lock_->lock());
        QTRY_VERIFY(question());
        QTest::keyClick(shown(), Qt::Key_F6);
        QCOMPARE(ran, 1);
        QVERIFY(!shown()->close());
        QCOMPARE(windows_->model().windows().size(), 1);
        QVERIFY(!shown()->title().contains("production"_L1));
        QVERIFY(isEmpty());
    }

    void theSystemUnlocksIt()
    {
        user_.known = true;
        QVERIFY(lock_->lock());
        QTRY_VERIFY(question());
        clickItem(itemNamed(question()->contentItem(), u"DialogAccept"_s));
        QVERIFY(user_.asked);
        std::exchange(user_.asked, {})(false, {}); // The user has canceled it.
        QVERIFY(lock_->isLocked());
        QTRY_VERIFY(question());
        clickItem(itemNamed(question()->contentItem(), u"DialogAccept"_s));
        QVERIFY(user_.asked);
        user_.asked(true, {});
        QVERIFY(!lock_->isLocked());
        QVERIFY(shown()->title().contains("production"_L1));
        QVERIFY(!isEmpty());
        QVERIFY(!question());
    }

    void asksForAPasswordWhereTheSystemCannotTell()
    {
        QVERIFY(!lock_->lock()); // Nobody could unlock it.
        QVERIFY(windows_->execute(u"app.lock"_s));
        QTRY_VERIFY(dialogNamed(u"AppLockPassword"_s));
        enter(u"AppLockPassword"_s, u"password"_s, u"open sesame"_s);
        enter(u"AppLockPassword"_s, u"again"_s, u"open sesame"_s);
        QTest::keyClick(dialogNamed(u"AppLockPassword"_s), Qt::Key_Return);
        QVERIFY(lock_->isLocked());

        QTRY_VERIFY(question());
        enter(u"AppLockQuestion"_s, u"password"_s, u"wrong"_s);
        QTest::keyClick(question(), Qt::Key_Return);
        QVERIFY(lock_->isLocked());
        QTRY_VERIFY(question());
        enter(u"AppLockQuestion"_s, u"password"_s, u"open sesame"_s);
        QTest::keyClick(question(), Qt::Key_Return);
        QVERIFY(!lock_->isLocked());
    }

    void locksWhenItIsNotUsed()
    {
        user_.known = true;
        QVERIFY(windows_->settings().setValue(u"app.lock.afterMinutes"_s, 1));
        QTRY_VERIFY(lock_->isLocked());
    }

    void waitsInFullAfterEachUse()
    {
        user_.known = true;
        QElapsedTimer used;
        std::chrono::nanoseconds unused{};
        connect(lock_.get(), &AppLock::changed, this, [&] { unused = used.durationElapsed(); });
        QVERIFY(windows_->settings().setValue(u"app.lock.afterMinutes"_s, 8)); // 400 ms here.
        for (int i = 0; i < 2 && !lock_->isLocked(); ++i) {
            QTest::qWait(250);
            used.start();
            QTest::keyClick(shown(), Qt::Key_F6);
        }
        QTRY_VERIFY(lock_->isLocked());
        QVERIFY(unused >= 390ms); // Timers may fire a little early.
    }

    // Such as the password that a server asks for when it connects again.
    void aQuestionOfAnotherKindWaitsUntilItIsUnlocked()
    {
        user_.known = true;
        QVERIFY(lock_->lock());
        QTRY_VERIFY(question());
        windows_->openDialog(window_, {.name = u"Other"_s, .title = u"Other"_s, .required = true});
        QTRY_VERIFY(dialogNamed(u"Other"_s));
        QTRY_VERIFY(question());
        clickItem(itemNamed(question()->contentItem(), u"DialogAccept"_s));
        QVERIFY(user_.asked);
        user_.asked(true, {});
        QVERIFY(!lock_->isLocked());
        clickItem(itemNamed(dialogNamed(u"Other"_s)->contentItem(), u"DialogAccept"_s));
        QTRY_VERIFY(!dialogNamed(u"Other"_s));
    }

    void tellsNothingAndWaitsWithWhatOthersWant()
    {
        const SystemNotification notice{u"production"_s, u"Done: make"_s, window_, {}};
        QCOMPARE(lock_->shown(notice).title, u"production"_s);
        user_.known = true;
        QVERIFY(lock_->lock());
        QVERIFY(!lock_->shown(notice).title.contains("production"_L1));
        QVERIFY(!lock_->shown(notice).text.contains("make"_L1));
        bool opened = false;
        lock_->whenUnlocked([&] { opened = true; });
        QVERIFY(!opened);
        QTRY_VERIFY(question());
        clickItem(itemNamed(question()->contentItem(), u"DialogAccept"_s));
        user_.asked(true, {});
        QVERIFY(opened);
    }

private:
    [[nodiscard]] QQuickWindow* shown() const { return workspace_->window(window_); }
    // Once it can be seen.
    [[nodiscard]] static QQuickWindow* question()
    {
        QQuickWindow* dialog = dialogNamed(u"AppLockQuestion"_s);
        for (const QQuickItem* item = dialog ? itemNamed(dialog->contentItem(), u"DialogAccept"_s) : nullptr; item; item = item->parentItem()) {
            if (item->opacity() == 0)
                return nullptr;
        }
        return dialog;
    }
    // A hidden desktop gives no picture of the window to look at.
    [[nodiscard]] bool isEmpty() const
    {
        const QQuickItem* cover = itemNamed(shown()->contentItem(), u"AppLockCover"_s);
        return cover && cover->size() == shown()->size();
    }
    static void enter(const QString& dialog, const QString& field, const QString& text)
    {
        QQuickItem* item = itemNamed(dialogNamed(dialog)->contentItem(), field);
        QVERIFY(item);
        clickItem(item);
        QTRY_VERIFY(item->hasActiveFocus());
        type(item->window(), text);
    }

    MemorySecrets::Kept kept_;
    User user_;
    std::unique_ptr<WindowManager> windows_;
    std::unique_ptr<QuickWorkspace> workspace_;
    std::unique_ptr<AppLock> lock_;
    WindowId window_;
};

QTEST_MAIN(AppLockTest)
#include "app_lock_test.moc"
