#include "transfers_page.hpp"

#include "files/local_files.hpp"

#include <QCoreApplication>
#include <QLocale>
#include <QPointer>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

using State = TransferQueue::State;
using Status = TransferQueue::Status;

enum Role { NameRole = Qt::UserRole, ToRole, StateRole, DetailRole, ProgressRole, UploadRole, FailedRole, PausedRole };

QString size(quint64 bytes)
{
    return QLocale().formattedDataSize(qint64(bytes), 1, QLocale::DataSizeTraditionalFormat);
}

QString stateText(const Status& status)
{
    switch (status.state) {
    case State::Waiting: return QCoreApplication::translate("Muxora", "Waiting");
    case State::Running: return QCoreApplication::translate("Muxora", "%1/s").arg(size(quint64(status.bytesPerSecond)));
    case State::Paused: return QCoreApplication::translate("Muxora", "Paused");
    case State::Asking: return QCoreApplication::translate("Muxora", "Waits for your answer");
    case State::Retrying: return QCoreApplication::translate("Muxora", "Connects again: %1").arg(status.text);
    case State::Failed: return QCoreApplication::translate("Muxora", "Failed: %1").arg(status.text);
    case State::Done: return QCoreApplication::translate("Muxora", "Done");
    }
    return {};
}

QString detail(const Status& status, const QString& route)
{
    QStringList parts;
    if (!route.isEmpty())
        parts << route;
    if (status.deleteSource)
        parts << QCoreApplication::translate("Muxora", "Deletes source when done");
    parts << (status.state == State::Done ? size(status.bytes)
                                          : QCoreApplication::translate("Muxora", "%1 of %2 copied").arg(size(status.bytes), size(status.allBytes) + (status.counting ? u"+"_s : QString())));
    if (status.allFiles > 1)
        parts << QCoreApplication::translate("Muxora", "%1 of %2 files").arg(status.files).arg(status.allFiles);
    if (const qint64 otherSkipped = status.skipped - status.skippedLinkCount; otherSkipped > 0)
        parts << QCoreApplication::translate("Muxora", "%1 skipped").arg(otherSkipped);
    if (status.skippedLinkCount > 0) {
        const qint64 extra = status.skippedLinkCount - status.skippedLinks.size();
        const QString names = status.skippedLinks.join(u", "_s);
        parts << (extra > 0
            ? QCoreApplication::translate("Muxora", "Skipped folder links: %1 and %n more", nullptr, int(extra)).arg(names)
            : QCoreApplication::translate("Muxora", "Skipped folder links: %1").arg(names));
    }
    if (status.failed > 0)
        parts << QCoreApplication::translate("Muxora", "%1 failed").arg(status.failed);
    if (status.state == State::Running && status.bytesPerSecond > 0 && !status.counting) {
        const qint64 left = qint64(status.allBytes - std::min(status.bytes, status.allBytes)) / status.bytesPerSecond;
        parts << QCoreApplication::translate("Muxora", "%1:%2 left").arg(left / 60).arg(left % 60, 2, 10, u'0');
    }
    if (status.state == State::Running && status.allFiles > 1)
        parts << QString::fromUtf8(status.current.name());
    return parts.join(u" · "_s);
}

} // namespace

TransfersPage::TransfersPage(WindowManager& windows, TransferQueue& transfers, PlaceName placeName)
    : windows_(windows), transfers_(transfers), placeName_(std::move(placeName))
{
    connect(&transfers_, &TransferQueue::changed, this, &TransfersPage::refresh);
    refresh();
}

void TransfersPage::refresh()
{
    const int before = current();
    update(shown_, transfers_.list(), [](const Status& a, const Status& b) { return a.id == b.id; });
    if (current() != before)
        emit currentChanged();
    emit refreshed();
}

int TransfersPage::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : int(shown_.size());
}

QHash<int, QByteArray> TransfersPage::roleNames() const
{
    return {{NameRole, "name"}, {ToRole, "to"}, {StateRole, "state"}, {DetailRole, "detail"}, {ProgressRole, "progress"},
            {UploadRole, "upload"}, {FailedRole, "failed"}, {PausedRole, "paused"}};
}

QVariant TransfersPage::data(const QModelIndex& index, int role) const
{
    const Status& status = shown_[index.row()];
    const QString name = QString::fromUtf8(status.from.name());
    switch (role) {
    case NameRole: return status.roots == 1 ? name : QCoreApplication::translate("Muxora", "%1 and %n more", nullptr, status.roots - 1).arg(name);
    case ToRole: return status.toText;
    case StateRole: return stateText(status);
    case DetailRole: {
        QString route; // Only on this computer it need not be said.
        if (status.source != status.target)
            route = placeName_(status.source) + u" → "_s + placeName_(status.target);
        else if (status.source != LocalPlace::localId)
            route = placeName_(status.source);
        return detail(status, route);
    }
    case ProgressRole: return status.state == State::Done ? 1.0 : status.allBytes == 0 ? 0.0 : std::min(1.0, double(status.bytes) / double(status.allBytes));
    case UploadRole: return status.upload;
    case FailedRole: return status.state == State::Failed;
    case PausedRole: return status.state == State::Paused || status.state == State::Failed;
    }
    return {};
}

