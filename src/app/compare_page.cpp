#include "compare_page.hpp"

#include "files/local_files.hpp"

#include <QCollator>
#include <QCoreApplication>
#include <QDateTime>
#include <QLocale>
#include <QPointer>
#include <algorithm>
#include <numeric>
#include <vector>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

using Action = CompareStep::Action;
using Direction = CompareOptions::Direction;
using By = CompareOptions::By;

const auto directionKey = u"direction"_s;
const auto byKey = u"by"_s;
const auto removeExtraKey = u"removeExtra"_s;

enum Role { PathRole = Qt::UserRole, LeftRole, RightRole, ActionRole, FolderRole, LocalPathRole };

bool isFolder(const std::optional<FileInfo>& info)
{
    return info && info->kind == FileInfo::Kind::Directory;
}

QString describe(const std::optional<FileInfo>& info)
{
    if (!info)
        return {};
    if (isFolder(info))
        return QCoreApplication::translate("Muxora", "Folder");
    const QString size = QLocale().formattedDataSize(qint64(info->size), 1, QLocale::DataSizeTraditionalFormat);
    return info->modified ? QLocale().toString(QDateTime::fromSecsSinceEpoch(*info->modified), QLocale::ShortFormat) + u"  "_s + size : size;
}

QString actionKey(const CompareStep& step, bool wanted)
{
    return !wanted ? u"none"_s : step.action == Action::CopyRight ? u"right"_s : step.action == Action::CopyLeft ? u"left"_s : u"remove"_s;
}

} // namespace

ComparePage::ComparePage(WindowManager& windows, PaneId pane, std::unique_ptr<FolderSync> sync,
                         QString leftText, QString rightText, SharedTableState& tableState)
    : windows_(windows), pane_(pane), sync_(std::move(sync)), leftText_(std::move(leftText)), rightText_(std::move(rightText))
    , tableState_(tableState)
{
    const QVariantMap state = windows_.paneOptions(pane).state;
    options_.direction = Direction(state.value(directionKey, int(options_.direction)).toInt());
    options_.by = By(state.value(byKey, int(options_.by)).toInt());
    options_.removeExtra = state.value(removeExtraKey).toBool();
    connect(&tableState_, &SharedTableState::columnsChanged, this, &ComparePage::columnsChanged);
    connect(&tableState_, &SharedTableState::sortChanged, this, [this] {
        emit sortChanged();
        if (rows_.size() < 2)
            return;
        beginResetModel();
        sort();
        endResetModel();
    });
    connect(sync_.get(), &FolderSync::reading, this, [this](const QString& folder) {
        if (busy_)
            tell(folder);
    });
    connect(sync_.get(), &FolderSync::compared, this, [this](const QList<CompareStep>& steps) {
        beginResetModel();
        rows_.clear();
        for (const CompareStep& step : steps)
            rows_ << Row{step, step.action != Action::Conflict};
        if (!tableState_.sortRole().isEmpty())
            sort();
        endResetModel();
        busy_ = false;
        tell(rows_.isEmpty() ? QCoreApplication::translate("Muxora", "There is nothing to do.") : QString());
    });
    connect(sync_.get(), &FolderSync::failed, this, [this](const QString& text) {
        busy_ = false;
        tell(text);
    });
    connect(sync_.get(), &FolderSync::keepingStopped, this, [this] {
        tell(QCoreApplication::translate("Muxora", "The folder is not there any more."));
    });
}

int ComparePage::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : int(rows_.size());
}

QHash<int, QByteArray> ComparePage::roleNames() const
{
    return {{PathRole, "path"}, {LeftRole, "left"}, {RightRole, "right"}, {ActionRole, "action"}, {FolderRole, "folder"}, {LocalPathRole, "localPath"}};
}

QVariant ComparePage::data(const QModelIndex& index, int role) const
{
    const auto& [step, wanted] = rows_[index.row()];
    switch (role) {
    case PathRole: return QString::fromUtf8(step.path);
    case LeftRole: return describe(step.left);
    case RightRole: return describe(step.right);
    case ActionRole:
        return actionKey(step, wanted);
    case FolderRole: return isFolder(step.left) || isFolder(step.right);
    case LocalPathRole: {
        const bool leftLocal = step.left && !sync_->left().place->isServer();
        const bool rightLocal = step.right && !sync_->right().place->isServer();
        if (step.action == Action::CopyLeft && rightLocal)
            return LocalFiles::native(step.rightPath);
        if (leftLocal)
            return LocalFiles::native(step.leftPath);
        if (rightLocal)
            return LocalFiles::native(step.rightPath);
        return QString();
    }
    }
    return {};
}

