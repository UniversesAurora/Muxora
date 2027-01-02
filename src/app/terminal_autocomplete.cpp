#include "terminal_autocomplete.hpp"

#include "completion/command_history.hpp"
#include "terminal/terminal_pane.hpp"
#include "terminal/terminal_session.hpp"
#include "workspace_host/quick_placeholder.hpp"

#include <terminal_view/terminal_view.hpp>

#include <QColor>
#include <QCoreApplication>
#include <QEvent>
#include <QFont>
#include <QInputMethodEvent>
#include <QJsonArray>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMetaObject>
#include <QPointer>
#include <QRectF>
#include <QTimer>
#include <algorithm>
#include <array>
#include <utility>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

constexpr int autoTriggerDelayMs = 80;
constexpr int passwordTriggerDelayMs = 150;
constexpr int maxPopupCandidates = 100;

const auto settingEnabled = u"terminal.autocomplete.enabled"_s;
const auto settingTrigger = u"terminal.autocomplete.trigger"_s;
const auto settingInlineHint = u"terminal.autocomplete.inlineHint"_s;
const auto settingSources = u"terminal.autocomplete.sources"_s;
const auto settingShellIntegration = u"terminal.autocomplete.shellIntegration"_s;
const auto settingHistoryLimit = u"terminal.autocomplete.historyLimit"_s;

struct SourceEntry {
    QLatin1StringView name;
    std::optional<CommandCompletion::Source> flag;
    bool password = false;
};

constexpr std::array<SourceEntry, 7> sourceTable{{
    {"history"_L1, CommandCompletion::Source::History, false},
    {"remoteHistory"_L1, CommandCompletion::Source::RemoteHistory, false},
    {"paths"_L1, CommandCompletion::Source::Paths, false},
    {"specs"_L1, CommandCompletion::Source::Specs, false},
    {"snippets"_L1, CommandCompletion::Source::Snippets, false},
    {"passwords"_L1, std::nullopt, true},
    {"lua"_L1, CommandCompletion::Source::Lua, false},
}};

QJsonArray defaultSourcesJson()
{
    QJsonArray out;
    for (const SourceEntry& e : sourceTable)
        out.append(QString::fromLatin1(e.name));
    return out;
}

QString allowedSourceNames()
{
    QStringList names;
    for (const SourceEntry& e : sourceTable)
        names.append(QString::fromLatin1(e.name));
    return names.join(u", "_s);
}

QString validateSources(const QJsonValue& value)
{
    if (!value.isArray())
        return QCoreApplication::translate("Muxora", "Sources must be a list of names: %1.").arg(allowedSourceNames());
    for (const QJsonValue& item : value.toArray()) {
        if (!item.isString())
            return QCoreApplication::translate("Muxora", "Each source must be a string: %1.").arg(allowedSourceNames());
        const QString name = item.toString();
        if (std::ranges::none_of(sourceTable, [&](const SourceEntry& e) { return name == e.name; }))
            return QCoreApplication::translate("Muxora", "Unknown autocomplete source: %1. Allowed: %2.").arg(name, allowedSourceNames());
    }
    return {};
}

std::pair<CommandCompletion::Sources, bool> parseSources(const QJsonValue& value)
{
    CommandCompletion::Sources out;
    bool passwords = false;
    for (const QJsonValue& item : value.toArray()) {
        const QString name = item.toString();
        for (const SourceEntry& e : sourceTable) {
            if (name == e.name) {
                if (e.flag)
                    out |= *e.flag;
                if (e.password)
                    passwords = true;
            }
        }
    }
    return {out, passwords};
}

TerminalAutocomplete::ShellIntegrationMode parseShellIntegrationMode(const QString& value)
{
    if (value == u"inject")
        return TerminalAutocomplete::ShellIntegrationMode::Inject;
    if (value == u"off")
        return TerminalAutocomplete::ShellIntegrationMode::Off;
    return TerminalAutocomplete::ShellIntegrationMode::Detect;
}

QString dynamicCommandsSummary()
{
    QStringList list;
    for (const QStringList& cmd : CommandCompletion::allowedDynamicCommands())
        list.append(cmd.join(u' '));
    return list.join(u"; "_s);
}

QString symbolForKind(CommandCompletion::Candidate::Kind kind)
{
    using Kind = CommandCompletion::Candidate::Kind;
    switch (kind) {
    case Kind::History: return u"reload"_s;
    case Kind::Directory: return u"folder"_s;
    case Kind::File: return u"file"_s;
    case Kind::Subcommand: return u"terminal"_s;
    case Kind::Option: return u"wrench"_s;
    case Kind::Value: return u"list"_s;
    case Kind::Snippet: return u"code"_s;
    }
    return u"code"_s;
}

QString formatRichText(const QString& text, const QList<FuzzyRange>& ranges)
{
    if (ranges.isEmpty())
        return text.toHtmlEscaped();
    QString out;
    out.reserve(text.size() + ranges.size() * 7);
    qsizetype pos = 0;
    for (const FuzzyRange& range : ranges) {
        const qsizetype start = std::clamp(range.start, pos, text.size());
        const qsizetype end = std::clamp(range.start + range.length, start, text.size());
        if (start > pos)
            out += text.sliced(pos, start - pos).toHtmlEscaped();
        if (end > start)
            out += u"<b>"_s + text.sliced(start, end - start).toHtmlEscaped() + u"</b>"_s;
        pos = end;
    }
    if (pos < text.size())
        out += text.sliced(pos).toHtmlEscaped();
    return out;
}

bool isPassiveKey(int key) noexcept
{
    return key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Alt || key == Qt::Key_Meta
        || key == Qt::Key_AltGr || key == Qt::Key_CapsLock || key == Qt::Key_NumLock || key == Qt::Key_ScrollLock;
}

bool isControlShortcut(const QKeyEvent& event) noexcept
{
    const Qt::KeyboardModifiers mods = event.modifiers();
    // On Windows AltGr arrives as Control+Alt together with printable text.
    if (mods.testFlags(Qt::ControlModifier | Qt::AltModifier) && !event.text().isEmpty() && event.text().front().isPrint())
        return false;
    return mods.testAnyFlags(Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
}

void trimCodePoint(QString& text, bool fromFront)
{
    if (text.isEmpty())
        return;
    if (fromFront)
        text.remove(0, (text.size() >= 2 && text.at(0).isHighSurrogate() && text.at(1).isLowSurrogate()) ? 2 : 1);
    else
        text.chop((text.size() >= 2 && text.back().isLowSurrogate() && text.at(text.size() - 2).isHighSurrogate()) ? 2 : 1);
}

void destroyOverlay(QQuickItem*& item)
{
    if (!item)
        return;
    QQuickItem* old = std::exchange(item, nullptr);
    old->setVisible(false);
    old->setProperty("autocomplete", QVariant::fromValue<QObject*>(nullptr));
    old->setParentItem(nullptr);
    old->deleteLater();
}

} // namespace

class TerminalAutocompletePane final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList rows READ rows NOTIFY rowsChanged)
    Q_PROPERTY(int current READ current NOTIFY currentChanged)
    Q_PROPERTY(QString notice READ notice NOTIFY noticeChanged)
    Q_PROPERTY(QRectF cursorRect READ cursorRect NOTIFY cursorRectChanged)
    Q_PROPERTY(QString inlineHint READ inlineHint NOTIFY inlineHintChanged)
    Q_PROPERTY(QFont terminalFont READ terminalFont NOTIFY hintStyleChanged)
    Q_PROPERTY(QColor hintColor READ hintColor CONSTANT)