int TransfersPage::current() const
{
    const auto at = std::ranges::find(shown_, current_, &Status::id);
    return at == shown_.end() ? -1 : int(at - shown_.begin());
}

void TransfersPage::setCurrent(int row)
{
    const quint64 id = row < 0 || row >= shown_.size() ? 0 : shown_[row].id;
    if (std::exchange(current_, id) != id)
        emit currentChanged();
}

const Status* TransfersPage::selected() const
{
    const int row = current();
    return row < 0 ? nullptr : &shown_[row];
}

void TransfersPage::toggle()
{
    if (allPaused())
        return;
    if (const Status* status = selected())
        status->state == State::Paused || status->state == State::Failed ? transfers_.resume(current_) : transfers_.pause(current_);
}

void TransfersPage::cancel()
{
    transfers_.cancel(current_);
}

void TransfersPage::showFailures()
{
    QStringList lines;
    for (const TransferQueue::Failure& failure : transfers_.failures(current_))
        lines << failure.file + u'\n' + failure.text;
    DialogRequest request;
    request.name = u"TransferFailuresDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "What was not copied");
    request.fields = {{u"files"_s, {}, DialogField::Kind::Lines, lines.join(u"\n\n"_s)}};
    request.fields.first().readOnly = true;
    request.minimumSize = QSize(560, 360);
    request.acceptText = QCoreApplication::translate("Muxora", "Try again");
    request.cancelText = QCoreApplication::translate("Muxora", "Close");
    request.accepted = [self = QPointer(this), id = current_](const QVariantMap&) {
        if (self)
            self->transfers_.resume(id);
    };
    windows_.openDialog(windows_.context().window, std::move(request));
}

void TransfersPage::addCommands(WindowManager& windows, const std::function<TransfersPage*(const CommandContext&)>& at)
{
    const auto one = [](const TransfersPage*, const Status* status) { return status != nullptr; };
    const struct {
        const char* id;
        const char* title;
        std::function<bool(const TransfersPage*, const Status*)> applies;
        void (TransfersPage::*run)();
        const char* key = "";
        bool startsGroup = false;
        bool (*shown)(const TransfersPage*, const Status*) = nullptr;
    } actions[] = {
        {"toggle", QT_TRANSLATE_NOOP("Muxora", "Pause / resume"), [](const TransfersPage* page, const Status* status) { return status && status->state != State::Done && !page->allPaused(); }, &TransfersPage::toggle, "Space", false, [](const TransfersPage*, const Status* status) { return status && status->state != State::Done; }},
        {"cancel", QT_TRANSLATE_NOOP("Muxora", "Cancel / remove"), one, &TransfersPage::cancel, "Del", false, one},
        {"failures", QT_TRANSLATE_NOOP("Muxora", "Show failed items"), [](const TransfersPage*, const Status* status) { return status && status->failed > 0; }, &TransfersPage::showFailures, "", false, [](const TransfersPage*, const Status* status) { return status && status->failed > 0; }},
        {"first", QT_TRANSLATE_NOOP("Muxora", "Move to top"), one, &TransfersPage::moveFirst, "", true, one},
        {"last", QT_TRANSLATE_NOOP("Muxora", "Move to bottom"), one, &TransfersPage::moveLast, "", false, one},
        {"pauseAll", QT_TRANSLATE_NOOP("Muxora", "Pause / resume all"), [](const TransfersPage*, const Status*) { return true; }, &TransfersPage::pauseAll, "", true, [](const TransfersPage*, const Status*) { return true; }},
        {"removeDone", QT_TRANSLATE_NOOP("Muxora", "Clear completed"), [](const TransfersPage*, const Status*) { return true; }, &TransfersPage::removeDone, "", false, [](const TransfersPage*, const Status*) { return true; }},
    };
    int order = 0;
    for (const auto& action : actions) {
        const QString id = u"transfers."_s + QLatin1StringView(action.id);
        windows.commands().add({.id = id, .title = QCoreApplication::translate("Muxora", action.title), .category = u"files"_s,
                                .enabled = [at, applies = action.applies](const CommandContext& context) {
                                    const TransfersPage* page = at(context);
                                    return page && applies(page, page->selected());
                                },
                                .execute = [at, run = action.run](const CommandContext& context) {
                                    (at(context)->*run)();
                                    return true;
                                },
                                .contextMenus = {{ContextMenuTarget::Pane, {}, contentType, order++, action.startsGroup}},
                                .visible = [at, shown = action.shown](const CommandContext& context) {
                                    const TransfersPage* page = at(context);
                                    return page && shown(page, page->selected());
                                }});
        if (*action.key)
            windows.commands().setBindings(id, {{QKeySequence(QLatin1StringView(action.key)), {}, u"transfersFocus"_s}});
    }
}

} // namespace muxora
