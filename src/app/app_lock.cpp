#include "app_lock.hpp"

#include "common/argon2.hpp"
#include "common/secret_store.hpp"
#include "common/session_lock.hpp"
#include "common/system_verification.hpp"

#include <window_system/settings_registry.hpp>
#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QEvent>
#include <QGuiApplication>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSGSimpleRectNode>
#include <algorithm>
#include <openssl/crypto.h>
#include <openssl/rand.h>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

const auto category = u"lock"_s;
const auto afterMinutes = u"app.lock.afterMinutes"_s;
const auto withScreen = u"app.lock.withScreen"_s;
const auto onStart = u"app.lock.onStart"_s;
const auto secretName = u"app-lock"_s;
const auto questionName = u"AppLockQuestion"_s;
const auto coverName = u"AppLockCover"_s;
constexpr int saltSize = 16;

// The salt is its start, or is made up when there is none. The memory and
// passes are the least that OWASP recommends for Argon2id.
QByteArray hashed(const QString& password, QByteArray salt = {})
{
    if (salt.isEmpty()) {
        salt.resize(saltSize);
        if (RAND_bytes(reinterpret_cast<unsigned char*>(salt.data()), saltSize) != 1)
            return {};
    }
    QByteArray key(32, Qt::Uninitialized);
    const std::span bytes(reinterpret_cast<unsigned char*>(key.data()), key.size());
    return argon2("Argon2id", password.toUtf8(), salt, 19 * 1024, 2, 1, bytes) ? salt + key : QByteArray();
}

// Over all that is in a window.
class Cover final : public QQuickItem {
public:
    Cover(QQuickItem* parent, const QColor& color) : QQuickItem(parent), color_(color)
    {
        setObjectName(coverName);
        setFlag(ItemHasContents);
        setZ(1e6);
        const auto fill = [this, parent] { setSize(parent->size()); };
        connect(parent, &QQuickItem::widthChanged, this, fill);
        connect(parent, &QQuickItem::heightChanged, this, fill);
        fill();
    }

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData*) override
    {
        auto* node = old ? static_cast<QSGSimpleRectNode*>(old) : new QSGSimpleRectNode;
        node->setRect(boundingRect());
        node->setColor(color_);
        return node;
    }

private:
    QColor color_;
};

// Null unless it is one of the workspace.
WindowId windowIdOf(const QWindow& window) { return window.property("windowId").toUuid(); }

bool isInput(QEvent::Type type)
{
    switch (type) {
    case QEvent::KeyPress:
    case QEvent::KeyRelease:
    case QEvent::ShortcutOverride:
    case QEvent::InputMethod:
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseMove:
    case QEvent::Wheel:
    case QEvent::NativeGesture:
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
    case QEvent::TabletPress:
    case QEvent::TabletMove:
    case QEvent::TabletRelease:
    case QEvent::DragEnter:
    case QEvent::DragMove:
    case QEvent::Drop:
        return true;
    default:
        return false;
    }
}

} // namespace

void AppLock::declareSettings(SettingsRegistry& settings)
{
    settings.addCategory({.id = category, .title = QCoreApplication::translate("Muxora", "Lock"), .symbol = u"lock"_s});
    settings.add({.category = category,
                  .id = afterMinutes,
                  .title = QCoreApplication::translate("Muxora", "Lock Muxora when it is not used for"),
                  .description = QCoreApplication::translate("Muxora", "Connections and programs go on, but nothing can be seen or done until it is unlocked. That keeps out people at this computer, not other programs that run as you. 0: never."),
                  .kind = SettingDefinition::Kind::Integer,
                  .defaultValue = 0,
                  .minimum = 0,
                  .maximum = 24 * 60,
                  .suffix = QCoreApplication::translate("Muxora", " min")});
    settings.add({.category = category,
                  .id = withScreen,
                  .title = QCoreApplication::translate("Muxora", "Lock Muxora together with the screen"),
                  .defaultValue = false});
    settings.add({.category = category,
                  .id = onStart,
                  .title = QCoreApplication::translate("Muxora", "Start locked"),
                  .defaultValue = false});
}

