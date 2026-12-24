// SPDX-License-Identifier: MIT
#include "dialog_window.hpp"
#include "key_sequence_capture.hpp"
#include "qml_scene_component.hpp"
#include <window_system/ui_scale.hpp>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <algorithm>

namespace window_system::quick {

namespace {

// Lies over the owner while a dialog is open and fades with it.
QQuickItem* shadeOver(QWindow* owner)
{
    auto* window = qobject_cast<QQuickWindow*>(owner);
    if (!window) return nullptr;
    auto* shade = qobject_cast<QQuickItem*>(sceneComponent(SceneComponent::DialogShade)
        .createWithInitialProperties({{"parent", QVariant::fromValue(window->contentItem())}}));
    Q_ASSERT(shade);
    shade->setParent(window->contentItem());
    QObject::connect(shade, &QQuickItem::opacityChanged, shade, [shade] {
        if (shade->opacity() == 0 && !shade->property("open").toBool()) shade->deleteLater();
    });
    shade->setProperty("open", true);
    return shade;
}

// The list of a pop-up button leaves the focus with the button, and is the
// one that Enter and Esc are for.
bool listOpen(const QQuickItem* item)
{
    const auto* popup = item ? item->property("popup").value<QObject*>() : nullptr;
    return popup && popup->property("visible").toBool();
}

} // namespace

DialogWindow::DialogWindow(QWindow* owner, DialogRequest request, std::function<void()> finished, QObject* parent)
    : QObject(parent), request_(std::move(request)), finished_(std::move(finished))
{
    static const char* kinds[] = {"text", "password", "lines", "integer", "check", "choice", "keys"};
    for (const auto& field : std::as_const(request_.fields)) {
        QVariantList choices;
        for (const auto& [label, value] : field.choices) choices.append(QVariantMap{{"label", label}, {"value", value}});
        fields_.append(QVariantMap{{"id", field.id}, {"label", QString(field.label).remove(QLatin1Char('&'))},
            {"kind", kinds[int(field.kind)]}, {"value", field.value}, {"minimum", field.minimum}, {"maximum", field.maximum},
            {"suffix", field.suffix}, {"emptyText", field.emptyText}, {"choices", choices}, {"readOnly", field.readOnly}});
        values_.insert(field.id, field.value);
    }
    auto* window = new QQuickWindow;
    window->QObject::setParent(this); // Owned, not a native child window.
    window_ = window;
    window->setObjectName(request_.name);
    window->setTitle(request_.title);
    window->setFlags(Qt::Dialog | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    window->setTransientParent(owner);
    window->setModality(request_.required ? Qt::ApplicationModal : Qt::WindowModal);
    window->setColor(Qt::transparent);
    content_ = qobject_cast<QQuickItem*>(sceneComponent(SceneComponent::Dialog)
        .createWithInitialProperties({{"dialog", QVariant::fromValue(this)}}));
    Q_ASSERT(content_);
    QQmlEngine::setObjectOwnership(content_, QQmlEngine::CppOwnership);
    content_->setParent(window);
    content_->setParentItem(window->contentItem());
    connect(window->contentItem(), &QQuickItem::widthChanged, content_, [this, window] { content_->setWidth(window->width()); });
    connect(window->contentItem(), &QQuickItem::heightChanged, content_, [this, window] { content_->setHeight(window->height()); });
    arrangeItems(content_);
    // As large as the content needs, at least the requested size, centred on
    // the owner within its screen.
    // The window is larger than the card by the room for its shadow.
    const int room = qCeil(content_->property("room").toReal());
    const QMargins around(room, room, room, room);
    // A question has the width of all others.
    const QSize minimum = question() ? QSize(0, 0) : QSize(uiPixels(request_.minimumSize.width()), uiPixels(request_.minimumSize.height())).grownBy(around);
    QSize size(std::max(minimum.width(), qCeil(content_->implicitWidth())), std::max(minimum.height(), qCeil(content_->implicitHeight())));
    const QPoint anchor = owner ? owner->geometry().center() : QPoint();
    auto* screen = owner ? QGuiApplication::screenAt(anchor) : QGuiApplication::primaryScreen();
    if (!screen) screen = QGuiApplication::primaryScreen();
    const QRect available = screen ? screen->availableGeometry() : QRect(QPoint(), size);
    size = size.shrunkBy(around).boundedTo(available.size());
    QPoint position = (owner ? anchor : available.center()) - QPoint(size.width() / 2, size.height() / 2);
    position.setX(std::clamp(position.x(), available.left(), available.right() - size.width() + 1));
    position.setY(std::clamp(position.y(), available.top(), available.bottom() - size.height() + 1));
    const QRect geometry = QRect(position, size).marginsAdded(around);
    window->setGeometry(geometry);
    window->setMinimumSize(geometry.size().boundedTo(QSize(qCeil(content_->implicitWidth()), qCeil(content_->implicitHeight()))));
    content_->setSize(geometry.size());
    shade_ = shadeOver(owner);
    connect(window, &QWindow::visibleChanged, this, [this](bool visible) { if (!visible) reject(); });
    if (owner) connect(owner, &QObject::destroyed, this, &DialogWindow::reject);
    window->installEventFilter(this);
}

void DialogWindow::show()
{
    window_->show();
    raise();
}

DialogWindow::~DialogWindow()
{
    // The view goes while the dialog it reads is still whole.
    delete window_.data();
    if (shade_) shade_->setProperty("open", false);
    if (const auto finished = std::exchange(finished_, nullptr)) finished();
}

void DialogWindow::abandon()
{
    if (!finishing_) {
        delete this;
        return;
    }
    // A button of it still handles its click. finish() deletes it later.
    setParent(nullptr);
    if (const auto finished = std::exchange(finished_, nullptr)) finished();
}

bool DialogWindow::question() const
{
    // More than this needs the width of a sheet, or room to say what is wrong.
    return !request_.problem && request_.minimumSize.isEmpty() && request_.text.size() <= 300 && request_.fields.size() <= 2
        && std::all_of(request_.fields.begin(), request_.fields.end(), [](const auto& field) {
               return field.kind == DialogField::Kind::Text || field.kind == DialogField::Kind::Password || field.kind == DialogField::Kind::Check;
           });
}

bool DialogWindow::resizable() const
{
    return std::any_of(request_.fields.begin(), request_.fields.end(), [](const auto& field) { return field.kind == DialogField::Kind::Lines; });
}

bool DialogWindow::acceptable() const { return problem().isEmpty() && (!request_.acceptable || request_.acceptable(values_)); }
QString DialogWindow::problem() const { return request_.problem ? request_.problem(values_) : QString(); }
QString DialogWindow::note() const { return request_.note ? request_.note(values_) : QString(); }
QString DialogWindow::acceptText() const
{
    return request_.acceptText.isEmpty() ? QCoreApplication::translate("WindowSystem", "OK") : request_.acceptText;
}
QString DialogWindow::cancelText() const
{
    return request_.cancelText.isEmpty() ? QCoreApplication::translate("WindowSystem", "Cancel") : request_.cancelText;
}

void DialogWindow::setValue(const QString& id, const QVariant& value)
{
    if (!values_.contains(id) || values_.value(id) == value) return;
    values_.insert(id, value);
    emit valuesChanged();
}

void DialogWindow::accept()
{
    const QPointer<QQuickItem> field = window_ ? window_->activeFocusItem() : nullptr;
    // A number being typed counts once its box gives up the focus.
    if (content_) content_->forceActiveFocus();
    if (acceptable()) return finish(true);
    emit valuesChanged(); // What it was judged by may have changed instead.
    if (field) field->forceActiveFocus(); // To go on typing.
}

void DialogWindow::reject() { finish(false); }

void DialogWindow::raise()
{
    if (!window_) return;
    window_->raise();
    window_->requestActivate();
}

void DialogWindow::finish(bool accepted)
{
    if (done_) return;
    done_ = finishing_ = true;
    if (window_) window_->hide();
    if (shade_) shade_->setProperty("open", false);
    // The window is gone first, so what accepting does (a script that opens
    // or activates windows) is not undone by the owner taking focus back.
    // Without `finished_` hiding the window made the workspace go away.
    if (accepted && finished_ && request_.accepted) request_.accepted(values_);
    finishing_ = false;
    deleteLater();
}

bool DialogWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == window_ && event->type() == QEvent::Close && request_.required && !done_) {
        event->ignore();
        return true;
    }
    if (watched == window_ && event->type() == QEvent::KeyPress && !listOpen(window_->activeFocusItem())) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Escape && key->modifiers() == Qt::NoModifier) {
            if (request_.required) return true;
            if (request_.cancellable) reject(); else accept();
            return true;
        }
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            // Enter starts a new line in several lines of text; Ctrl+Enter accepts.
            auto* focus = window_->activeFocusItem();
            // Together with others it is a key to record.
            if (qobject_cast<KeySequenceCapture*>(focus) && (key->modifiers() & ~Qt::KeypadModifier)) return false;
            if (focus && focus->inherits("QQuickTextEdit") && !(key->modifiers() & Qt::ControlModifier)) return false;
            accept();
            return true;
        }
    }
    return QObject::eventFilter(watched, event);
}

QuickDialogs::QuickDialogs(QObject* owner, std::function<QWindow*(WindowId)> windows)
    : owner_(owner), windows_(std::move(windows))
{
}

QuickDialogs::~QuickDialogs()
{
    const auto dialogs = dialogs_;
    for (const auto& dialog : dialogs) if (dialog) dialog->abandon();
}

void QuickDialogs::open(quint64 id, WindowId window, const DialogRequest& request, std::function<void()> finished)
{
    auto* dialog = new DialogWindow(windows_(window), request, [this, id, finished = std::move(finished)] {
        dialogs_.remove(id);
        finished();
    }, owner_);
    dialogs_.insert(id, dialog);
    dialog->show();
}

void QuickDialogs::close(quint64 id) { if (auto* dialog = dialogs_.value(id).data()) dialog->reject(); }
void QuickDialogs::raise(quint64 id) { if (auto* dialog = dialogs_.value(id).data()) dialog->raise(); }

} // namespace window_system::quick
