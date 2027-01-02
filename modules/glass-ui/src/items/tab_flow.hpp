// SPDX-License-Identifier: MIT
#pragma once

#include "../layout/tab_layout.hpp"
#include "../motion/scroll_motion.hpp"
#include "../motion/tab_motion.hpp"
#include "../motion/ticker.hpp"
#include "tab_item.hpp"

#include <QPointer>
#include <QVariant>

#include <memory>
#include <vector>

class QQmlChangeSet;
class QQmlComponent;
class QQmlDelegateModel;

namespace glass_ui {

// The tabs of a bar, where they are and how they get there. It draws nothing
// itself: the tabs come from `delegate`, a TabItem.
class TabFlow : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_CLASSINFO("DefaultProperty", "delegate")
    Q_PROPERTY(QVariant model READ model WRITE setModel NOTIFY modelChanged FINAL)
    Q_PROPERTY(QQmlComponent* delegate READ delegate WRITE setDelegate NOTIFY delegateChanged FINAL)
    // Its tabId. Another one is slid to, unless it was chosen by choose().
    Q_PROPERTY(int current READ current WRITE setCurrent NOTIFY currentChanged FINAL)
    // Lies under the current tab.
    Q_PROPERTY(QQuickItem* pill READ pill WRITE setPill NOTIFY pillChanged FINAL)

    Q_PROPERTY(Arrangement arrangement READ arrangement WRITE setArrangement NOTIFY shapeChanged FINAL)
    Q_PROPERTY(bool pinnedApart READ pinnedApart WRITE setPinnedApart NOTIFY shapeChanged FINAL)
    Q_PROPERTY(bool stacked READ stacked WRITE setStacked NOTIFY shapeChanged FINAL)
    Q_PROPERTY(bool slim READ slim WRITE setSlim NOTIFY shapeChanged FINAL)
    Q_PROPERTY(bool snug READ snug WRITE setSnug NOTIFY shapeChanged FINAL)
    Q_PROPERTY(double unit READ unit WRITE setUnit NOTIFY shapeChanged FINAL)
    Q_PROPERTY(double leastWidth READ leastWidth WRITE setLeastWidth NOTIFY shapeChanged FINAL)
    Q_PROPERTY(double greatestPinnedWidth READ greatestPinnedWidth WRITE setGreatestPinnedWidth NOTIFY shapeChanged FINAL)
    // Of rows, which scroll beyond it. 0 is no limit.
    Q_PROPERTY(double greatestHeight READ greatestHeight WRITE setGreatestHeight NOTIFY shapeChanged FINAL)
    // Of several rows only the one with the current tab is seen.
    Q_PROPERTY(bool folded READ folded WRITE setFolded NOTIFY shapeChanged FINAL)
    // Tabs only fade then, they do not move.
    Q_PROPERTY(bool still MEMBER still_ NOTIFY shapeChanged FINAL)

    // Where things are right now, on their way with the tabs. So is the
    // implicit height of rows.
    Q_PROPERTY(QRectF pinnedTrough READ pinnedTrough NOTIFY moved FINAL)
    Q_PROPERTY(QRectF openTrough READ openTrough NOTIFY moved FINAL)
    Q_PROPERTY(double pinnedTroughOpacity READ pinnedTroughOpacity NOTIFY moved FINAL)
    Q_PROPERTY(double openTroughOpacity READ openTroughOpacity NOTIFY moved FINAL)
    Q_PROPERTY(QRectF pinnedLine READ pinnedLine NOTIFY moved FINAL)
    Q_PROPERTY(double lift READ lift NOTIFY moved FINAL) // of the tab that is dragged, up to 1

    Q_PROPERTY(QRectF view READ view NOTIFY arranged FINAL)
    Q_PROPERTY(double range READ range NOTIFY arranged FINAL)
    // At which all tabs fit into one line, or each into a snug column.
    Q_PROPERTY(double neededWidth READ neededWidth NOTIFY arranged FINAL)
    // The implicit height when nothing moves any more.
    Q_PROPERTY(double restHeight READ restHeight NOTIFY arranged FINAL)
    Q_PROPERTY(double scroll READ scroll WRITE setScroll NOTIFY arranged FINAL)
    Q_PROPERTY(bool dragging READ dragging NOTIFY arranged FINAL)
public:
    enum Arrangement {
        Row = int(TabArrangement::Row),
        Rows = int(TabArrangement::Rows),
        Column = int(TabArrangement::Column)
    };
    Q_ENUM(Arrangement)