AppLock::AppLock(WindowManager& windows, std::unique_ptr<SecretStore> secrets, std::unique_ptr<SystemVerification> system, QObject* parent,
                 std::chrono::milliseconds minute)
    : QObject(parent), windows_(windows), secrets_(std::move(secrets)), system_(std::move(system)), minute_(minute)
{
    idle_.setSingleShot(true);
    connect(&idle_, &QTimer::timeout, this, [this] {
        // Not started again at each movement of the mouse.
        if (const auto left = idle_.intervalAsDuration() - used_.durationElapsed(); left > std::chrono::milliseconds(0))
            idle_.start(std::chrono::ceil<std::chrono::milliseconds>(left));
        else
            lock();
    });
    windows_.commands().add({.id = u"app.lock"_s,
                             .title = QCoreApplication::translate("Muxora", "Lock Muxora"),
                             .category = u"file"_s,
                             .execute = [this](const CommandContext&) {
                                 if (!lock())
                                     askForPassword([this] { lock(); });
                                 return true;
                             },
                             .menuPath = {u"file"_s},
                             .menuOrder = 95});
    const auto canChoose = [this] { return !system_->isAvailable(); };
    windows_.settings().addAction({.category = category,
                                   .id = u"app.lock.password"_s,
                                   .title = QCoreApplication::translate("Muxora", "Password"),
                                   .description = [this, canChoose] {
                                       if (!canChoose())
                                           return QCoreApplication::translate("Muxora", "Not needed: Windows Hello unlocks Muxora.");
                                       return password().isEmpty() ? QCoreApplication::translate("Muxora", "Windows Hello is not set up on this computer, so Muxora can only be locked with a password.")
                                                                   : QCoreApplication::translate("Muxora", "Unlocks Muxora, as Windows Hello is not set up on this computer.");
                                   },
                                   .button = QCoreApplication::translate("Muxora", "Set…"),
                                   .run = [this] { askForPassword({}); },
                                   .enabled = canChoose});
    connect(&windows_.settings(), &SettingsRegistry::changed, this, [this](const QStringList& ids) {
        if (ids.contains(afterMinutes) || ids.contains(withScreen))
            follow();
    });
    follow();
}

AppLock::~AppLock() = default;

void AppLock::follow()
{
    const auto time = minute_ * windows_.settings().value(afterMinutes).toInt();
    const bool watches = !locked_ && time > std::chrono::milliseconds(0);
    qApp->removeEventFilter(this);
    if (watches || locked_)
        qApp->installEventFilter(this); // As the last one it is the first to be asked.
    if (watches) {
        used_.start();
        idle_.start(time);
    } else {
        idle_.stop();
    }
    if (!followsScreen_ && windows_.settings().value(withScreen).toBool())
        followsScreen_ = callWhenLocked([self = QPointer(this)] {
            if (self && self->windows_.settings().value(withScreen).toBool())
                self->lock();
        });
}

void AppLock::started()
{
    if (windows_.settings().value(onStart).toBool())
        lock();
}

bool AppLock::lock()
{
    if (locked_)
        return true;
    password_ = password();
    if (password_.isEmpty() && !system_->isAvailable())
        return false;
    locked_ = true;
    error_.clear();
    follow();
    for (QWindow* window : QGuiApplication::topLevelWindows()) {
        if (window->isVisible())
            conceal(*window);
    }
    emit changed(true);
    askAnew();
    return true;
}

void AppLock::unlock()
{
    locked_ = false;
    follow();
    for (const auto& [window, title] : std::exchange(titles_, {}).asKeyValueRange()) {
        disconnect(window, nullptr, this, nullptr);
        window->setTitle(title);
        if (auto* quick = qobject_cast<QQuickWindow*>(window)) {
            quick->contentItem()->setOpacity(1);
            delete quick->contentItem()->findChild<QQuickItem*>(coverName, Qt::FindDirectChildrenOnly);
        }
    }
    emit changed(false);
    for (const auto& function : std::exchange(waiting_, {}))
        function();
}

void AppLock::whenUnlocked(std::function<void()> function)
{
    if (locked_)
        waiting_ << std::move(function);
    else
        function();
}

SystemNotification AppLock::shown(const SystemNotification& notice) const
{
    if (!locked_)
        return notice;
    return {QCoreApplication::translate("Muxora", "Muxora is locked"), QCoreApplication::translate("Muxora", "Something has happened. Unlock Muxora to see it."), notice.window, notice.pane};
}

void AppLock::conceal(QWindow& window)
{
    if (titles_.contains(&window))
        return;
    titles_.insert(&window, window.title());
    const QString instead = QCoreApplication::translate("Muxora", "Muxora is locked");
    window.setTitle(instead);
    connect(&window, &QWindow::windowTitleChanged, this, [this, &window, instead](const QString& title) {
        if (title == instead)
            return;
        titles_[&window] = title;
        window.setTitle(instead);
    });
    connect(&window, &QObject::destroyed, this, [this, &window] { titles_.remove(&window); });
    auto* quick = qobject_cast<QQuickWindow*>(&window);
    if (!quick)
        return;
    // A window of the workspace may let through what is behind it where it has
    // no content, so it gets a cover. Menus and dialogs have a shape of their
    // own, which a cover would not have.
    if (windowIdOf(window).isNull())
        quick->contentItem()->setOpacity(0);
    else
        (new Cover(quick->contentItem(), windows_.interfaceTheme().headerBackground))->setParent(quick->contentItem());
}

// Also what comes out of it, such as the menu of its field.
bool AppLock::isQuestion(const QWindow* window) const
{
    while (window && window->objectName() != questionName)
        window = window->transientParent();
    return window;
}

void AppLock::askAnew()
{
    if (question_ != 0)
        windows_.closeDialog(question_); // And so asks again.
    else
        QMetaObject::invokeMethod(this, &AppLock::ask, Qt::QueuedConnection);
}

