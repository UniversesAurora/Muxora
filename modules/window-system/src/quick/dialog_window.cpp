// SPDX-License-Identifier: MIT
#include "dialog_window.hpp"
#include "floating_window.hpp"
#include "key_sequence_capture.hpp"
#include "qml_scene_component.hpp"
#include <window_system/ui_scale.hpp>
#include <QCoreApplication>
#include <QKeyEvent>
#include <QQmlComponent>
#include <QQuickItem>
#include <QQuickWindow>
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
    static const char* kinds[] = {"text", "password", "lines", "integer", "check", "choice", "keys", "info"};
    for (const auto& field : std::as_const(request_.fields)) {
        QVariantList choices;
        for (const auto& [label, value] : field.choices) choices.append(QVariantMap{{"label", label}, {"value", value}});
        fields_.append(QVariantMap{{"id", field.id}, {"label", QString(field.label).remove(QLatin1Char('&'))},
            {"detail", field.detail}, {"kind", kinds[int(field.kind)]}, {"value", field.value},
            {"minimum", field.minimum}, {"maximum", field.maximum}, {"suffix", field.suffix},
            {"emptyText", field.emptyText}, {"choices", choices}, {"readOnly", field.readOnly}});
        values_.insert(field.id, field.value);
        if (!field.actionText.isEmpty()) actionTexts_.insert(field.id, field.actionText);
    }
    for (const auto& action : std::as_const(request_.textActions))
        textActions_.append(QVariantMap{{"id", action.id}, {"text", action.text}});
    shown_ = fieldsToShow();
    const auto [window, content] = createFloatingWindow(this, owner, SceneComponent::Dialog, {{"dialog", QVariant::fromValue(this)}});
    window_ = window;
    content_ = content;
    window->setObjectName(request_.name);
    window->setTitle(request_.title);
    window->setModality(request_.required ? Qt::ApplicationModal : Qt::WindowModal);
    // As large as the content needs, at least the requested size, centred on
    // the owner within its screen.
    // The window is larger than the card by the room for its shadow.
    const int room = qCeil(content_->property("room").toReal());
    const QMargins around(room, room, room, room);
    // A question has the width of all others.
    const QSize minimum = question() ? QSize(0, 0) : QSize(uiPixels(request_.minimumSize.width()), uiPixels(request_.minimumSize.height())).grownBy(around);
    const QSize size(std::max(minimum.width(), qCeil(content_->implicitWidth())), std::max(minimum.height(), qCeil(content_->implicitHeight())));
    const QRect geometry = placeOver(owner, size.shrunkBy(around)).marginsAdded(around);
    window->setGeometry(geometry);
    window->setMinimumSize(geometry.size().boundedTo(QSize(qCeil(content_->implicitWidth()), qCeil(content_->implicitHeight()))));
    content_->setSize(geometry.size());
    contentHeight_ = qCeil(content_->implicitHeight());
    if (request_.textShown || std::any_of(request_.fields.begin(), request_.fields.end(), [](const auto& field) { return bool(field.shown); }))
        connect(content_, &QQuickItem::implicitHeightChanged, this, &DialogWindow::fitHeight);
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

class DialogWindow::Telling {
public:
    explicit Telling(DialogWindow& dialog) : dialog_(dialog) { ++dialog_.telling_; }
    ~Telling()
    {
        if (--dialog_.telling_ > 0 || !dialog_.abandoned_) return;
        dialog_.tellFinished(); // Not later: the program may be ending.
        dialog_.deleteLater();
    }
    Q_DISABLE_COPY_MOVE(Telling)

private:
    DialogWindow& dialog_;
};

DialogWindow::~DialogWindow()
{
    // The view goes while the dialog it reads is still whole.
    delete window_.data();
    if (shade_) shade_->setProperty("open", false);
    tellFinished();
}

void DialogWindow::tellFinished()
{
    if (const auto finished = std::exchange(finished_, nullptr)) finished();
}

void DialogWindow::abandon()
{
    if (telling_ == 0) {
        delete this;
        return;
    }
    setParent(nullptr);
    done_ = abandoned_ = true;
    if (window_) window_->hide();
    if (shade_) shade_->setProperty("open", false);
}

bool DialogWindow::question() const
{
    // More than this needs the width of a sheet, or room to say what is wrong.
    return enterAccepts() && !request_.problem && request_.textActions.isEmpty() && request_.minimumSize.isEmpty()
        && request_.text.size() <= 300 && request_.fields.size() <= 2
        && std::all_of(request_.fields.begin(), request_.fields.end(), [](const auto& field) {
               return field.actionText.isEmpty() && !field.action
                   && (field.kind == DialogField::Kind::Text || field.kind == DialogField::Kind::Password || field.kind == DialogField::Kind::Check);
           });
}

bool DialogWindow::resizable() const
{
    return std::any_of(request_.fields.begin(), request_.fields.end(), [](const auto& field) { return field.kind == DialogField::Kind::Lines; });
}

bool DialogWindow::destructive() const { return request_.destructive || (request_.destructiveWhen && request_.destructiveWhen(values_)); }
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
    if (done_ || !values_.contains(id) || values_.value(id) == value) return;
    const Telling telling(*this);
    values_.insert(id, value);
    if (auto shown = fieldsToShow(); shown != shown_) {
        shown_ = std::move(shown);
        emit shownChanged();
    }
    emit valuesChanged();
    clearHiddenFocus();
    if (request_.changed && !done_) request_.changed(id, values_);
}