    explicit TabFlow(QQuickItem* parent = nullptr);
    ~TabFlow() override;

    QVariant model() const { return source_; }
    void setModel(const QVariant& model);
    QQmlComponent* delegate() const { return delegate_; }
    void setDelegate(QQmlComponent* delegate);
    int current() const { return current_; }
    void setCurrent(int tab);
    QQuickItem* pill() const { return pill_; }
    void setPill(QQuickItem* pill);

    Arrangement arrangement() const { return Arrangement(shape_.arrangement); }
    void setArrangement(Arrangement arrangement) { reshape(shape_.arrangement, TabArrangement(arrangement)); }
    bool pinnedApart() const { return shape_.pinnedApart; }
    void setPinnedApart(bool apart) { reshape(shape_.pinnedApart, apart); }
    bool stacked() const { return shape_.stacked; }
    void setStacked(bool stacked) { reshape(shape_.stacked, stacked); }
    bool slim() const { return shape_.slim; }
    void setSlim(bool slim);
    bool snug() const { return shape_.snug; }
    void setSnug(bool snug) { reshape(shape_.snug, snug); }
    double unit() const { return shape_.unit; }
    void setUnit(double unit) { reshape(shape_.unit, unit); }
    double leastWidth() const { return shape_.leastWidth; }
    void setLeastWidth(double width) { reshape(shape_.leastWidth, width); }
    double greatestPinnedWidth() const { return shape_.greatestPinnedWidth; }
    void setGreatestPinnedWidth(double width) { reshape(shape_.greatestPinnedWidth, width); }
    double greatestHeight() const { return greatestHeight_; }
    void setGreatestHeight(double height) { reshape(greatestHeight_, height); }

    bool folded() const { return folded_; }
    void setFolded(bool folded);

    QRectF pinnedTrough() const { return pinnedTrough_.rect(); }
    QRectF openTrough() const { return openTrough_.rect(); }
    double pinnedTroughOpacity() const { return pinnedTrough_.opacity(); }
    double openTroughOpacity() const { return openTrough_.opacity(); }
    QRectF pinnedLine() const { return pinnedLine_.now(); }
    double lift() const { return lift_.value; }
    QRectF view() const { return layout_.view; }
    double range() const { return layout_.range; }
    double neededWidth() const { return layout_.needed; }
    double restHeight() const { return layout_.height; }
    double scroll() const { return shape_.scroll; }
    void setScroll(double scroll);
    bool dragging() const { return held_ != nullptr; }

    // The user picked a tab with the pointer: it is current at once, nothing
    // slides over to it. Whoever has the tabs changes `current`.
    Q_INVOKABLE void choose(glass_ui::TabItem* tab);
    // The next tab before or after another one, or 0.
    Q_INVOKABLE int tabBeside(int tab, int by) const;
    // Where a tab lies as soon as nothing moves any more; empty for one that is
    // not shown.
    Q_INVOKABLE QRectF placeOf(int tab) const;
    // Scrolls the current tab into view if needed and returns its visible layout rectangle.
    Q_INVOKABLE QRectF revealPlace(int tab);
    // By a wheel over `at`, or a touch pad that does not need any smoothing.
    // False if there is nothing to scroll there, and at the end of rows.
    Q_INVOKABLE bool scrollBy(double distance, QPointF at, bool smooth);

    // Dragging, with places in the coordinates of this item. Nothing changes
    // in the model until `dropped` or `detached` is answered. The tabs of a
    // folder stay out of sight while its head is dragged.
    Q_INVOKABLE void take(glass_ui::TabItem* tab, QPointF at);
    // A tab from elsewhere, which the model has just got anywhere: it is under
    // the pointer from now on. Whoever brings it also takes it away again.
    Q_INVOKABLE void welcome(int tab, QPointF at);
    Q_INVOKABLE void carry(QPointF at);
    Q_INVOKABLE void drop();
    Q_INVOKABLE void cancel();

signals:
    void modelChanged();
    void delegateChanged();
    void currentChanged();
    void pillChanged();
    void shapeChanged();
    void moved();
    void arranged();
    void wheeled();

