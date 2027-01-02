#include "terminal_pane.hpp"

#include "common/shell_quote.hpp"
#include <terminal_view/terminal_view.hpp>

#include <QClipboard>
#include <QCoreApplication>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFont>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMimeData>
#include <QSGSimpleRectNode>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {

using terminal_core::Size;
using terminal_core::Terminal;
using terminal_view::TerminalView;

namespace {

constexpr qreal padding = 8;

// A line break that was copied along would run the line at once.
QString withoutBlanksAfterOneLine(const QString& text)
{
    QString line = text;
    while (!line.isEmpty() && line.back().isSpace())
        line.chop(1);
    return line.contains(u'\n') || line.contains(u'\r') ? text : line;
}

// Around a terminal that gets what is typed elsewhere: a command must not go to
// a machine that the user has forgotten. Within the padding, so it hides no text.
class TogetherFrame final : public QQuickItem {
public:
    explicit TogetherFrame(QQuickItem* parent)
        : QQuickItem(parent)
    {
        setObjectName(QStringLiteral("TerminalTogetherFrame"));
        setFlag(ItemHasContents);
        setVisible(false);
    }

private:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData*) override
    {
        constexpr qreal thickness = 2;
        const QRectF sides[] = {{0, 0, width(), thickness},
                                {0, height() - thickness, width(), thickness},
                                {0, thickness, thickness, height() - 2 * thickness},
                                {width() - thickness, thickness, thickness, height() - 2 * thickness}};
        if (!old) {
            old = new QSGNode;
            for (const QRectF& side : sides)
                old->appendChildNode(new QSGSimpleRectNode(side, QColor(0xe0, 0x9f, 0x1f)));
        }
        auto* node = old->firstChild();
        for (const QRectF& side : sides) {
            static_cast<QSGSimpleRectNode*>(node)->setRect(side);
            node = node->nextSibling();
        }
        return old;
    }
};

} // namespace

QFont TerminalPane::usualFont()
{
    QFont font;
    font.setFamilies({QStringLiteral("Cascadia Mono"), QStringLiteral("Consolas"), QStringLiteral("Microsoft YaHei UI")});
    font.setStyleHint(QFont::Monospace);
    font.setPointSizeF(usualFontSize);
    return font;
}

TerminalPane::TerminalPane(std::unique_ptr<TerminalSession> session, QQuickItem* parent)
    : QQuickItem(parent)
    , session_(std::move(session))
{
    setFlag(ItemIsFocusScope); // Before it has children.
    setFlag(ItemAcceptsDrops);
    view_ = new TerminalView(this);
    view_->setFocus(true);
    view_->setPadding(padding);
    view_->setFont(usualFont());
    view_->installEventFilter(this);
    view_->setTerminal(session_->terminal());
    togetherFrame_ = new TogetherFrame(this);
    connect(view_, &TerminalView::gridSizeChanged, this, [this](const Size& size) { session_->resize(size); });
    connect(view_, &TerminalView::selected, this, [this] {
        if (behavior_.copyOnSelect)
            copy();
    });
    connect(view_, &TerminalView::clicked, this, [this](Qt::MouseButton button, QPointF position) {
        if (button == Qt::MiddleButton) {
            if (behavior_.middleClick == TerminalBehavior::MiddleClick::Paste)
                paste();
            return;
        }
        if (button != Qt::RightButton)
            return;
        using enum TerminalBehavior::RightClick;
        switch (behavior_.rightClick) {
        case Paste:
            paste();
            break;
        case CopyOrPaste:
            if (copy()) {
                session_->terminal()->access([](Terminal& terminal) { terminal.clearSelection(); });
                session_->terminal()->notifyChanged();
            } else {
                paste();
            }
            break;
        case SelectWordAndMenu: // The menu comes by itself; see event().
            if (view_->selectWordAt(position) && behavior_.copyOnSelect)
                copy();
            break;
        case Menu:
        case Nothing:
            break;
        }
    });
    connect(view_, &TerminalView::linkActivated, this, &TerminalPane::linkActivated);
    connect(session_.get(), &TerminalSession::ended, this, &TerminalPane::showEnd);
    connect(session_.get(), &TerminalSession::retryScheduled, this, &TerminalPane::showRetry);
    // Only while the user works with it: no program in the background gets to
    // replace what was copied elsewhere.
    connect(session_.get(), &TerminalSession::clipboardRequested, this, [this](const QString& text) {
        if (behavior_.allowClipboardWrite && view_->hasActiveFocus())
            QGuiApplication::clipboard()->setText(text);
    });
}

