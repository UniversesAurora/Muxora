// SPDX-License-Identifier: MIT
#pragma once

#include <QPointer>
#include <QQuickItem>
#include <qqmlintegration.h>

namespace window_system::quick {

// A panel that was put away and lies open over the content of its window. It
// comes out of its entry in the bar at the side and goes back into that, or
// into the place where it is pinned. What it looks like is in PeekView.qml.
class PeekItem final : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("")
    Q_PROPERTY(QString title READ title NOTIFY titleChanged FINAL)
    Q_PROPERTY(QString symbol READ symbol NOTIFY titleChanged FINAL)
    Q_PROPERTY(Way way READ way NOTIFY wayChanged FINAL)
    // In this item: its entry, or where it lands, and where it lies.
    Q_PROPERTY(QRectF entry READ entry NOTIFY placed FINAL)
    Q_PROPERTY(QRectF place READ place NOTIFY placed FINAL)
    Q_PROPERTY(QSizeF least MEMBER least_ CONSTANT FINAL)
    // It is moved there at once.
    Q_PROPERTY(bool leaps READ leaps NOTIFY placed FINAL)
public:
    enum Way { Waiting, Open, Folding, Landing };
    Q_ENUM(Way)

    PeekItem(QSizeF least, QQuickItem* parent);
    ~PeekItem() override;

    [[nodiscard]] QString title() const { return title_; }
    [[nodiscard]] QString symbol() const { return symbol_; }
    void setTitle(const QString& title, const QString& symbol);

    void setPage(QQuickItem* page);
    void park();
    // Null once another item has taken it.
    [[nodiscard]] QQuickItem* page() const;

    [[nodiscard]] Way way() const { return way_; }
    [[nodiscard]] QRectF entry() const { return entry_; }
    [[nodiscard]] QRectF place() const { return place_; }
    [[nodiscard]] bool leaps() const { return leaps_; }
    void setPlace(const QRectF& entry, const QRectF& place, bool leaps);
    void open();
    // Either ends with gone().
    void fold(const QRectF& entry);
    void land(const QRectF& where);
    void cancelResize() { emit resizeCanceled(); }

signals:
    void titleChanged();
    void wayChanged();
    void placed();

    // From the view, with places in the scene.
    void pinWanted();
    void closeWanted();
    void menuWanted(QRectF where);
    void dragged(QPointF at);
    void resized(QRectF place);
    void resizeFinished(bool keep);
    void resizeCanceled();
    void usualSizeWanted();
    void gone();

private slots:
    void fitPage();

private:
    void leave(Way way, const QRectF& where);

    QSizeF least_;
    QQuickItem* view_ = nullptr;
    QQuickItem* pagePlace_ = nullptr;
    QPointer<QQuickItem> page_;
    QString title_;
    QString symbol_;
    Way way_ = Waiting;
    QRectF entry_;
    QRectF place_;
    bool leaps_ = true;
};

} // namespace window_system::quick