public:
    TerminalAutocompletePane(TerminalAutocomplete& owner, TerminalPane& pane, PaneId paneId,
                             TerminalAutocomplete::PaneSettings settings, bool hasCredentialsProvider,
                             QObject* parent = nullptr)
        : QObject(parent), owner_(owner), pane_(&pane), view_(&pane.view()), paneId_(paneId),
          settings_(settings), hasCredentialsProvider_(hasCredentialsProvider)
    {
        debounceTimer_.setSingleShot(true);
        debounceTimer_.setInterval(autoTriggerDelayMs);
        connect(&debounceTimer_, &QTimer::timeout, this, &TerminalAutocompletePane::onDebounceTimeout);

        passwordDebounceTimer_.setSingleShot(true);
        passwordDebounceTimer_.setInterval(passwordTriggerDelayMs);
        connect(&passwordDebounceTimer_, &QTimer::timeout, this, &TerminalAutocompletePane::onPasswordDebounceTimeout);

        view_->installEventFilter(this);
        connect(view_, &terminal_view::TerminalView::cursorMoved, this, &TerminalAutocompletePane::scheduleCursorCheck);
        connect(view_, &terminal_view::TerminalView::scrolled, this, &TerminalAutocompletePane::updateGeometryOnly);
        connect(view_, &terminal_view::TerminalView::markingChanged, this, [this] {
            if (view_ && view_->marking())
                dismiss();
        });
        connect(&pane, &QQuickItem::widthChanged, this, &TerminalAutocompletePane::updateGeometryOnly);
        connect(&pane, &QQuickItem::heightChanged, this, &TerminalAutocompletePane::updateGeometryOnly);
        connect(&pane.session(), &TerminalSession::commandFinished, this, &TerminalAutocompletePane::onCommandFinished);
        connect(&pane.session(), &TerminalSession::ended, this, &TerminalAutocompletePane::resetForReconnect);
        connect(&pane.session(), &TerminalSession::retryScheduled, this, &TerminalAutocompletePane::resetForReconnect);
        connect(&pane.session(), &TerminalSession::started, this, &TerminalAutocompletePane::resetForReconnect);
    }

    ~TerminalAutocompletePane() override
    {
        QObject::disconnect(destroyedConn_);
        debounceTimer_.stop();
        passwordDebounceTimer_.stop();
        if (view_)
            view_->removeEventFilter(this);
        if (pane_)
            pane_->setAutocompleteState(false, false);
        delete popup_;
        delete hint_;
        releaseSession();
    }

    void watchDestruction(std::function<void()> onDestroyed)
    {
        destroyedConn_ = connect(pane_, &QObject::destroyed, &owner_, [this, fn = std::move(onDestroyed)] {
            pane_ = nullptr;
            view_ = nullptr;
            fn();
        });
    }

    [[nodiscard]] bool hasSession() const noexcept { return sessionId_ != 0; }
    [[nodiscard]] bool popupShown() const noexcept { return popup_ && popup_->isVisible() && popup_->width() > 0 && popup_->height() > 0; }
    [[nodiscard]] bool hintShown() const noexcept { return hint_ && !inlineHint_.isEmpty() && anchor_ && !expectedEcho_ && hint_->isVisible() && hint_->width() > 0; }
    [[nodiscard]] bool hasSelectableCandidate() const noexcept
    {
        if (!popupShown() || expectedEcho_)
            return false;
        if (passwordAnchor_)
            return current_ >= 0 && current_ < passwordCredentials_.size();
        return anchor_ && current_ >= 0 && current_ < candidates_.size();
    }

    [[nodiscard]] bool canOpenManual()
    {
        if (imeComposing_)
            return false;
        const Snapshot snap = readSnapshot(true);
        updateEchoObservation(snap);
        if (canOfferPassword(snap, /*manual=*/true)) {
            const TerminalAutocomplete::PaneBinding binding = owner_.bindPane(pane_, paneId_);
            if (!binding.host.isEmpty() && binding.listCredentials && binding.sendCredential
                && !binding.listCredentials().isEmpty()) {
                return true;
            }
        }
        if (!snap.usable())
            return false;
        if (expectedEcho_) {
            if (snap.commandLine->start != expectedEcho_->start)
                expectedEcho_.reset();
            else if (!echoMatches(snap))
                return false;
            else
                expectedEcho_.reset();
        }
        return true;
    }

    [[nodiscard]] QVariantList rows() const { return rows_; }
    [[nodiscard]] int current() const { return current_; }
    [[nodiscard]] QString notice() const { return notice_; }
    [[nodiscard]] QRectF cursorRect() const { return cursorRect_; }
    [[nodiscard]] QString inlineHint() const { return inlineHint_; }
    [[nodiscard]] QFont terminalFont() const { return view_ ? view_->font() : QFont(); }
    [[nodiscard]] QColor hintColor() const { return {0x7f, 0x7f, 0x7f}; }

    void updateSettings(const TerminalAutocomplete::PaneSettings& settings, bool hasCredentialsProvider)
    {
        const bool credsChanged = hasCredentialsProvider_ != hasCredentialsProvider;
        hasCredentialsProvider_ = hasCredentialsProvider;
        if (settings_ == settings && !credsChanged)
            return;
        settings_ = settings;
        if (!settings_.passwordSource || !hasCredentialsProvider_) {
            passwordDebounceTimer_.stop();
            if (passwordAnchor_)
                closePopup();
        }
        if (!settings_.inlineHint)
            setInlineHint({}, {});
        if (settings_.manualOnly && popup_ && !manualPopup_)
            closePopup();
        if (settings_.shellIntegration == TerminalAutocomplete::ShellIntegrationMode::Off) {
            passwordDebounceTimer_.stop();
            if (!manualPopup_)
                closePopup();
            setInlineHint({}, {});
        }
        if (!passwordAnchor_ && (popup_ || !inlineHint_.isEmpty()) && !expectedEcho_)
            refresh(manualPopup_, popup_ != nullptr, readSnapshot(manualPopup_));
        emit hintStyleChanged();
    }

    void onExternalProvidersChanged()
    {
        if (passwordAnchor_ || expectedEcho_)
            return;
        if (popup_ || !inlineHint_.isEmpty() || pendingQuery_) {
            const bool manual = pendingQuery_ ? pendingQuery_->manual : manualPopup_;
            const bool allowPopup = pendingQuery_ ? pendingQuery_->allowPopup : (popup_ != nullptr);
            refresh(manual, allowPopup, readSnapshot(manual));
        }
    }

    void resetSession()
    {
        dismiss();
        if (completion_)
            disconnect(completion_, &CommandCompletion::updated, this, &TerminalAutocompletePane::onCompletionUpdated);
        completion_ = nullptr;
        sessionId_ = 0;
    }

    void openManual()
    {
        const Snapshot snap = readSnapshot(true);
        updateEchoObservation(snap);
        if (canOfferPassword(snap, /*manual=*/true)) {
            debounceTimer_.stop();
            passwordDebounceTimer_.stop();
            pendingQuery_.reset();
            dismissedPasswordPrompt_.reset();
            if (openPasswordPopup(snap, /*manual=*/true))
                return;
        }
        if (!canOpenManual())
            return;
        debounceTimer_.stop();
        passwordDebounceTimer_.stop();
        pendingQuery_.reset();
        refresh(true, true, readSnapshot(true));
    }

    void moveSelection(int delta)
    {
        const qsizetype count = passwordAnchor_ ? passwordCredentials_.size() : candidates_.size();
        if (!popupShown() || count == 0)
            return;
        userNavigated_ = true;
        setCurrent(std::clamp(current_ < 0 ? 0 : current_ + delta, 0, int(count) - 1));
    }

    Q_INVOKABLE void activate(int index)
    {
        if (passwordAnchor_) {
            if (index >= 0 && index < passwordCredentials_.size())
                (void)acceptPassword(index);
            return;
        }
        if (!anchor_ || expectedEcho_) {
            clearResults();
            return;
        }
        if (index >= 0 && index < candidates_.size())
            acceptCandidate(candidates_.at(index));
    }

    bool acceptCurrent()
    {
        if (!hasSelectableCandidate())
            return false;
        return passwordAnchor_ ? acceptPassword(current_) : acceptCandidate(candidates_.at(current_));
    }
    bool acceptInlineHint() { return hintShown() && inlineCandidate_ && acceptCandidate(*inlineCandidate_); }
    Q_INVOKABLE void close()
    {
        if (passwordAnchor_)
            dismissedPasswordPrompt_ = RowKey{passwordAnchor_->absoluteRow, passwordAnchor_->rowText};
        dismiss();
    }

    void dismiss()
    {
        debounceTimer_.stop();
        passwordDebounceTimer_.stop();
        expectedEcho_.reset();
        manualPopup_ = false;
        userNavigated_ = false;
        if (completion_ && sessionId_ != 0)
            completion_->cancelPending(sessionId_);
        clearResults();
    }