void DialogWindow::triggerAction(const QString& id)
{
    if (done_) return;
    const Telling telling(*this);
    const auto field = std::ranges::find(request_.fields, id, &DialogField::id);
    if (field != request_.fields.end() && field->action) field->action(values_);
}

void DialogWindow::runAction(const QString& id)
{
    if (done_) return;
    const Telling telling(*this);
    const auto action = std::ranges::find(request_.textActions, id, &DialogAction::id);
    if (action == request_.textActions.end() || !action->action) return;
    action->action(values_);
    if (done_) return;
    if (auto shown = fieldsToShow(); shown != shown_) {
        shown_ = std::move(shown);
        emit shownChanged();
    }
    emit valuesChanged();
    clearHiddenFocus();
}

void DialogWindow::updateField(const QString& id, const QVariant& value, const std::optional<QString>& actionText)
{
    if (done_ || !values_.contains(id)) return;
    const Telling telling(*this);
    bool changed = false;
    if (value.isValid() && values_.value(id) != value) {
        values_.insert(id, value);
        changed = true;
    }
    if (actionText && actionTexts_.value(id).toString() != *actionText) {
        if (actionText->isEmpty()) actionTexts_.remove(id);
        else actionTexts_.insert(id, *actionText);
        changed = true;
    }
    if (!changed) return;
    if (auto shown = fieldsToShow(); shown != shown_) {
        shown_ = std::move(shown);
        emit shownChanged();
    }
    emit valuesChanged();
    clearHiddenFocus();
}

QStringList DialogWindow::fieldsToShow() const
{
    QStringList shown;
    for (const auto& field : request_.fields) if (!field.shown || field.shown(values_)) shown << field.id;
    return shown;
}

void DialogWindow::clearHiddenFocus()
{
    if (const auto* focus = window_ ? window_->activeFocusItem() : nullptr; focus && !focus->isVisible() && content_)
        content_->forceActiveFocus();
}

// The top stays where it is, as far as the screen has room below.
void DialogWindow::fitHeight()
{
    const int more = qCeil(content_->implicitHeight()) - std::exchange(contentHeight_, qCeil(content_->implicitHeight()));
    if (!window_ || more == 0) return;
    const QRect available = window_->screen()->availableGeometry();
    QRect geometry = window_->geometry();
    geometry.setHeight(std::min(geometry.height() + more, available.height()));
    geometry.moveTop(std::max(available.top(), std::min(geometry.top(), available.bottom() + 1 - geometry.height())));
    window_->setMinimumHeight(std::min(contentHeight_, geometry.height()));
    window_->setGeometry(geometry);
    content_->setSize(geometry.size());
}

void DialogWindow::accept()
{
    const QPointer<QQuickItem> field = window_ ? window_->activeFocusItem() : nullptr;
    // A number being typed counts once its box gives up the focus.
    if (content_) content_->forceActiveFocus();
    if (acceptable()) return finish(Result::Accepted);
    emit valuesChanged(); // What it was judged by may have changed instead.
    if (field) field->forceActiveFocus(); // To go on typing.
}

void DialogWindow::discard() { finish(Result::Discarded); }
void DialogWindow::reject() { finish(Result::Rejected); }

void DialogWindow::raise()
{
    if (!window_) return;
    window_->raise();
    window_->requestActivate();
}

void DialogWindow::finish(Result result)
{
    if (done_) return;
    done_ = true;
    const Telling telling(*this);
    if (window_) window_->hide();
    if (shade_) shade_->setProperty("open", false);
    // The window is gone first, so what accepting does (a script that opens
    // or activates windows) is not undone by the owner taking focus back.
    // Hiding the window may have made the workspace go away.
    if (!abandoned_) {
        if (result == Result::Accepted && request_.accepted) request_.accepted(values_);
        else if (result == Result::Discarded && request_.discarded) request_.discarded();
    }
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
            if (focus && !focus->isVisible()) focus = nullptr;
            // Together with others it is a key to record.
            if (qobject_cast<KeySequenceCapture*>(focus) && (key->modifiers() & ~Qt::KeypadModifier)) return false;
            if (focus && focus->inherits("QQuickTextEdit") && !(key->modifiers() & Qt::ControlModifier)) return false;
            // A focused push button runs itself on plain Enter instead of accepting the dialog.
            if (focus && focus->inherits("QQuickButton") && !(key->modifiers() & ~Qt::KeypadModifier)) return false;
            if (enterAccepts()) accept();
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

void QuickDialogs::open(quint64 id, WindowId window, DialogRequest request, std::function<void()> finished)
{
    dialogs_.removeIf([](const auto& dialog) { return dialog->isNull(); });
    auto* dialog = new DialogWindow(windows_(window), std::move(request), std::move(finished), owner_);
    dialogs_.insert(id, dialog);
    dialog->show();
}

void QuickDialogs::close(quint64 id) { if (auto* dialog = dialogs_.value(id).data()) dialog->reject(); }
void QuickDialogs::raise(quint64 id) { if (auto* dialog = dialogs_.value(id).data()) dialog->raise(); }
void QuickDialogs::updateField(quint64 id, const QString& field, const QVariant& value, const std::optional<QString>& actionText)
{
    if (auto* dialog = dialogs_.value(id).data()) dialog->updateField(field, value, actionText);
}

} // namespace window_system::quick