TerminalPane::~TerminalPane()
{
    // It uses the terminal, which calls the session, until its very end.
    delete view_;
}

void TerminalPane::setAccessibleName(const QString& name)
{
    view_->setAccessibleName(name);
}

QVariantMap TerminalPane::contextKeys() const
{
    using terminal_core::MarkSelection;
    const auto& marking = view_->marking();
    QVariantMap keys{{QStringLiteral("contentCapturesKeys"), !marking || markCharacter_},
                     {QStringLiteral("terminalFocus"), true},
                     {QStringLiteral("terminalFind"), finding_},
                     {QStringLiteral("terminalMode"), modeName(marking)},
                     {QStringLiteral("terminalMarkMode"), marking.has_value()},
                     {QStringLiteral("terminalVisualMode"), marking.value_or(MarkSelection::None) != MarkSelection::None},
                     {QStringLiteral("terminalMarkCount"), markCounted_}};
    if (autocompleteVisible_)
        keys.insert(QStringLiteral("terminalAutocompleteVisible"), true);
    if (autocompleteInlineHint_)
        keys.insert(QStringLiteral("terminalAutocompleteInlineHint"), true);
    return keys;
}

QString TerminalPane::modeName(const std::optional<terminal_core::MarkSelection>& marking)
{
    using enum terminal_core::MarkSelection;
    if (!marking)
        return QStringLiteral("remoteInput");
    switch (*marking) {
    case None: return QStringLiteral("normal");
    case Characters: return QStringLiteral("visualChar");
    case Lines: return QStringLiteral("visualLine");
    case Block: return QStringLiteral("visualBlock");
    }
    Q_UNREACHABLE_RETURN({});
}

bool TerminalPane::event(QEvent* event)
{
    // Qt asks for a menu after every click of the right button, also after one
    // that has pasted or is to do nothing.
    if (event->type() == QEvent::ContextMenu
        && static_cast<QContextMenuEvent*>(event)->reason() == QContextMenuEvent::Mouse
        && behavior_.rightClick != TerminalBehavior::RightClick::Menu
        && behavior_.rightClick != TerminalBehavior::RightClick::SelectWordAndMenu) {
        event->accept();
        return true;
    }
    return QQuickItem::event(event);
}

bool TerminalPane::copy(bool withFormatting)
{
    auto data = std::make_unique<QMimeData>();
    session_->terminal()->access([&](Terminal& terminal) {
        data->setText(terminal.selectedText());
        if (withFormatting || behavior_.copyFormatting) {
            const QFont font = view_->font();
            data->setHtml(terminal.selectedHtml(u"font-family: '%1', monospace; font-size: %2pt;"_s
                                                    .arg(font.families().join(u"', '"_s), QString::number(font.pointSizeF()))));
        }
    });
    if (data->text().isEmpty())
        return false;
    QGuiApplication::clipboard()->setMimeData(data.release());
    return true;
}

void TerminalPane::paste()
{
    pasteText(QGuiApplication::clipboard()->text());
}

