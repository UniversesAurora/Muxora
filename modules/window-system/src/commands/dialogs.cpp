// SPDX-License-Identifier: MIT
// Dialogs over windows: the manager's side; the presentation shows them.
#include "dialogs.hpp"
#include "../window_manager_p.hpp"

#include <QCoreApplication>

namespace window_system {

bool askForText(WindowManager& manager, WindowId window, const QString& name, const QString& title, const QString& label,
                const QString& text, std::function<bool()> applies, std::function<void(const QString&)> accepted)
{
    DialogRequest request;
    request.name = name;
    request.title = title;
    request.fields = {{QStringLiteral("text"), label, DialogField::Kind::Text, text}};
    request.applies = std::move(applies);
    request.accepted = [accepted = std::move(accepted)](const QVariantMap& values) { accepted(values.value(QStringLiteral("text")).toString()); };
    return manager.openDialog(window, std::move(request)) != 0;
}

DialogPresenter* WindowManager::dialogPresenter()
{
    return d->dialogPresenter;
}

quint64 WindowManager::openDialog(WindowId window, DialogRequest request)
{
    auto* presenter = dialogPresenter();
    if (!d->model.window(window) || !presenter) return 0;
    const auto id = ++d->nextDialog;
    d->openDialogs.insert(id, [this, window, applies = request.applies] { return d->model.window(window) && (!applies || applies()); });
    if (!d->watchingDialogs) {
        d->watchingDialogs = true;
        connect(this, &WindowManager::layoutChanged, this, [this] {
            QVector<quint64> ended;
            for (auto it = d->openDialogs.cbegin(); it != d->openDialogs.cend(); ++it) if (!it.value()()) ended.append(it.key());
            for (const auto dialog : std::as_const(ended)) closeDialog(dialog);
        });
    }
    const QPointer<WindowManager> self(this);
    auto finished = [self, id, finished = request.finished] {
        if (self) self->d->openDialogs.remove(id);
        if (finished) finished();
    };
    emit userAsked(request.title);
    presenter->open(id, window, std::move(request), std::move(finished));
    return id;
}

void WindowManager::closeDialog(quint64 dialog)
{
    if (d->openDialogs.contains(dialog)) if (auto* presenter = dialogPresenter()) presenter->close(dialog);
}

bool WindowManager::raiseDialog(quint64 dialog)
{
    if (!d->openDialogs.contains(dialog)) return false;
    if (auto* presenter = dialogPresenter()) presenter->raise(dialog);
    return true;
}

void WindowManager::setDialogField(quint64 dialog, const QString& field, const QVariant& value,
                                   const std::optional<QString>& actionText)
{
    if (!d->openDialogs.contains(dialog)) return;
    if (auto* presenter = dialogPresenter()) presenter->updateField(dialog, field, value, actionText);
}

} // namespace window_system