signals:
    void rowsChanged();
    void currentChanged();
    void noticeChanged();
    void cursorRectChanged();
    void inlineHintChanged();
    void hintStyleChanged();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (!view_ || watched != view_)
            return false;
        if (event->type() == QEvent::KeyPress) {
            const auto* keyEvent = static_cast<QKeyEvent*>(event);
            const int key = keyEvent->key();
            if (isPassiveKey(key))
                return false;
            if (imeComposing_) {
                dismiss();
                return false;
            }
            if (key == Qt::Key_Return || key == Qt::Key_Enter) {
                pendingEchoCheck_.reset();
                dismissedPasswordPrompt_.reset();
                dismiss();
                return false;
            }
            if (passwordAnchor_) {
                const Snapshot cur = readSnapshot(true);
                if (!isControlShortcut(*keyEvent) && !keyEvent->text().isEmpty() && keyEvent->text().front().isPrint()) {
                    recordPendingEcho(cur, keyEvent->text());
                    typedPasswordRow_ = cur.absoluteRow;
                }
                dismiss();
                return false;
            }
            if (key == Qt::Key_Backspace)
                noteEdit({}, 1, 0);
            else if (key == Qt::Key_Delete)
                noteEdit({}, 0, 1);
            else if (!isControlShortcut(*keyEvent) && !keyEvent->text().isEmpty() && keyEvent->text().front().isPrint())
                noteEdit(keyEvent->text(), 0, 0);
            else
                dismiss();
        } else if (event->type() == QEvent::InputMethod) {
            const auto* imEvent = static_cast<QInputMethodEvent*>(event);
            const QString committed = imEvent->commitString();
            imeComposing_ = !imEvent->preeditString().isEmpty();
            if (imeComposing_) {
                if (passwordAnchor_ && !committed.isEmpty()) {
                    const Snapshot cur = readSnapshot(true);
                    recordPendingEcho(cur, committed);
                    typedPasswordRow_ = cur.absoluteRow;
                }
                dismiss();
                return false;
            }
            if (!committed.isEmpty()) {
                if (passwordAnchor_) {
                    const Snapshot cur = readSnapshot(true);
                    recordPendingEcho(cur, committed);
                    typedPasswordRow_ = cur.absoluteRow;
                    dismiss();
                } else {
                    noteEdit(committed, 0, 0);
                }
            }
        } else if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::FocusOut) {
            if (event->type() == QEvent::FocusOut)
                imeComposing_ = false;
            dismiss();
        }
        return false;
    }