void TerminalPane::pasteText(const QString& copied)
{
    const QString text = behavior_.trimPaste ? withoutBlanksAfterOneLine(copied) : copied;
    if (text.isEmpty())
        return;
    view_->stopMarking(); // It is as good as typing.
    unconfirmed_.clear();
    const bool isLarge = text.toUtf8().size() > largePaste;
    bool asks = false; // Once for all, before any of them has it.
    for (const auto& pane : QList<QPointer<TerminalPane>>{this} + companions_) {
        if (!pane || !pane->session_->acceptsInput() || pane->view_->marking())
            continue;
        unconfirmed_ << Receiver{pane, pane->session_->connection()};
        const TerminalBehavior& behavior = pane->behavior_;
        asks |= (isLarge && behavior.confirmLargePaste)
            || (behavior.confirmMultilinePaste
                && !pane->session_->terminal()->access([&](const Terminal& terminal) { return terminal.isSafeToPaste(text); }));
    }
    if (asks)
        emit pasteNeedsConfirmation(text);
    else
        pasteConfirmed(text);
}

void TerminalPane::pasteConfirmed(const QString& text)
{
    for (const auto& [pane, connection] : std::exchange(unconfirmed_, {})) {
        if (!pane || pane->session_->connection() != connection)
            continue;
        pane->session_->terminal()->access([&](Terminal& terminal) {
            if (pane->behavior_.scrollOnInput)
                terminal.scrollToBottom();
            terminal.paste(text);
        });
        pane->session_->terminal()->notifyChanged();
    }
}

bool TerminalPane::takesText() const
{
    return session_->acceptsInput() && !session_->connecting() && !view_->marking();
}

void TerminalPane::submit(const QString& text, bool enter, qsizetype replaced)
{
    session_->terminal()->access([&](Terminal& terminal) {
        for (qsizetype i = 0; i < replaced; ++i)
            terminal.sendKey({.action = terminal_core::KeyInput::Action::Press, .key = Qt::Key_Backspace});
        terminal.paste(text);
        if (enter) {
            terminal.sendKey({.action = terminal_core::KeyInput::Action::Press, .key = Qt::Key_Return});
            terminal.sendKey({.action = terminal_core::KeyInput::Action::Release, .key = Qt::Key_Return});
        }
        terminal.scrollToBottom();
    });
    session_->terminal()->notifyChanged();
}

void TerminalPane::setCompanions(const QList<TerminalPane*>& panes)
{
    companions_.clear();
    QList<std::weak_ptr<terminal_core::SharedTerminal>> terminals;
    for (TerminalPane* pane : panes) {
        if (pane == this)
            continue;
        companions_ << pane;
        terminals << pane->session_->terminal();
    }
    session_->setBroadcasting(!companions_.isEmpty());
    view_->setCompanions(terminals);
    togetherFrame_->setVisible(!companions_.isEmpty());
    emit companionsChanged();
}

QList<TerminalPane*> TerminalPane::companions() const
{
    QList<TerminalPane*> panes;
    for (const auto& pane : companions_) {
        if (pane)
            panes << pane;
    }
    return panes;
}

bool TerminalPane::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == view_ && started_ && !view_->marking() && event->type() == QEvent::KeyPress
        && !static_cast<QKeyEvent*>(event)->isAutoRepeat()) {
        const auto* pressed = static_cast<QKeyEvent*>(event);
        const int key = pressed->key();
        if (session_->retrying() && key == Qt::Key_C && pressed->modifiers() == Qt::ControlModifier) {
            session_->giveUp();
            return true;
        }
        if (!session_->running() && !startDeferred_ && (key == Qt::Key_Return || key == Qt::Key_Enter)) {
            session_->start(view_->gridSize());
            return true;
        }
    }
    return QQuickItem::eventFilter(watched, event);
}

void TerminalPane::setBackgroundArea(const QRectF& area)
{
    view_->setBackgroundArea(area);
}

void TerminalPane::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    view_->setSize(newGeometry.size());
    togetherFrame_->setSize(newGeometry.size());
    if (!started_ && !startDeferred_ && !newGeometry.isEmpty()) {
        started_ = true;
        session_->start(view_->gridSize());
    }
}

void TerminalPane::setStartDeferred(bool deferred)
{
    if (startDeferred_ == deferred)
        return;
    startDeferred_ = deferred;
    emit startDeferredChanged();
    if (!startDeferred_ && !started_ && !session_->waiting() && !size().isEmpty()) {
        started_ = true;
        session_->start(view_->gridSize());
    }
}