    void chosen(int tab);
    // To the place before another one, or at the end for 0, and into a folder
    // or none.
    void dropped(int tab, int before, bool pinned, int folder);
    // It left the bar, which has let go of it; the button is still down.
    void detached(int tab, QPointF at);

protected:
    void componentComplete() override;
    void updatePolish() override;
    void geometryChange(const QRectF& now, const QRectF& before) override;
    void itemChange(ItemChange change, const ItemChangeData& data) override;
    void wheelEvent(QWheelEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Tab {
        TabItem* item = nullptr;
        TabMotion motion;
        int line = 0;
        bool compact = false;
        bool stuck = false;
        bool pinned = false; // as it is shown
        bool hidden = false; // while its folder is dragged
        bool placed = false;
        bool leaving = false;
    };
    using Tabs = std::vector<Tab*>;

    template <typename Value>
    void reshape(Value& value, Value wanted)
    {
        if (value == wanted)
            return;
        value = wanted;
        disturb();
        emit shapeChanged();
    }
    // Something other than the size of the bar changed: the tabs move to
    // their new places.
    void disturb();
    void arrange();
    void place(Tab& tab, const TabPlace& place, bool glides);
    void placeTroughs(const TabLayout& next, bool glides);
    QRectF onPixels(const QRectF& rect) const;
    QRectF inColumn(QRectF rect) const;
    void movePill();
    void tellStates();
    // They leave its view at the ends, and are not pressed together there.
    bool clips() const { return shape_.snug || shape_.arrangement != TabArrangement::Row; }
    void showNow();
    void step(double seconds);
    void start();

    void rebuild();
    void applyChanges(const QQmlChangeSet& changes, bool reset);
    Tab* create(int index);
    void letGo(Tab* tab);
    void destroy(Tab* tab);
    void clearGone(); // those that have faded out
    Tab* find(const QQuickItem* item) const;
    Tab* currentTab() const;
    Tabs shownOrder() const;

    void followPointer();
    int slotAt(QPointF at);
    // The folder that a tab is in at such a place among the shown ones.
    int folderAt(const Tabs& shown, int place) const;
    void endDrag();
    void watchDragWindow();
    void unwatchDragWindow();
    double edgeScrollPush() const;
    void scrollAtEnds(double seconds);

    QVariant source_;
    QPointer<QQmlComponent> delegate_;
    std::unique_ptr<QQmlDelegateModel> tabsModel_;
    std::vector<std::unique_ptr<Tab>> all_;
    Tabs order_;   // as in the model
    Tabs leaving_; // not in the model any more, but still seen

    TabBarShape shape_;
    ScrollMotion wheel_;
    bool wheelsPinned_ = false; // or the other tabs
    double greatestHeight_ = 0;
    bool folded_ = false;
    bool still_ = false;
    TabLayout layout_;
    Tabs laidOut_; // whose places `layout_` has
    bool ready_ = false; // has shown its tabs
    bool glides_ = false;
    bool reveals_ = false;

    int current_ = -1;
    int stayed_ = -1; // The last current one that was not carried over the bar.
    int chosen_ = 0; // The one last clicked, which may become the current one later.
    bool slides_ = false;
    QPointer<QQuickItem> pill_;
    TabItem* pillOwner_ = nullptr;
    RectMotion pillShift_; // from the current tab
    QQuickItem* scroller_ = nullptr; // clips the tabs that scroll out of a bar
    QQuickItem* below_ = nullptr;    // in it, those that go below the head of their folder

    TabMotion pinnedTrough_;
    TabMotion openTrough_;
    RectMotion pinnedLine_;
    RectMotion view_; // of `scroller_`
    SpringState height_;

    Tab* held_ = nullptr;
    Tab* lifted_ = nullptr; // it, and then until it lies in the bar again
    QPointF pointer_; // In the scene: the bar may move below it.
    QPointF grab_; // where the pointer has it, as a share of its size
    double heightAtTake_ = 0;
    int slot_ = -1; // in the order of the shown tabs
    bool guest_ = false;
    QPointer<QQuickWindow> dragWindow_;
    SpringState lift_;
    Ticker ticker_;
};

} // namespace glass_ui