private:
    struct ExpectedEcho {
        QPoint start;
        QString left;
        QString right;
        bool integrated = false;
        bool manual = false;
        bool allowPopup = false;
        bool fromAcceptance = false;
    };
    struct Snapshot {
        std::optional<terminal_core::CommandLine> commandLine;
        QString right;
        std::optional<terminal_core::CommandLine> cursorRow;
        QString cursorRowRight;
        qint64 absoluteRow = -1;
        terminal_core::Cursor cursor;
        QRectF cursorRect;
        bool cursorInView = false;
        bool integratedPrompt = false;
        bool localEcho = false;
        bool passwordPrompt = false;
        bool adjacentRight = false;
        [[nodiscard]] bool usable() const noexcept { return commandLine && cursorInView && !passwordPrompt && !adjacentRight; }
        [[nodiscard]] bool usableForPassword() const noexcept
        {
            return cursorRow && cursorInView && cursorRowRight.isEmpty()
                && !integratedPrompt && !localEcho
                && CommandCompletion::manualPromptEnd(cursorRow->text) == 0
                && looksLikePasswordPrompt(cursorRow->text)
                && !cursorRow->text.contains(u"'s password"); // ssh asks so for another server.
        }
    };
    struct RowKey {
        qint64 absoluteRow = -1;
        QString text;
        friend bool operator==(const RowKey&, const RowKey&) = default;
    };
    struct PendingEchoCheck {
        qint64 absoluteRow = -1;
        int columnBefore = 0;
        QString rowBefore;
        QString typed;
    };
    struct PasswordAnchor {
        qint64 absoluteRow = -1;
        QString rowText;
        terminal_core::Cursor cursor;
        QString host;
        friend bool operator==(const PasswordAnchor&, const PasswordAnchor&) = default;
    };
    struct Anchor {
        terminal_core::CommandLine line;
        QString right;
        terminal_core::Cursor cursor;
        friend bool operator==(const Anchor&, const Anchor&) = default;
    };
    struct PendingQuery {
        terminal_core::CommandLine line;
        QString right;
        bool manual = false;
        bool allowPopup = false;
    };

    [[nodiscard]] bool echoMatches(const Snapshot& snap) const
    {
        return snap.commandLine && expectedEcho_ && snap.commandLine->text == expectedEcho_->left
            && snap.right == expectedEcho_->right;
    }

    [[nodiscard]] bool canOfferPassword(const Snapshot& snap, bool manual) const
    {
        if (!settings_.passwordSource || !hasCredentialsProvider_ || !snap.usableForPassword())
            return false;
        if (observedEchoRow_ == snap.absoluteRow || typedPasswordRow_ == snap.absoluteRow)
            return false;
        if (!manual && dismissedPasswordPrompt_
            && dismissedPasswordPrompt_->absoluteRow == snap.absoluteRow
            && dismissedPasswordPrompt_->text == snap.cursorRow->text) {
            return false;
        }
        return true;
    }

    void recordPendingEcho(const Snapshot& cur, const QString& text)
    {
        if (!cur.cursorRow || text.isEmpty())
            return;
        if (pendingEchoCheck_ && pendingEchoCheck_->absoluteRow == cur.absoluteRow
            && pendingEchoCheck_->rowBefore == cur.cursorRow->text) {
            pendingEchoCheck_->typed += text;
        } else {
            pendingEchoCheck_ = PendingEchoCheck{cur.absoluteRow, cur.cursor.column, cur.cursorRow->text, text};
        }
    }

    Snapshot readSnapshot(bool manual) const
    {
        Snapshot snap;
        if (!pane_ || !view_ || !pane_->session().acceptsInput() || pane_->session().connecting()
            || pane_->session().broadcasting() || view_->marking()) {
            return snap;
        }
        const int rowPx = std::max(1, view_->rowPixels());
        const qint64 deltaRows = (view_->pixelsBelow() + rowPx - 1) / rowPx;
        const int visibleRows = view_->gridSize().rows;

        pane_->session().terminal()->access([&](terminal_core::Terminal& terminal) {
            snap.cursor = terminal.cursor();
            snap.absoluteRow = terminal.bufferSize().historyRows + snap.cursor.row;
            const qint64 viewportRow = qint64(snap.cursor.row) + deltaRows;
            snap.cursorInView = viewportRow >= 0 && viewportRow < visibleRows;
            if (snap.cursorInView)
                snap.cursorRect = view_->cellRectangle(snap.cursor.column, int(viewportRow));
            snap.localEcho = terminal.localEcho();
            snap.cursorRow = terminal.cursorRowLine();
            snap.cursorRowRight = terminal.cursorRowAfterCursor();

            const auto integratedLine = terminal.commandLine(false);
            snap.integratedPrompt = integratedLine.has_value();

            if (settings_.shellIntegration == TerminalAutocomplete::ShellIntegrationMode::Off) {
                // Still respect PromptInput's running-command and alternate-screen guards even when
                // shell integration text is ignored, while keeping cursorRow available for manual passwords.
                if (manual && terminal.commandLine(true).has_value()) {
                    snap.commandLine = snap.cursorRow;
                    snap.right = snap.cursorRowRight;
                    snap.passwordPrompt = snap.cursorRow && looksLikePasswordPrompt(snap.cursorRow->text);
                }
            } else {
                snap.commandLine = manual ? terminal.commandLine(true) : integratedLine;
                if (snap.commandLine) {
                    snap.passwordPrompt = looksLikePasswordPrompt(terminal.promptText(manual));
                    snap.right = terminal.commandLineAfterCursor(manual);
                }
            }
            snap.adjacentRight = !snap.right.isEmpty() && !snap.right.front().isSpace();
        });
        if (snap.cursorInView && snap.cursorRect.isValid()) {
            const QRectF bounds = view_->boundingRect();
            snap.cursorInView = snap.cursorRect.bottom() > bounds.top() && snap.cursorRect.top() < bounds.bottom();
        }
        return snap;
    }

    void noteEdit(const QString& insertText, int backspaces, int deletes)
    {
        // Any input invalidates previously computed candidates immediately so stale items
        // can never be accepted while echo is still in flight.
        anchor_.reset();
        pendingQuery_.reset();
        passwordDebounceTimer_.stop();
        if (completion_ && sessionId_ != 0)
            completion_->cancelPending(sessionId_);

        const Snapshot cur = readSnapshot(true);
        updateEchoObservation(cur);
        if (!insertText.isEmpty()) {
            recordPendingEcho(cur, insertText);
            if (cur.usableForPassword())
                typedPasswordRow_ = cur.absoluteRow;
        }
        if (!cur.commandLine || cur.passwordPrompt) {
            expectedEcho_.reset();
            clearResults();
            return;
        }
        if (!expectedEcho_ || expectedEcho_->start != cur.commandLine->start) {
            const bool manual = popup_ != nullptr && manualPopup_;
            const bool allowPopup = popup_ != nullptr || (cur.commandLine->integrated && !settings_.manualOnly);
            expectedEcho_ = ExpectedEcho{cur.commandLine->start, cur.commandLine->text, cur.right,
                                         cur.commandLine->integrated, manual, allowPopup, false};
        } else if (expectedEcho_->fromAcceptance) {
            expectedEcho_->fromAcceptance = false;
            expectedEcho_->allowPopup = expectedEcho_->integrated && !settings_.manualOnly;
        }
        for (int i = 0; i < backspaces; ++i)
            trimCodePoint(expectedEcho_->left, false);
        for (int i = 0; i < deletes; ++i)
            trimCodePoint(expectedEcho_->right, true);
        expectedEcho_->left += insertText;

        updateContextKeys();
        if (expectedEcho_->allowPopup || (expectedEcho_->integrated && settings_.inlineHint))
            debounceTimer_.start();
    }

    QString currentDirectory() const
    {
        if (!pane_)
            return {};
        if (const QString reported = pane_->session().reportedDirectory(); !reported.isEmpty())
            return reported;
        return owner_.windows_.paneOptions(paneId_).state.value(u"directory"_s).toString();
    }

    void updateContextKeys()
    {
        if (pane_)
            pane_->setAutocompleteState(popupShown(), hintShown());
    }

    void setCursorRect(const QRectF& rect)
    {
        if (cursorRect_ != rect) {
            cursorRect_ = rect;
            emit cursorRectChanged();
        }
    }

    void setCurrent(int index)
    {
        if (current_ != index) {
            current_ = index;
            emit currentChanged();
        }
    }

    QQuickItem* createOverlay(const QString& name, QVariantMap props, qreal z)
    {
        if (!pane_)
            return nullptr;
        props.insert(u"autocomplete"_s, QVariant::fromValue<QObject*>(this));
        QQuickItem* item = createPage(owner_.engine_, name, props);
        if (!item)
            return nullptr;
        item->setParent(this);
        item->setParentItem(pane_);
        item->setZ(z);
        for (const auto signal : {&QQuickItem::visibleChanged, &QQuickItem::widthChanged, &QQuickItem::heightChanged})
            connect(item, signal, this, &TerminalAutocompletePane::updateContextKeys);
        return item;
    }

    void closePopup()
    {
        candidates_.clear();
        passwordCredentials_.clear();
        passwordAnchor_.reset();
        rows_.clear();
        notice_.clear();
        current_ = -1;
        destroyOverlay(popup_);
        updateContextKeys();
    }

    void setInlineHint(QString text, std::optional<CommandCompletion::Candidate> candidate)
    {
        if (inlineHint_ == text && inlineCandidate_ == candidate && (text.isEmpty() == (hint_ == nullptr)))
            return;
        inlineHint_ = std::move(text);
        inlineCandidate_ = std::move(candidate);
        if (inlineHint_.isEmpty()) {
            destroyOverlay(hint_);
        } else if (!hint_) {
            hint_ = createOverlay(u"TerminalAutocompleteHint"_s, {}, 5);
            if (!hint_) {
                inlineHint_.clear();
                inlineCandidate_.reset();
            }
        }
        emit inlineHintChanged();
        updateContextKeys();
    }

    void clearResults()
    {
        anchor_.reset();
        pendingQuery_.reset();
        closePopup();
        setInlineHint({}, {});
    }

    bool ensureSession()
    {
        if (sessionId_ != 0 && completion_)
            return true;
        if (!pane_)
            return false;
        const auto [completion, id] = owner_.acquireSession(pane_, paneId_);
        if (!completion || id == 0)
            return false;
        completion_ = completion;
        sessionId_ = id;
        connect(completion_, &CommandCompletion::updated, this, &TerminalAutocompletePane::onCompletionUpdated, Qt::UniqueConnection);
        return true;
    }

    void releaseSession()
    {
        if (completion_)
            disconnect(completion_, &CommandCompletion::updated, this, &TerminalAutocompletePane::onCompletionUpdated);
        const CommandCompletion::SessionId id = std::exchange(sessionId_, 0);
        completion_ = nullptr;
        if (id != 0)
            owner_.releaseSession(id);
    }

    void resetForReconnect()
    {
        shownNotice_.clear();
        imeComposing_ = false;
        observedEchoRow_ = -1;
        typedPasswordRow_ = -1;
        pendingEchoCheck_.reset();
        dismissedPasswordPrompt_.reset();
        dismiss();
        releaseSession();
    }

    bool openPasswordPopup(const Snapshot& snap, bool manual)
    {
        if (!pane_ || !view_ || !canOfferPassword(snap, manual)) {
            closePopup();
            return false;
        }
        const TerminalAutocomplete::PaneBinding binding = owner_.bindPane(pane_, paneId_);
        if (binding.host.isEmpty() || !binding.listCredentials || !binding.sendCredential) {
            closePopup();
            return false;
        }
        const QList<TerminalAutocomplete::SavedCredential> creds = binding.listCredentials();
        if (creds.isEmpty()) {
            closePopup();
            return false;
        }
        anchor_.reset();
        pendingQuery_.reset();
        candidates_.clear();
        setInlineHint({}, {});
        setCursorRect(snap.cursorRect);

        manualPopup_ = manual;
        passwordCredentials_ = creds;
        passwordAnchor_ = PasswordAnchor{snap.absoluteRow, snap.cursorRow->text, snap.cursor, binding.host};
        QVariantList nextRows;
        nextRows.reserve(creds.size());
        for (const TerminalAutocomplete::SavedCredential& cred : creds) {
            nextRows.append(QVariantMap{
                {u"text"_s, cred.label},
                {u"richText"_s, cred.label.toHtmlEscaped()},
                {u"detail"_s, cred.detail},
                {u"symbol"_s, u"key"_s},
            });
        }
        rows_ = std::move(nextRows);
        const bool noticeChangedNow = !notice_.isEmpty();
        notice_.clear();
        if (!popup_) {
            popup_ = createOverlay(u"TerminalAutocompletePopup"_s,
                                   {{u"terminal"_s, QVariant::fromValue<QQuickItem*>(view_)}}, 10);
            if (!popup_) {
                closePopup();
                return false;
            }
        }
        emit rowsChanged();
        // A list that came by itself has nothing chosen: whoever presses Tab for
        // something else must not send a password.
        setCurrent(manual ? 0 : -1);
        if (noticeChangedNow)
            emit noticeChanged();
        updateContextKeys();
        return true;
    }

    bool acceptPassword(int index)
    {
        if (!pane_ || !view_ || !pane_->session().acceptsInput() || pane_->session().broadcasting()
            || view_->marking() || !passwordAnchor_ || expectedEcho_
            || index < 0 || index >= passwordCredentials_.size()) {
            return false;
        }
        const PasswordAnchor expected = *passwordAnchor_;
        const Snapshot snap = readSnapshot(true);
        if (!canOfferPassword(snap, /*manual=*/true)
            || snap.absoluteRow != expected.absoluteRow
            || snap.cursorRow->text != expected.rowText
            || snap.cursor != expected.cursor) {
            dismiss();
            return false;
        }
        const TerminalAutocomplete::PaneBinding binding = owner_.bindPane(pane_, paneId_);
        if (binding.host != expected.host || !binding.sendCredential) {
            dismiss();
            return false;
        }
        const QString credId = passwordCredentials_.at(index).id;
        dismissedPasswordPrompt_ = RowKey{snap.absoluteRow, snap.cursorRow->text};
        dismiss();
        return binding.sendCredential(credId);
    }

    void refresh(bool manual, bool allowPopup, const Snapshot& snap)
    {
        if (!pane_ || !snap.usable() || (!manual && (!snap.commandLine->integrated || snap.commandLine->text.isEmpty()))
            || !ensureSession()) {
            clearResults();
            return;
        }
        passwordCredentials_.clear();
        passwordAnchor_.reset();
        setCursorRect(snap.cursorRect);
        QList<CommandCompletion::Snippet> snippets;
        if (owner_.snippets_.list && settings_.sources.testFlag(CommandCompletion::Source::Snippets)) {
            for (const Snippet& snippet : owner_.snippets_.list(*pane_))
                snippets.append({snippet.name, snippet.text});
        }
        const CommandCompletion::Result result = completion_->complete(sessionId_, {
            .commandLine = snap.commandLine,
            .textAfterCursor = snap.right,
            .directory = currentDirectory(),
            .sources = settings_.sources,
            .snippets = std::move(snippets),
            .manual = manual,
            .broadcasting = pane_->session().broadcasting(),
            .limit = maxPopupCandidates,
        });
        if (!anchor_ || anchor_->line.text != snap.commandLine->text)
            userNavigated_ = false;
        anchor_ = Anchor{*snap.commandLine, snap.right, snap.cursor};
        if (result.pending)
            pendingQuery_ = PendingQuery{*snap.commandLine, snap.right, manual, allowPopup};
        else
            pendingQuery_.reset();

        // Inline hint always shows the remaining suffix of the top candidate at line end.
        QString nextHint;
        std::optional<CommandCompletion::Candidate> nextHintCand;
        if (settings_.inlineHint && snap.right.isEmpty() && !result.candidates.isEmpty()) {
            const CommandCompletion::Candidate& top = result.candidates.first();
            // A snippet may have something to fill in and is known by its name.
            if (top.kind != CommandCompletion::Candidate::Kind::Snippet && top.replaceOffset + top.replaceLength == snap.commandLine->text.size()) {
                const auto acc = CommandCompletion::computeAcceptance(snap.commandLine->text, top);
                if (acc.backspaces == 0 && !acc.text.isEmpty()) {
                    nextHint = acc.text;
                    nextHintCand = top;
                }
            }
        }
        setInlineHint(std::move(nextHint), std::move(nextHintCand));

        if (!allowPopup) {
            closePopup();
            return;
        }
        updatePopup(result, manual);
    }

    void updatePopup(const CommandCompletion::Result& result, bool manual)
    {
        const bool showNotice = !result.notice.isEmpty() && (manual || shownNotice_ != result.notice);
        if (result.candidates.isEmpty() && !showNotice) {
            closePopup();
            return;
        }
        if (!result.notice.isEmpty())
            shownNotice_ = result.notice;

        manualPopup_ = manual;
        const QString prevSelected = (userNavigated_ && current_ >= 0 && current_ < candidates_.size())
            ? candidates_.at(current_).text : QString();
        candidates_ = result.candidates;
        QVariantList nextRows;
        nextRows.reserve(candidates_.size());
        int restored = -1;
        for (qsizetype i = 0; i < candidates_.size(); ++i) {
            const CommandCompletion::Candidate& item = candidates_.at(i);
            if (restored < 0 && !prevSelected.isEmpty() && item.text == prevSelected)
                restored = int(i);
            nextRows.append(QVariantMap{
                {u"text"_s, item.text},
                {u"richText"_s, formatRichText(item.text, item.matchRanges)},
                {u"detail"_s, item.detail},
                {u"symbol"_s, symbolForKind(item.kind)},
            });
        }
        rows_ = std::move(nextRows);
        const bool noticeChangedNow = notice_ != result.notice;
        notice_ = result.notice;

        if (!popup_) {
            popup_ = createOverlay(u"TerminalAutocompletePopup"_s,
                                   {{u"terminal"_s, QVariant::fromValue<QQuickItem*>(view_)}}, 10);
            if (!popup_) {
                closePopup();
                return;
            }
        }
        emit rowsChanged();
        setCurrent(candidates_.isEmpty() ? -1 : (restored >= 0 ? restored : 0));
        if (noticeChangedNow)
            emit noticeChanged();
        updateContextKeys();
    }

    bool acceptCandidate(const CommandCompletion::Candidate& candidate)
    {
        if (!pane_ || !view_ || !pane_->session().acceptsInput() || view_->marking() || !anchor_ || expectedEcho_)
            return false;
        const Anchor expected = *anchor_;
        const Snapshot snap = readSnapshot(manualPopup_);
        if (!snap.usable() || *snap.commandLine != expected.line || snap.right != expected.right
            || snap.cursor != expected.cursor
            || candidate.replaceOffset < 0 || candidate.replaceLength < 0
            || candidate.replaceOffset + candidate.replaceLength > snap.commandLine->text.size()) {
            dismiss();
            return false;
        }
        if (candidate.kind == CommandCompletion::Candidate::Kind::Snippet) {
            const Snippet snippet{.name = candidate.text, .text = candidate.insertText};
            const qsizetype typed = snap.commandLine->text.sliced(candidate.replaceOffset, candidate.replaceLength).toUcs4().size();
            dismiss();
            return owner_.snippets_.insert(paneId_, snippet, typed);
        }
        const auto acc = CommandCompletion::computeAcceptance(snap.commandLine->text, candidate);
        QString expectedLeft = snap.commandLine->text;
        expectedLeft.replace(candidate.replaceOffset, candidate.replaceLength, candidate.insertText);
        const ExpectedEcho postAccept{
            .start = snap.commandLine->start,
            .left = std::move(expectedLeft),
            .right = snap.right,
            .integrated = snap.commandLine->integrated,
            .manual = false,
            .allowPopup = false,
            .fromAcceptance = true,
        };
        dismiss();
        if (acc.backspaces == 0 && acc.text.isEmpty())
            return false;
        expectedEcho_ = postAccept;
        pane_->session().terminal()->access([&](terminal_core::Terminal& terminal) {
            for (qsizetype i = 0; i < acc.backspaces; ++i)
                terminal.sendKey({terminal_core::KeyInput::Action::Press, Qt::Key_Backspace});
            if (!acc.text.isEmpty())
                terminal.sendText(acc.text);
            terminal.scrollToBottom();
            terminal.clearSelection();
        });
        pane_->session().terminal()->notifyChanged();
        return true;
    }

    [[nodiscard]] bool wantsPasswordWatch() const noexcept
    {
        return settings_.passwordSource && !settings_.manualOnly && hasCredentialsProvider_
            && settings_.shellIntegration != TerminalAutocomplete::ShellIntegrationMode::Off;
    }

    void onDebounceTimeout()
    {
        if (imeComposing_ || !view_ || !view_->hasActiveFocus()) {
            dismiss();
            return;
        }
        bool manual = popup_ != nullptr && manualPopup_;
        bool allowPopup = popup_ != nullptr || !settings_.manualOnly;
        const Snapshot snap = readSnapshot(manual || expectedEcho_.has_value());
        if (expectedEcho_) {
            if (snap.commandLine && snap.commandLine->start != expectedEcho_->start) {
                expectedEcho_.reset();
            } else if (!echoMatches(snap)) {
                // Slow echo or echo-off prompt: close any stale popup and keep waiting for echo.
                closePopup();
                setInlineHint({}, {});
                return;
            } else {
                manual = expectedEcho_->manual;
                allowPopup = expectedEcho_->allowPopup;
                expectedEcho_.reset();
            }
        }
        refresh(manual, allowPopup, snap);
    }

    void onPasswordDebounceTimeout()
    {
        if (imeComposing_ || !view_ || !view_->hasActiveFocus() || expectedEcho_ || popup_ || !wantsPasswordWatch())
            return;
        const Snapshot snap = readSnapshot(true);
        updateEchoObservation(snap);
        if (canOfferPassword(snap, /*manual=*/false))
            (void)openPasswordPopup(snap, /*manual=*/false);
    }

    void updateEchoObservation(const Snapshot& snap)
    {
        if (pendingEchoCheck_) {
            if (snap.absoluteRow != pendingEchoCheck_->absoluteRow) {
                pendingEchoCheck_.reset();
            } else if (snap.cursorRow && snap.cursor.column > pendingEchoCheck_->columnBefore
                       && snap.cursorRow->text.size() > pendingEchoCheck_->rowBefore.size()
                       && snap.cursorRow->text.startsWith(pendingEchoCheck_->rowBefore)) {
                const QStringView added = QStringView(snap.cursorRow->text).sliced(pendingEchoCheck_->rowBefore.size());
                if (added.contains(pendingEchoCheck_->typed)) {
                    observedEchoRow_ = snap.absoluteRow;
                    pendingEchoCheck_.reset();
                }
            }
        }
        if (observedEchoRow_ >= 0 && snap.absoluteRow != observedEchoRow_)
            observedEchoRow_ = -1;
        if (typedPasswordRow_ >= 0 && snap.absoluteRow != typedPasswordRow_)
            typedPasswordRow_ = -1;
        if (dismissedPasswordPrompt_
            && (snap.absoluteRow != dismissedPasswordPrompt_->absoluteRow
                || !snap.cursorRow || snap.cursorRow->text != dismissedPasswordPrompt_->text)) {
            dismissedPasswordPrompt_.reset();
        }
    }

    void scheduleCursorCheck()
    {
        if (coalesceScheduled_ || imeComposing_
            || (!expectedEcho_ && !popup_ && inlineHint_.isEmpty() && !pendingQuery_
                && !pendingEchoCheck_ && !wantsPasswordWatch())) {
            return;
        }
        coalesceScheduled_ = true;
        QMetaObject::invokeMethod(this, &TerminalAutocompletePane::handleCursorCheck, Qt::QueuedConnection);
    }

    void handleCursorCheck()
    {
        coalesceScheduled_ = false;
        if (!view_ || imeComposing_)
            return;
        const bool passwordWatch = wantsPasswordWatch();
        // Fast path during streaming output: defer terminal locking until output settles.
        if (!expectedEcho_ && !popup_ && inlineHint_.isEmpty() && !pendingQuery_ && !pendingEchoCheck_) {
            if (passwordWatch && view_->hasActiveFocus())
                passwordDebounceTimer_.start();
            return;
        }

        const Snapshot cur = readSnapshot(true);
        updateEchoObservation(cur);

        if (expectedEcho_) {
            if (!cur.commandLine || cur.commandLine->start != expectedEcho_->start) {
                expectedEcho_.reset();
                clearResults();
                if (passwordWatch && view_->hasActiveFocus())
                    passwordDebounceTimer_.start();
                return;
            }
            if (!echoMatches(cur))
                return;
            const ExpectedEcho echo = std::exchange(expectedEcho_, std::nullopt).value();
            if (!view_->hasActiveFocus() || echo.fromAcceptance)
                return;
            const bool wantsRefresh = echo.allowPopup || (echo.integrated && settings_.inlineHint);
            if (popup_ || !inlineHint_.isEmpty() || (wantsRefresh && !debounceTimer_.isActive())) {
                debounceTimer_.stop();
                refresh(echo.manual, echo.allowPopup, cur);
            }
            return;
        }
        if (passwordAnchor_) {
            if (canOfferPassword(cur, /*manual=*/true)
                && cur.absoluteRow == passwordAnchor_->absoluteRow
                && cur.cursorRow->text == passwordAnchor_->rowText
                && cur.cursor == passwordAnchor_->cursor) {
                setCursorRect(cur.cursorRect);
                return;
            }
            dismiss();
            return;
        }
        if (!popup_ && inlineHint_.isEmpty() && !pendingQuery_) {
            if (passwordWatch && view_->hasActiveFocus())
                passwordDebounceTimer_.start();
            return;
        }
        const bool manual = pendingQuery_ ? pendingQuery_->manual : manualPopup_;
        const Snapshot snap = readSnapshot(manual);
        if (snap.usable() && anchor_ && *snap.commandLine == anchor_->line && snap.right == anchor_->right
            && snap.cursor == anchor_->cursor) {
            setCursorRect(snap.cursorRect);
            return;
        }
        dismiss();
        if (passwordWatch && view_->hasActiveFocus())
            passwordDebounceTimer_.start();
    }

    void updateGeometryOnly()
    {
        if (!popup_ && inlineHint_.isEmpty())
            return;
        const bool manual = pendingQuery_ ? pendingQuery_->manual : manualPopup_;
        const Snapshot snap = readSnapshot(passwordAnchor_.has_value() || manual);
        if (!snap.cursorInView) {
            dismiss();
            return;
        }
        setCursorRect(snap.cursorRect);
    }

    void onCommandFinished(const FinishedCommand& finished)
    {
        dismiss();
        if (settings_.shellIntegration == TerminalAutocomplete::ShellIntegrationMode::Off
            || finished.broadcast || finished.sensitive || finished.command.isEmpty()
            || !settings_.sources.testFlag(CommandCompletion::Source::History) || !ensureSession()) {
            return;
        }
        completion_->record(sessionId_, finished.command, finished.directory, finished.exitCode.value_or(0));
    }

    void onCompletionUpdated(CommandCompletion::SessionId updatedSession)
    {
        if (sessionId_ == 0 || updatedSession != sessionId_ || imeComposing_ || expectedEcho_ || passwordAnchor_
            || !view_ || !view_->hasActiveFocus()) {
            return;
        }
        if (!pendingQuery_ && !popup_ && inlineHint_.isEmpty())
            return;
        const bool manual = pendingQuery_ ? pendingQuery_->manual : manualPopup_;
        const bool allowPopup = pendingQuery_ ? pendingQuery_->allowPopup : (popup_ != nullptr);
        const Snapshot snap = readSnapshot(manual);
        if (pendingQuery_ && (!snap.commandLine || *snap.commandLine != pendingQuery_->line || snap.right != pendingQuery_->right)) {
            pendingQuery_.reset();
            return;
        }
        refresh(manual, allowPopup, snap);
    }

    TerminalAutocomplete& owner_;
    QPointer<TerminalPane> pane_;
    QPointer<terminal_view::TerminalView> view_;
    const PaneId paneId_;
    QMetaObject::Connection destroyedConn_;
    CommandCompletion* completion_ = nullptr;
    CommandCompletion::SessionId sessionId_ = 0;
    TerminalAutocomplete::PaneSettings settings_;
    bool hasCredentialsProvider_ = false;
    QTimer debounceTimer_;
    QTimer passwordDebounceTimer_;
    bool coalesceScheduled_ = false;
    bool imeComposing_ = false;
    bool manualPopup_ = false;
    bool userNavigated_ = false;
    qint64 observedEchoRow_ = -1;
    qint64 typedPasswordRow_ = -1;
    std::optional<PendingEchoCheck> pendingEchoCheck_;
    std::optional<RowKey> dismissedPasswordPrompt_;
    std::optional<PasswordAnchor> passwordAnchor_;
    QList<TerminalAutocomplete::SavedCredential> passwordCredentials_;
    std::optional<ExpectedEcho> expectedEcho_;
    std::optional<Anchor> anchor_;
    std::optional<PendingQuery> pendingQuery_;
    QList<CommandCompletion::Candidate> candidates_;
    QVariantList rows_;
    int current_ = -1;
    QString notice_;
    QString shownNotice_;
    QRectF cursorRect_;
    QString inlineHint_;
    std::optional<CommandCompletion::Candidate> inlineCandidate_;
    QQuickItem* popup_ = nullptr;
    QQuickItem* hint_ = nullptr;
};