int ComparePage::chosen() const
{
    return int(std::ranges::count_if(rows_, &Row::wanted));
}

void ComparePage::setOptions(const CompareOptions& options)
{
    options_ = options;
    clear(); // The rows are of what was asked before.
    QVariantMap state = windows_.paneOptions(pane_).state;
    state[directionKey] = direction();
    state[byKey] = by();
    state[removeExtraKey] = removeExtra();
    windows_.setPaneState(pane_, state);
    emit optionsChanged();
}

void ComparePage::setDirection(int direction)
{
    CompareOptions options = options_;
    options.direction = Direction(direction);
    options.removeExtra &= options.direction != Direction::Both;
    setOptions(options);
}

void ComparePage::setBy(int by)
{
    CompareOptions options = options_;
    options.by = By(by);
    setOptions(options);
}

void ComparePage::setRemoveExtra(bool removes)
{
    CompareOptions options = options_;
    options.removeExtra = removes;
    setOptions(options);
}

bool ComparePage::canKeep() const
{
    return options_.direction != Direction::Both && !sync_->source(options_).place->isServer();
}

void ComparePage::clear()
{
    beginResetModel();
    rows_.clear();
    endResetModel();
    tell({});
}

void ComparePage::tell(const QString& message)
{
    message_ = message;
    emit stateChanged();
}

void ComparePage::compare()
{
    busy_ = true;
    clear();
    options_.exclude = windows_.settings().value(u"files.exclude"_s).toString();
    sync_->compare(options_);
}

void ComparePage::change(int row)
{
    auto& [step, wanted] = rows_[row];
    const Action before = step.action;
    if (step.left && step.right) {
        // A file does not take the place of a folder.
        if (isFolder(step.left) != isFolder(step.right))
            return;
        step.action = !wanted || before != Action::CopyRight ? Action::CopyRight : Action::CopyLeft;
        wanted = !wanted || before == Action::CopyRight;
    } else {
        const Action copy = step.left ? Action::CopyRight : Action::CopyLeft;
        step.action = !wanted || before != copy ? copy : step.left ? Action::RemoveLeft : Action::RemoveRight;
        wanted = !wanted || before == copy;
    }
    emit dataChanged(index(row), index(row));
    emit stateChanged();
}

void ComparePage::ask(const QString& text, const QString& accept, std::function<void()> then)
{
    DialogRequest request;
    request.name = u"SyncDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Comparison");
    request.text = text;
    request.acceptText = accept;
    request.accepted = [self = QPointer(this), then = std::move(then)](const QVariantMap&) {
        if (self)
            then();
    };
    windows_.openDialog(windows_.context().window, std::move(request));
}

void ComparePage::apply()
{
    int removes = 0;
    bool removesFolder = false;
    for (const Row& row : rows_) {
        if (!row.wanted || (row.step.action != Action::RemoveRight && row.step.action != Action::RemoveLeft))
            continue;
        ++removes;
        removesFolder |= isFolder(row.step.left) || isFolder(row.step.right);
    }
    if (removes == 0)
        applyNow();
    else
        ask(removesFolder
                ? QCoreApplication::translate("Muxora", "This also deletes %n items, including folder contents. On a server this cannot be undone.", nullptr, removes)
                : QCoreApplication::translate("Muxora", "This also deletes %n items. On a server this cannot be undone.", nullptr, removes),
            QCoreApplication::translate("Muxora", "Carry out"), [this] { applyNow(); });
}

void ComparePage::applyNow()
{
    QList<CompareStep> steps;
    for (const auto& [step, wanted] : std::as_const(rows_)) {
        if (wanted)
            steps << step;
    }
    clear();
    sync_->apply(steps, windows_.settings().value(u"files.exclude"_s).toString());
    tell(QCoreApplication::translate("Muxora", "Under way. The list of transfers shows how far it is."));
}