void AppLock::ask()
{
    // While the user does something else it waits until they turn to a window.
    QWindow* over = QGuiApplication::focusWindow();
    if (!locked_ || verifying_ || question_ != 0 || !over || isQuestion(over))
        return;
    while (over->transientParent())
        over = over->transientParent();
    over_ = over;
    const bool typed = !password_.isEmpty() && !system_->isAvailable();
    DialogRequest request;
    request.name = questionName;
    request.title = QCoreApplication::translate("Muxora", "Muxora is locked");
    request.text = QCoreApplication::translate("Muxora", "Connections and programs go on.");
    request.acceptText = QCoreApplication::translate("Muxora", "Unlock");
    request.required = true;
    if (typed) {
        request.fields << DialogField{.id = u"password"_s, .label = QCoreApplication::translate("Muxora", "Password"), .kind = DialogField::Kind::Password};
        request.acceptable = [](const QVariantMap& values) { return !values[u"password"_s].toString().isEmpty(); };
    }
    request.note = [error = error_](const QVariantMap&) { return error; };
    request.accepted = [this, typed](const QVariantMap& values) {
        error_.clear();
        if (typed) {
            const QByteArray given = hashed(values[u"password"_s].toString(), password_.first(saltSize));
            if (given.size() == password_.size() && CRYPTO_memcmp(given.constData(), password_.constData(), given.size()) == 0)
                unlock();
            else
                error_ = QCoreApplication::translate("Muxora", "The password is wrong.");
        } else if (over_) {
            verifying_ = true;
            system_->verify(*over_, QCoreApplication::translate("Muxora", "Unlock Muxora"), [self = QPointer(this)](bool verified, const QString& error) {
                if (!self)
                    return;
                self->verifying_ = false;
                self->error_ = error;
                if (verified)
                    self->unlock();
                else
                    self->askAnew();
            });
        }
    };
    request.finished = [self = QPointer(this)] {
        if (!self) // The program ends.
            return;
        self->question_ = 0;
        self->askAnew();
    };
    question_ = windows_.openDialog(windowIdOf(*over), std::move(request));
}

bool AppLock::eventFilter(QObject* watched, QEvent* event)
{
    if (!watched->isWindowType())
        return false;
    auto* window = static_cast<QWindow*>(watched);
    if (isInput(event->type()))
        used_.start();
    if (!locked_ || isQuestion(window))
        return false;
    switch (event->type()) {
    case QEvent::Show:
        conceal(*window);
        if (window->modality() != Qt::NonModal)
            askAnew(); // That one would keep the question from taking input.
        return false;
    case QEvent::FocusIn:
        if (window != over_ || question_ == 0)
            askAnew();
        else if (QWindow* question = questionWindow())
            question->requestActivate();
        return false;
    case QEvent::Close:
        if (qGuiApp->isSavingSession()) // The system ends.
            return false;
        event->ignore();
        return true;
    default:
        return isInput(event->type());
    }
}

QWindow* AppLock::questionWindow() const
{
    const auto windows = QGuiApplication::topLevelWindows();
    const auto found = std::ranges::find(windows, questionName, &QWindow::objectName);
    return found == windows.cend() ? nullptr : *found;
}

QByteArray AppLock::password() const
{
    QString error;
    const QByteArray secret = QByteArray::fromBase64(secrets_->read(secretName, &error).value_or(QString()).toLatin1());
    return secret.size() > saltSize ? secret : QByteArray();
}

void AppLock::askForPassword(const std::function<void()>& then)
{
    const auto text = [](const QVariantMap& values, const QString& field) { return values[field].toString(); };
    const auto first = u"password"_s;
    const auto second = u"again"_s;
    windows_.openDialog(windows_.context().window, {
        .name = u"AppLockPassword"_s,
        .title = QCoreApplication::translate("Muxora", "Password that unlocks Muxora"),
        .text = QCoreApplication::translate("Muxora", "Windows Hello is not set up on this computer. Who forgets the password can only end Muxora, and set another one."),
        .fields = {{.id = first, .label = QCoreApplication::translate("Muxora", "Password"), .kind = DialogField::Kind::Password},
                   {.id = second, .label = QCoreApplication::translate("Muxora", "Once more"), .kind = DialogField::Kind::Password}},
        .acceptText = then ? QCoreApplication::translate("Muxora", "Set and lock") : QCoreApplication::translate("Muxora", "Set"),
        .acceptable = [text, first, second](const QVariantMap& values) { return !text(values, first).isEmpty() && !text(values, second).isEmpty(); },
        .problem = [text, first, second](const QVariantMap& values) {
            return text(values, second).isEmpty() || text(values, first) == text(values, second) ? QString() : QCoreApplication::translate("Muxora", "They are not the same.");
        },
        .accepted = [this, text, first, then](const QVariantMap& values) {
            QString error;
            const QByteArray secret = hashed(text(values, first));
            if (secret.isEmpty() || !secrets_->write(secretName, QString::fromLatin1(secret.toBase64()), &error))
                return windows_.setStatus(windows_.context().window, QCoreApplication::translate("Muxora", "The password could not be saved. %1").arg(error));
            windows_.settings().refreshActions();
            if (then)
                then();
        },
    });
}

} // namespace muxora
