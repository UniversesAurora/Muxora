// SPDX-License-Identifier: MIT
#pragma once

#include <window_system/dialog_request.hpp>
#include <QHash>
#include <QPointer>
#include <QVariantList>
#include <qqmlintegration.h>

class QQuickItem;
class QQuickWindow;
class QWindow;

namespace window_system::quick {

// One dialog in its own window over its owner, which turns pale meanwhile.
// Enter accepts (Ctrl+Enter in several lines of text), Esc cancels. It
// deletes itself once closed.
class DialogWindow final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by the Quick workspace")
    Q_PROPERTY(QString title READ title CONSTANT)
    Q_PROPERTY(QString text READ text CONSTANT)
    Q_PROPERTY(bool textVisible READ textVisible NOTIFY valuesChanged)
    Q_PROPERTY(QVariantList textActions READ textActions CONSTANT)
    // Whether it only asks something, with at most a few words to type.
    Q_PROPERTY(bool question READ question CONSTANT)
    Q_PROPERTY(bool resizable READ resizable CONSTANT)
    Q_PROPERTY(bool enterAccepts READ enterAccepts CONSTANT)
    Q_PROPERTY(bool destructive READ destructive NOTIFY valuesChanged)
    // {id, label, kind ("text", "password", "lines", "integer", "check",
    // "choice", "keys", "info"), value, minimum, maximum, suffix, emptyText, choices, readOnly}
    Q_PROPERTY(QVariantList fields READ fields CONSTANT)
    // Current values and action button labels by field ID.
    Q_PROPERTY(QVariantMap values READ values NOTIFY valuesChanged)
    Q_PROPERTY(QVariantMap actionTexts READ actionTexts NOTIFY valuesChanged)
    // The IDs of those that are there now.
    Q_PROPERTY(QStringList shown READ shown NOTIFY shownChanged)
    Q_PROPERTY(bool acceptable READ acceptable NOTIFY valuesChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY valuesChanged)
    Q_PROPERTY(QString note READ note NOTIFY valuesChanged)
    Q_PROPERTY(QString acceptText READ acceptText CONSTANT)
    Q_PROPERTY(QString discardText READ discardText CONSTANT)
    Q_PROPERTY(bool discardDestructive READ discardDestructive CONSTANT)
    Q_PROPERTY(QString cancelText READ cancelText CONSTANT)
    Q_PROPERTY(bool cancellable READ cancellable CONSTANT)
public:
    DialogWindow(QWindow* owner, DialogRequest request, std::function<void()> finished, QObject* parent);
    ~DialogWindow() override;

    QString title() const { return request_.title; }
    QString text() const { return request_.text; }
    bool textVisible() const { return !request_.text.isEmpty() && (!request_.textShown || request_.textShown(values_)); }
    QVariantList textActions() const { return textActions_; }
    bool question() const;
    bool resizable() const;
    bool enterAccepts() const { return !request_.unexpected; }
    bool destructive() const;
    QVariantList fields() const { return fields_; }
    QVariantMap values() const { return values_; }
    QVariantMap actionTexts() const { return actionTexts_; }
    QStringList shown() const { return shown_; }
    bool acceptable() const;
    QString problem() const;
    QString note() const;
    QString acceptText() const;
    QString discardText() const { return request_.discardText; }
    bool discardDestructive() const { return request_.discardDestructive; }
    QString cancelText() const;
    bool cancellable() const { return request_.cancellable && !request_.required; }
    Q_INVOKABLE void setValue(const QString& id, const QVariant& value);
    Q_INVOKABLE void triggerAction(const QString& id);
    Q_INVOKABLE void runAction(const QString& id);
    Q_INVOKABLE void accept();
    Q_INVOKABLE void discard();
    Q_INVOKABLE void reject();
    void updateField(const QString& id, const QVariant& value, const std::optional<QString>& actionText);
    void show();
    void raise();
    // Ends it because the workspace goes away, perhaps by what accepting did.
    void abandon();

signals:
    void valuesChanged();
    void shownChanged();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    enum class Result { Rejected, Accepted, Discarded };
    void finish(Result result);
    QStringList fieldsToShow() const;
    void clearHiddenFocus();
    void fitHeight();
    void tellFinished();
    DialogRequest request_;
    std::function<void()> finished_;
    QVariantList fields_;
    QVariantList textActions_;
    QVariantMap values_;
    QVariantMap actionTexts_;
    QStringList shown_;
    int contentHeight_ = 0; // that the window has room for
    QPointer<QQuickWindow> window_;
    QQuickItem* content_ = nullptr;
    QPointer<QQuickItem> shade_; // in the owner
    bool done_ = false;
    // While the host is told something, it may end the workspace: the dialog
    // whose code still runs goes later.
    class Telling;
    int telling_ = 0;
    bool abandoned_ = false;
};

// The Quick workspace's dialogs, over its windows.
class QuickDialogs final : public DialogPresenter {
public:
    QuickDialogs(QObject* owner, std::function<QWindow*(WindowId)> windows);
    ~QuickDialogs() override;
    void open(quint64 id, WindowId window, DialogRequest request, std::function<void()> finished) override;
    void close(quint64 id) override;
    void raise(quint64 id) override;
    void updateField(quint64 id, const QString& field, const QVariant& value,
                     const std::optional<QString>& actionText) override;

private:
    QObject* owner_;
    std::function<QWindow*(WindowId)> windows_;
    QHash<quint64, QPointer<DialogWindow>> dialogs_;
};

} // namespace window_system::quick