TerminalPane::DropResult TerminalPane::formatDroppedPaths(const QStringList& paths,
                                                          const std::function<QString(const QString&)>& formatOne)
{
    QStringList formatted;
    formatted.reserve(paths.size());
    for (const QString& path : paths) {
        if (shell_quote::containsControlCharacters(path)) {
            return {.rejected = QCoreApplication::translate(
                        "Muxora", "Paths containing control characters cannot be dropped into a terminal.")};
        }
        if (const QString converted = formatOne(path); !converted.isEmpty()) {
            if (shell_quote::containsControlCharacters(converted)) {
                return {.rejected = QCoreApplication::translate(
                            "Muxora", "Paths containing control characters cannot be dropped into a terminal.")};
            }
            formatted.append(converted);
        }
    }
    return {.text = formatted.join(u' ')};
}

TerminalPane::DropResult TerminalPane::dropResult(const QMimeData* mime) const
{
    return mime && formatDrop_ && session_->acceptsInput() ? formatDrop_(*mime) : DropResult{};
}

bool TerminalPane::acceptCopyDrop(QDropEvent* event)
{
    if (!event->possibleActions().testFlag(Qt::CopyAction)) {
        event->ignore();
        return false;
    }
    event->setDropAction(Qt::CopyAction);
    event->accept();
    return true;
}

void TerminalPane::dragEnterEvent(QDragEnterEvent* event)
{
    if (!event->possibleActions().testFlag(Qt::CopyAction)) {
        event->ignore();
        return;
    }
    const DropResult result = dropResult(event->mimeData());
    if (!result.rejected.isEmpty()) {
        emit dropRejected(result.rejected);
        event->ignore();
        return;
    }
    if (result.text.isEmpty()) {
        event->ignore();
        return;
    }
    acceptCopyDrop(event);
}

void TerminalPane::dragMoveEvent(QDragMoveEvent* event)
{
    const DropResult result = dropResult(event->mimeData());
    if (result.text.isEmpty()) {
        event->ignore();
        return;
    }
    acceptCopyDrop(event);
}

void TerminalPane::dropEvent(QDropEvent* event)
{
    const DropResult result = dropResult(event->mimeData());
    if (!result.rejected.isEmpty()) {
        emit dropRejected(result.rejected);
        event->ignore();
        return;
    }
    if (result.text.isEmpty() || !acceptCopyDrop(event)) {
        event->ignore();
        return;
    }
    view_->forceActiveFocus(Qt::OtherFocusReason);
    pasteText(result.text);
}

void TerminalPane::startOnEnter(const QString& text)
{
    started_ = true;
    session_->terminal()->write(plainOutput(text + u'\n'));
}

void TerminalPane::restart()
{
    if (startDeferred_)
        return;
    started_ = true;
    if (size().isEmpty())
        setSize(unseenSize);
    view_->stopMarking();
    session_->restart(view_->gridSize());
}

void TerminalPane::showEnd(const TransportEnd& end)
{
    started_ = true; // Also one that never was, which the user has disconnected.
    using Close = TerminalBehavior::Close;
    if (behavior_.closeOnExit == Close::Always
        || (behavior_.closeOnExit == Close::AfterSuccess && end.error.isEmpty() && end.exitCode == 0)) {
        emit closeRequested();
        return;
    }
    const QString next = QCoreApplication::translate("Muxora", "Press Enter to open it again.");
    session_->terminal()->write(plainOutput(QStringLiteral("\n%1\n%2\n").arg(end.text(), next)));
}

void TerminalPane::showRetry(const TransportEnd& end, int attempt, int seconds)
{
    const QString next = QCoreApplication::translate("Muxora", "Connecting again in %1 s. Enter: now, Ctrl+C: stop.").arg(seconds);
    // Two lines, in place of those of the last time: why, and what next.
    session_->terminal()->write((attempt == 1 ? "\r\n" : "\x1b[A") + statusLine(end.error.trimmed()) + "\r\n" + statusLine(next));
}

} // namespace muxora
