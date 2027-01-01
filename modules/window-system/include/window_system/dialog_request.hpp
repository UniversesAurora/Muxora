// SPDX-License-Identifier: MIT
#pragma once

#include <window_system/layout_model.hpp>
#include <QSize>
#include <QString>
#include <QVariantMap>
#include <QVector>
#include <functional>
#include <optional>

namespace window_system {

// One input of a dialog. Values are QString for text and int for numbers.
struct DialogField {
    // The value of a check box is a bool. Keys records a shortcut, whose
    // value is its portable text. Info shows a read-only value inside the card.
    enum class Kind { Text, Password, Lines, Integer, Check, Choice, Keys, Info };
    QString id;    // The key of its value; also its object name.
    QString label; // May hold a & mnemonic.
    Kind kind = Kind::Text;
    QVariant value;
    int minimum = 0, maximum = 0; // Integer
    QString suffix;               // Integer: a unit such as " px", only shown.
    QString emptyText;            // Integer: shown for the minimum, meaning none.
    // Choice: how each is called, and its value. Text: values that can be
    // picked instead of typing one.
    QVector<QPair<QString, QVariant>> choices = {};
    bool readOnly = false; // Lines: to read, select and copy.
    // Whether it is there with these values; always when unset. One that is
    // not keeps its value.
    std::function<bool(const QVariantMap& values)> shown = {};
    // Optional button beside the field (or above Lines), updated with
    // WindowManager::setDialogField().
    QString actionText = {};
    std::function<void(const QVariantMap& values)> action = {};
    // Secondary explanation shown below `label` in the card row.
    QString detail = {};
};

// One button shown beside `DialogRequest::text`, without closing the dialog.
struct DialogAction {
    QString id; // Also its object name.
    QString text;
    std::function<void(const QVariantMap& values)> action;
};

// A dialog over a window, shown by the presentation without blocking the
// caller (WindowManager::openDialog). It closes on accepting, on cancelling,
// on closing its window, or when it no longer applies.
struct DialogRequest {
    QString name;  // Object name, for tests and assistive tools.
    QString title;
    QString text;  // Plain text above the fields.
    // Below `text`, shown together with it while `textShown` (always when unset) holds.
    QVector<DialogAction> textActions;
    std::function<bool(const QVariantMap& values)> textShown;
    QVector<DialogField> fields;
    QString acceptText;  // Empty: OK.
    QString discardText; // Optional third action (e.g. "Don't save"); hidden when empty.
    QString cancelText;  // Empty: Cancel.
    bool destructive = false; // Accepting deletes something.
    bool discardDestructive = false; // The third action drops unsaved work.
    // Like `destructive`, when that depends on the current field values.
    std::function<bool(const QVariantMap& values)> destructiveWhen;
    bool cancellable = true; // False: only the accept button.
    // It has to be answered: nothing but accepting closes it, and until then
    // no window of the program takes input.
    bool required = false;
    // It comes while the user does something else: Enter, which may be meant
    // for that, accepts nothing.
    bool unexpected = false;
    QSize minimumSize;       // In logical pixels; empty to fit the content.
    // Whether the values can be accepted now; always when unset. Like
    // `problem` it only looks at them and must not change anything.
    std::function<bool(const QVariantMap& values)> acceptable;
    // What is wrong with them, shown beside the buttons. They cannot be
    // accepted until it is empty.
    std::function<QString(const QVariantMap& values)> problem;
    // Shown there without a problem: worth knowing before accepting.
    std::function<QString(const QVariantMap& values)> note;
    // Checked as the layout changes; the dialog closes once it returns false.
    std::function<bool()> applies;
    // Runs when the user edits a field; must not destroy the dialog.
    std::function<void(const QString& id, const QVariantMap& values)> changed;
    std::function<void(const QVariantMap& values)> accepted;
    // Runs when the user chooses the optional third action.
    std::function<void()> discarded;
    // Runs once the dialog has closed, accepted or not.
    std::function<void()> finished;
};

// Shows dialogs for a presentation. The manager assigns the IDs and keeps
// track of which are open; the presenter reports each one's end once.
class DialogPresenter {
public:
    virtual ~DialogPresenter() = default;
    // `finished` runs once when the dialog closes, after `accepted` if it was
    // accepted. It may run before open() returns.
    virtual void open(quint64 id, WindowId window, DialogRequest request, std::function<void()> finished) = 0;
    virtual void close(quint64 id) = 0;
    virtual void raise(quint64 id) = 0;
    virtual void updateField(quint64 /*id*/, const QString& /*field*/, const QVariant& /*value*/,
                             const std::optional<QString>& /*actionText*/) {}
};

} // namespace window_system