void TerminalAutocomplete::declareSettings(SettingsRegistry& settings)
{
    using Kind = SettingDefinition::Kind;
    const auto section = u"terminal/autocomplete"_s;
    settings.addCategory({
        .id = section,
        .title = QCoreApplication::translate("Muxora", "Command autocomplete"),
        .description = QCoreApplication::translate(
            "Muxora",
            "On SSH servers, completion may open one auxiliary exec channel to read bash/zsh/fish history files, list directories when SFTP is not open, and run audited read-only spec commands: %1. Recorded history is stored as plain files under the command-history folder in Muxora's state directory; commands starting with a space are not recorded. Clear it anytime via the Command Palette.")
            .arg(dynamicCommandsSummary()),
    });
    settings.add({.category = section, .id = settingEnabled,
                  .title = QCoreApplication::translate("Muxora", "Enable command autocomplete"),
                  .description = QCoreApplication::translate("Muxora", "Shows command, path and argument suggestions near the cursor. Nothing is loaded while turned off."),
                  .defaultValue = false, .perContent = true});
    settings.add({.category = section, .id = settingTrigger,
                  .title = QCoreApplication::translate("Muxora", "How autocomplete opens"),
                  .kind = Kind::Choice, .defaultValue = u"auto"_s,
                  .choices = {{QCoreApplication::translate("Muxora", "Automatically while typing"), u"auto"_s},
                              {QCoreApplication::translate("Muxora", "Only with the shortcut"), u"manual"_s}},
                  .perContent = true});
    settings.add({.category = section, .id = settingInlineHint,
                  .title = QCoreApplication::translate("Muxora", "Show inline hint"),
                  .description = QCoreApplication::translate("Muxora", "Shows the rest of the top suggestion in gray after the cursor. Press Right to accept it."),
                  .defaultValue = false, .perContent = true});
    settings.add({.category = section, .id = settingSources,
                  .title = QCoreApplication::translate("Muxora", "Autocomplete sources"),
                  .description = QCoreApplication::translate("Muxora", "Allowed values: %1.").arg(allowedSourceNames()),
                  .kind = Kind::Json, .defaultValue = defaultSourcesJson(), .jsonError = validateSources, .perContent = true});
    settings.add({.category = section, .id = settingShellIntegration,
                  .title = QCoreApplication::translate("Muxora", "Shell integration for autocomplete"),
                  .description = QCoreApplication::translate(
                      "Muxora",
                      "Detect uses existing OSC 133 marks. Inject starts bash, zsh and fish with an inline integration script (changing how the shell starts, without modifying user files). Off ignores shell integration and uses Ctrl+Space only."),
                  .kind = Kind::Choice, .defaultValue = u"detect"_s,
                  .choices = {{QCoreApplication::translate("Muxora", "Detect existing integration"), u"detect"_s},
                              {QCoreApplication::translate("Muxora", "Inject automatically"), u"inject"_s},
                              {QCoreApplication::translate("Muxora", "Off"), u"off"_s}},
                  .perContent = true});
    settings.add({.category = section, .id = settingHistoryLimit,
                  .title = QCoreApplication::translate("Muxora", "Recorded commands per host"),
                  .description = QCoreApplication::translate("Muxora", "Oldest unused commands are dropped once a host reaches this limit."),
                  .kind = Kind::Integer, .defaultValue = CommandHistory::defaultMaximumEntries, .minimum = 1, .maximum = 50'000});
}

TerminalAutocomplete::TerminalAutocomplete(WindowManager& windows, QuickWorkspace& workspace, QQmlEngine& engine,
                                           QString historyDirectory, QObject* parent)
    : QObject(parent), windows_(windows), workspace_(workspace), engine_(engine), historyDirectory_(std::move(historyDirectory))
{
    registerCommands();
    connect(&windows_.settings(), &SettingsRegistry::changed, this, [this](const QStringList& changed) {
        if (std::ranges::any_of(changed, [](const QString& id) { return id.startsWith("terminal.autocomplete."_L1); }))
            refreshSettings();
    });
}

TerminalAutocomplete::~TerminalAutocomplete()
{
    destroying_ = true;
    active_.clear();
    completion_.reset();
}

void TerminalAutocomplete::registerProvider(const QString& contentType, Provider provider)
{
    providers_.insert(contentType, std::move(provider));
}

void TerminalAutocomplete::setLuaCompletionQuery(CommandCompletion::QueryExternal query)
{
    luaQuery_ = std::move(query);
    if (completion_)
        completion_->setExternalQuery(luaQuery_);
    for (auto& [_, controller] : active_)
        controller->onExternalProvidersChanged();
}

bool TerminalAutocomplete::injectsShellIntegration(const QJsonObject& own) const
{
    const SettingsRegistry& s = windows_.settings();
    return s.value(settingEnabled, own).toBool()
        && s.value(settingShellIntegration, own).toString() == u"inject";
}

void TerminalAutocomplete::syncPane(TerminalPane* pane, PaneId paneId)
{
    if (!pane)
        return;
    const PaneBinding binding = bindPane(pane, paneId);
    const PaneSettings wanted = readSettings(binding.ownSettings);
    const bool hasCreds = bool(binding.listCredentials) && bool(binding.sendCredential);
    const auto it = active_.find(pane);
    if (!wanted.enabled || binding.host.isEmpty()) {
        if (it != active_.end()) {
            active_.erase(it);
            releaseIfIdle();
        }
        return;
    }
    if (it != active_.end()) {
        it->second->updateSettings(wanted, hasCreds);
        return;
    }
    auto ctrl = std::make_unique<TerminalAutocompletePane>(*this, *pane, paneId, wanted, hasCreds, this);
    ctrl->watchDestruction([this, pane] {
        if (active_.erase(pane) > 0)
            releaseIfIdle();
    });
    active_.emplace(pane, std::move(ctrl));
}

void TerminalAutocomplete::refreshSettings()
{
    if (completion_ && loadedHistoryLimit_ != historyLimit()) {
        for (auto& [_, controller] : active_)
            controller->resetSession();
        completion_.reset();
        loadedHistoryLimit_ = 0;
    }
    const LayoutModel& model = windows_.model();
    for (const WindowId window : model.windowOrder())
        for (const TabId tab : model.orderedTabs(window))
            for (const PaneId paneId : model.panes(tab))
                if (auto* pane = qobject_cast<TerminalPane*>(workspace_.content(paneId)))
                    syncPane(pane, paneId);
    releaseIfIdle();
}

void TerminalAutocomplete::registerCommands()
{
    CommandRegistry& commands = windows_.commands();
    const auto whileVisible = u"terminalFocus && terminalAutocompleteVisible"_s;
    const auto whileHint = u"terminalFocus && terminalAutocompleteInlineHint"_s;
    QStringList skipContent;

    const auto addPaneCommand = [&](const QString& id, const QString& title, QKeySequence key, const QString& when,
                                    std::function<bool(TerminalAutocompletePane&)> enabled,
                                    std::function<bool(TerminalAutocompletePane&)> run) {
        commands.add({
            .id = id, .title = title, .category = u"terminal"_s,
            .enabled = [this, enabled = std::move(enabled)](const CommandContext& ctx) {
                TerminalAutocompletePane* p = activeFor(ctx);
                return p && enabled(*p);
            },
            .execute = [this, run = std::move(run)](const CommandContext& ctx) {
                TerminalAutocompletePane* p = activeFor(ctx);
                return p && run(*p);
            },
        });
        commands.setBindings(id, {{std::move(key), {}, when}});
        skipContent.append(id);
    };

    addPaneCommand(u"terminal.autocomplete.open"_s, QCoreApplication::translate("Muxora", "Open autocomplete"),
                   QKeySequence(Qt::CTRL | Qt::Key_Space), u"terminalFocus && !terminalMarkMode"_s,
                   [](TerminalAutocompletePane& p) { return p.canOpenManual(); },
                   [](TerminalAutocompletePane& p) { p.openManual(); return true; });
    for (const auto& [id, title, key, delta] : std::array<std::tuple<QString, QString, Qt::Key, int>, 2>{{
             {u"terminal.autocomplete.selectNext"_s, QCoreApplication::translate("Muxora", "Autocomplete: select next"), Qt::Key_Down, 1},
             {u"terminal.autocomplete.selectPrevious"_s, QCoreApplication::translate("Muxora", "Autocomplete: select previous"), Qt::Key_Up, -1},
         }}) {
        addPaneCommand(id, title, QKeySequence(key), whileVisible,
                       [](TerminalAutocompletePane& p) { return p.popupShown(); },
                       [delta](TerminalAutocompletePane& p) { p.moveSelection(delta); return true; });
    }
    addPaneCommand(u"terminal.autocomplete.accept"_s, QCoreApplication::translate("Muxora", "Autocomplete: accept"),
                   QKeySequence(Qt::Key_Tab), whileVisible,
                   [](TerminalAutocompletePane& p) { return p.hasSelectableCandidate(); },
                   [](TerminalAutocompletePane& p) { return p.acceptCurrent(); });
    addPaneCommand(u"terminal.autocomplete.close"_s, QCoreApplication::translate("Muxora", "Autocomplete: close"),
                   QKeySequence(Qt::Key_Escape), whileVisible,
                   [](TerminalAutocompletePane& p) { return p.popupShown(); },
                   [](TerminalAutocompletePane& p) { p.close(); return true; });
    addPaneCommand(u"terminal.autocomplete.acceptInlineHint"_s, QCoreApplication::translate("Muxora", "Autocomplete: accept inline hint"),
                   QKeySequence(Qt::Key_Right), whileHint,
                   [](TerminalAutocompletePane& p) { return p.hintShown(); },
                   [](TerminalAutocompletePane& p) { return p.acceptInlineHint(); });

    commands.add({
        .id = u"terminal.autocomplete.clearHistory"_s,
        .title = QCoreApplication::translate("Muxora", "Clear autocomplete history"),
        .category = u"terminal"_s,
        .execute = [this](const CommandContext& ctx) { clearHistory({}, ctx.window); return true; },
    });
    commands.add({
        .id = u"terminal.autocomplete.clearHostHistory"_s,
        .title = QCoreApplication::translate("Muxora", "Clear autocomplete history for current host"),
        .category = u"terminal"_s,
        .enabled = [this](const CommandContext& ctx) {
            auto* pane = qobject_cast<TerminalPane*>(workspace_.content(ctx.pane));
            return pane && !bindPane(pane, ctx.pane).host.isEmpty();
        },
        .execute = [this](const CommandContext& ctx) {
            auto* pane = qobject_cast<TerminalPane*>(workspace_.content(ctx.pane));
            const QString host = pane ? bindPane(pane, ctx.pane).host : QString();
            if (host.isEmpty())
                return false;
            clearHistory(host, ctx.window);
            return true;
        },
    });
    windows_.addCommandsToSkipContent(skipContent);
}

TerminalAutocomplete::PaneSettings TerminalAutocomplete::readSettings(const QJsonObject& own) const
{
    const SettingsRegistry& s = windows_.settings();
    if (!s.value(settingEnabled, own).toBool())
        return {};
    const auto [sources, passwords] = parseSources(s.value(settingSources, own));
    return {
        .enabled = true,
        .manualOnly = s.value(settingTrigger, own).toString() == u"manual",
        .inlineHint = s.value(settingInlineHint, own).toBool(),
        .passwordSource = passwords,
        .shellIntegration = parseShellIntegrationMode(s.value(settingShellIntegration, own).toString()),
        .sources = sources,
    };
}

int TerminalAutocomplete::historyLimit() const
{
    return std::max(1, windows_.settings().value(settingHistoryLimit).toInt());
}

TerminalAutocomplete::PaneBinding TerminalAutocomplete::bindPane(TerminalPane* pane, PaneId paneId) const
{
    const auto it = providers_.constFind(windows_.paneOptions(paneId).contentType);
    return it != providers_.cend() && *it ? (*it)(pane, paneId) : PaneBinding{};
}

std::pair<CommandCompletion*, CommandCompletion::SessionId> TerminalAutocomplete::acquireSession(
    TerminalPane* pane, PaneId paneId)
{
    if (!active_.contains(pane))
        return {nullptr, 0};
    const PaneBinding binding = bindPane(pane, paneId);
    if (binding.host.isEmpty() || !binding.makeSession)
        return {nullptr, 0};
    if (!completion_) {
        loadedHistoryLimit_ = historyLimit();
        completion_ = std::make_unique<CommandCompletion>(historyDirectory_, loadedHistoryLimit_);
        if (luaQuery_)
            completion_->setExternalQuery(luaQuery_);
    }
    CommandCompletion::Session session = binding.makeSession();
    if (session.paneId.isEmpty())
        session.paneId = paneId.toString(QUuid::WithoutBraces);
    return {completion_.get(), completion_->addSession(std::move(session))};
}

void TerminalAutocomplete::releaseSession(CommandCompletion::SessionId id)
{
    if (completion_ && id != 0)
        completion_->removeSession(id);
    if (!destroying_)
        releaseIfIdle();
}

void TerminalAutocomplete::releaseIfIdle()
{
    if (std::ranges::any_of(active_, [](const auto& p) { return p.second && p.second->hasSession(); }))
        return;
    const bool wasLoaded = completion_ != nullptr;
    completion_.reset();
    loadedHistoryLimit_ = 0;
    if (wasLoaded)
        emit released();
}

TerminalAutocompletePane* TerminalAutocomplete::activeFor(const CommandContext& context) const
{
    if (active_.empty())
        return nullptr;
    auto* pane = qobject_cast<TerminalPane*>(workspace_.content(context.pane));
    const auto it = pane ? active_.find(pane) : active_.end();
    return it == active_.end() ? nullptr : it->second.get();
}

void TerminalAutocomplete::clearHistory(const QString& host, WindowId window)
{
    for (auto& [_, controller] : active_)
        controller->dismiss();

    const QPointer<TerminalAutocomplete> self(this);
    auto report = [self, host, window](const QString& error) {
        if (!self)
            return;
        const QString status = !error.isEmpty()
            ? QCoreApplication::translate("Muxora", "Could not clear autocomplete history: %1").arg(error)
            : host.isEmpty()
            ? QCoreApplication::translate("Muxora", "Autocomplete history cleared.")
            : QCoreApplication::translate("Muxora", "Autocomplete history cleared for this host.");
        self->windows_.setStatus(window, status);
    };
    if (completion_) {
        if (host.isEmpty())
            completion_->clearHistory(std::move(report));
        else
            completion_->clearHostHistory(host, std::move(report));
    } else {
        CommandCompletion::clearHistoryFilesAsync(historyDirectory_, host, std::move(report));
    }
}

} // namespace muxora

#include "terminal_autocomplete.moc"
