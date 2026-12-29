// SPDX-License-Identifier: MIT
#pragma once

#include "commands/panel_rows.hpp"
#include <window_system/floating_panel.hpp>
#include <QObject>
#include <QPointer>
#include <QPointF>
#include <QVariantList>
#include <functional>
#include <qqmlintegration.h>

class QQuickItem;
class QQuickWindow;
class QWindow;

namespace window_system::quick {

// Where a panel comes out of its window.
struct PanelOrigin {
    QQuickItem* button = nullptr; // a ToolGroup
    qreal before = 0, after = 0; // to be left free at the sides of the window
};

// A field to type in and below it the rows that match, for the command
// palette, the window selector and other choices. It comes out of a strip of
// its owner and lies in that; without one it has a window over its owner.
// Up, Down, Page Up and Page Down move over the enabled rows; Enter or a click
// accepts, Esc or an outside press (when the options say so) dismisses. It
// deletes itself once closed.
class CommandPanel final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by the Quick workspace")
    Q_PROPERTY(QString title READ title CONSTANT)
    Q_PROPERTY(QString heading READ heading CONSTANT)
    Q_PROPERTY(QString placeholder READ placeholder CONSTANT)
    Q_PROPERTY(QString emptyText READ emptyText CONSTANT)
    Q_PROPERTY(QVariantList rows READ rows NOTIFY rowsChanged)
    Q_PROPERTY(int current READ current NOTIFY currentChanged)
public:
    struct Setup {
        QString name, title;
        QString heading; // above the rows, if the placeholder does not say it
        QString placeholder;
        QString emptyText; // where no row matches
        QString initial;
        std::function<QVector<PanelRow>(const QString& query)> rows;
        bool bestFirst = false; // Typing goes back to the first row.
        // Whether the chosen ID can be accepted now.
        std::function<bool(const QString& id)> acceptable;
        std::function<void(const QString& id)> accepted;
        std::function<void()> fallbackFocus;
    };
    CommandPanel(QWindow* owner, const FloatingPanelOptions& options, Setup setup, const PanelOrigin& origin = {});
    ~CommandPanel() override;
    // Fills it and gives it the keys. What the list asks the host for may
    // delete the window with everything in it, this too.
    void open();
    void refresh();

    QString title() const { return setup_.title; }
    QString heading() const { return setup_.heading; }
    QString placeholder() const { return setup_.placeholder; }
    QString emptyText() const { return setup_.emptyText; }
    QVariantList rows() const { return rowValues_; }
    int current() const { return current_; }
    [[nodiscard]] bool holdsFocus() const;
    [[nodiscard]] QQuickItem* focusBefore() const { return focusBefore_; }

    Q_INVOKABLE void search(const QString& query);
    Q_INVOKABLE void select(int index);
    Q_INVOKABLE void activate(int index);
    Q_INVOKABLE void accept();
    // It is back in its strip.
    Q_INVOKABLE void gone();

signals:
    void rowsChanged();
    void currentChanged();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void showWindow(QWindow* owner);
    void comeOutOf(const PanelOrigin& origin);
    void dismissOnPress(QWindow* target, QPointF global);
    bool covers(QPointF point) const;
    void takeFocus();
    void giveFocusBack();
    void leave();
    QString acceptableId(int index) const;
    void move(int step);
    void setCurrent(int index);
    void close();
    Setup setup_;
    FloatingPanelOptions options_;
    QString query_;
    QVector<PanelRow> rows_;
    QVariantList rowValues_;
    int current_ = -1;
    QPointer<QQuickWindow> window_; // that it lies in
    QPointer<QQuickItem> content_;
    QPointer<QQuickItem> focusBefore_; // where it lies in that of its owner
    bool ownsWindow_ = false;
    bool closing_ = false;
};

} // namespace window_system::quick