void ComparePage::sortBy(const QString& role, bool descending)
{
    tableState_.setSort(role, descending);
}

void ComparePage::setColumns(const QVariantList& columns)
{
    tableState_.setColumns(columns);
}

void ComparePage::sort()
{
    const QString role = tableState_.sortRole();
    if (rows_.size() < 2 || role.isEmpty())
        return;
    const bool descending = tableState_.sortDescending();
    QCollator order;
    order.setCaseSensitivity(Qt::CaseInsensitive);
    order.setNumericMode(true);
    const size_t count = size_t(rows_.size());
    std::vector<QCollatorSortKey> pathKeys;
    pathKeys.reserve(count);
    for (const Row& row : rows_)
        pathKeys.push_back(order.sortKey(QString::fromUtf8(row.step.path)));

    const bool byLeft = role == u"left"_s, byRight = role == u"right"_s, byAction = role == u"action"_s;
    std::vector<QCollatorSortKey> actionKeys;
    if (byAction) {
        actionKeys.reserve(count);
        for (const Row& row : rows_)
            actionKeys.push_back(order.sortKey(actionKey(row.step, row.wanted)));
    }
    const auto compareInfo = [descending](const std::optional<FileInfo>& a, const std::optional<FileInfo>& b) -> int {
        if (a.has_value() != b.has_value())
            return a.has_value() ? -1 : 1; // Missing side stays last either way.
        if (!a)
            return 0;
        const bool folderA = isFolder(a), folderB = isFolder(b);
        if (folderA != folderB)
            return (folderA ? -1 : 1) * (descending ? -1 : 1);
        if (folderA)
            return 0;
        if (a->modified != b->modified) {
            int cmp = 0;
            if (a->modified.has_value() != b->modified.has_value())
                cmp = a->modified.has_value() ? 1 : -1;
            else
                cmp = *a->modified < *b->modified ? -1 : 1;
            return descending ? -cmp : cmp;
        }
        if (a->size != b->size) {
            const int cmp = a->size < b->size ? -1 : 1;
            return descending ? -cmp : cmp;
        }
        return 0;
    };

    std::vector<size_t> indices(count);
    std::iota(indices.begin(), indices.end(), 0);
    std::ranges::stable_sort(indices, [&](size_t a, size_t b) {
        if (byLeft || byRight) {
            const auto& infoA = byLeft ? rows_[qsizetype(a)].step.left : rows_[qsizetype(a)].step.right;
            const auto& infoB = byLeft ? rows_[qsizetype(b)].step.left : rows_[qsizetype(b)].step.right;
            if (const int cmp = compareInfo(infoA, infoB); cmp != 0)
                return cmp < 0;
        } else if (byAction) {
            if (const int cmp = actionKeys[a].compare(actionKeys[b]); cmp != 0)
                return descending ? cmp > 0 : cmp < 0;
        } else {
            if (const int cmp = pathKeys[a].compare(pathKeys[b]); cmp != 0)
                return descending ? cmp > 0 : cmp < 0;
        }
        return pathKeys[a].compare(pathKeys[b]) < 0;
    });

    QList<Row> sorted;
    sorted.reserve(rows_.size());
    for (size_t idx : indices)
        sorted.append(std::move(rows_[qsizetype(idx)]));
    rows_ = std::move(sorted);
}

void ComparePage::setKeeping(bool keeps)
{
    if (!keeps) {
        sync_->stopKeeping();
        tell({});
        return;
    }
    const bool toLeft = options_.direction == Direction::ToLeft;
    QString text = QCoreApplication::translate("Muxora", "Make %1 like %2, now and after each change?").arg(toLeft ? leftText_ : rightText_, toLeft ? rightText_ : leftText_);
    if (removeExtra())
        text += u"\n\n"_s + QCoreApplication::translate("Muxora", "What is not there is deleted without asking again.");
    ask(text, QCoreApplication::translate("Muxora", "Keep up to date"), [this] {
        clear();
        options_.exclude = windows_.settings().value(u"files.exclude"_s).toString();
        tell(sync_->keep(options_) ? QString() : QCoreApplication::translate("Muxora", "Changes in this folder cannot be noticed."));
    });
    emit stateChanged(); // The box waits for the answer.
}

} // namespace muxora
