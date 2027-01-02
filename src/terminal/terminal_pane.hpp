#pragma once

#include "terminal/terminal_session.hpp"

#include <QFont>
#include <QPointer>
#include <QQuickItem>
#include <QVariantMap>
#include <functional>
#include <memory>

class QMimeData;

namespace terminal_view {
class TerminalView;
}

namespace muxora {

struct TerminalBehavior {
    enum class RightClick : quint8 { Paste, Menu, CopyOrPaste, SelectWordAndMenu, Nothing };
    enum class MiddleClick : quint8 { Paste, Nothing };
    enum class Close : quint8 { AfterSuccess, Always, Never };

    bool copyOnSelect = true;
    bool copyFormatting = false;
    bool trimPaste = true;
    bool confirmMultilinePaste = true;
    bool confirmLargePaste = true;
    bool allowClipboardWrite = true;
    bool scrollOnInput = true;
    RightClick rightClick = RightClick::Paste;
    MiddleClick middleClick = MiddleClick::Paste;
    Close closeOnExit = Close::AfterSuccess;
    SessionLog::Options log;
};

// A terminal as content of the workspace. It connects as soon as it knows its
// size, and again when the user presses Enter after the end.
class TerminalPane final : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(QVariantMap windowSystemContextKeys READ contextKeys)
    Q_PROPERTY(QRectF backgroundArea WRITE setBackgroundArea) // As a Page has it.

public:
    struct DropResult {
        QString text;     // Formatted text to insert; empty when ignored or rejected.
        QString rejected; // Non-empty user-visible reason when a drop is refused.
    };
    using FolderChosen = std::function<void(const QString& folder)>;
    using DropFormatter = std::function<DropResult(const QMimeData&)>;
    // Shared drop path validator & formatter for both local and SSH terminals:
    // rejects the entire drop if any raw or converted path contains control characters.
    [[nodiscard]] static DropResult formatDroppedPaths(const QStringList& paths,
                                                       const std::function<QString(const QString&)>& formatOne);
    static constexpr double usualFontSize = 12; // In points, as Windows Terminal.
    static constexpr qsizetype largePaste = 5 * 1024; // In bytes, as Windows Terminal.
    static QFont usualFont();
    static constexpr QSizeF unseenSize{800, 600}; // Until it is shown.

    explicit TerminalPane(std::unique_ptr<TerminalSession> session, QQuickItem* parent = nullptr);
    ~TerminalPane() override;

    [[nodiscard]] TerminalSession& session() const { return *session_; }
    [[nodiscard]] terminal_view::TerminalView& view() const { return *view_; }
    void setAccessibleName(const QString& name);
    [[nodiscard]] QVariantMap contextKeys() const;
    void setBackgroundArea(const QRectF& area);
    [[nodiscard]] const TerminalBehavior& behavior() const { return behavior_; }
    void setBehavior(const TerminalBehavior& behavior) { behavior_ = behavior; }
    // Converts dropped MIME data into text to paste; empty rejects the drop.
    void setDropFormatter(DropFormatter formatter) { formatDrop_ = std::move(formatter); }

    // Whether something is being looked for; terminalFind in contextKeys().
    void setFinding(bool finding) { finding_ = finding; }
    // Whether the command autocomplete popup or its inline hint is shown.
    void setAutocompleteState(bool visible, bool inlineHint)
    {
        autocompleteVisible_ = visible;
        autocompleteInlineHint_ = inlineHint;
    }
    // While marking: whether a count was typed, terminalMarkCount there, and
    // whether the next key is a character and no command.
    void setMarkInput(bool counted, bool character) { markCounted_ = counted; markCharacter_ = character; }
    // As terminalMode in contextKeys() has it.
    static QString modeName(const std::optional<terminal_core::MarkSelection>& marking);

    // Whether it has a size, or had one, and so has connected.
    [[nodiscard]] bool started() const { return started_; }
    // Holds automatic start until asynchronous profile detection finishes.
    [[nodiscard]] bool startDeferred() const { return startDeferred_; }
    void setStartDeferred(bool deferred);
    // Does not connect before the user wants that. Says so instead.
    void startOnEnter(const QString& text);
    // Connects, also when it is not shown yet.
    void restart();

    // Where and how TerminalBehavior says.
    bool startLog(QString* error) { return session_->startLog(behavior_.log, error); }

    // Returns false when nothing is selected. With formatting also when
    // TerminalBehavior says so.
    bool copy(bool withFormatting = false);
    void paste();
    void pasteText(const QString& text);
    // Sends text that paste() asked about.
    void pasteConfirmed(const QString& text);
    // Whether submit() can do something now.
    [[nodiscard]] bool takesText() const;
    // Sends text that the user has decided on, without asking, and then Enter
    // if that is wanted. Takes the place of so many characters before the
    // cursor. Only here.
    void submit(const QString& text, bool enter, qsizetype replaced = 0);
    // Others that get what is typed and pasted here too.
    void setCompanions(const QList<TerminalPane*>& panes);
    [[nodiscard]] QList<TerminalPane*> companions() const;

signals:
    // The program ended and the pane has no more use.
    void closeRequested();
    // The text would run commands by itself, or is large.
    void pasteNeedsConfirmation(const QString& text);
    // The user wants to open what the program wrote.
    void linkActivated(const QString& address);
    // The user wants to get files, and may have a folder for them already.
    void receiveFolderNeeded(const muxora::TerminalPane::FolderChosen& done);
    void dropRejected(const QString& reason);
    void companionsChanged();
    void startDeferredChanged();

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    [[nodiscard]] DropResult dropResult(const QMimeData* mime) const;
    static bool acceptCopyDrop(QDropEvent* event);
    void showEnd(const TransportEnd& end);
    void showRetry(const TransportEnd& end, int attempt, int seconds);

    std::unique_ptr<TerminalSession> session_;
    terminal_view::TerminalView* view_ = nullptr;
    QQuickItem* togetherFrame_ = nullptr; // Shown while there are others.
    TerminalBehavior behavior_;
    DropFormatter formatDrop_;
    QList<QPointer<TerminalPane>> companions_;
    struct Receiver {
        QPointer<TerminalPane> pane;
        int connection = 0;
    };
    QList<Receiver> unconfirmed_; // Those to paste into after the question.
    bool started_ = false;
    bool startDeferred_ = false;
    bool finding_ = false;
    bool autocompleteVisible_ = false;
    bool autocompleteInlineHint_ = false;
    bool markCounted_ = false;
    bool markCharacter_ = false;
};

} // namespace muxora
