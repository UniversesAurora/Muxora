#include "files_setup.hpp"

#include "compare_page.hpp"
#include "file_actions.hpp"
#include "file_icon_provider.hpp"
#include "file_search_page.hpp"

#include "common/json_file.hpp"
#include "common/save_file.hpp"
#include "files/file_masks.hpp"
#include "files/local_files.hpp"
#include "ssh_setup.hpp"
#include "terminal_setup.hpp"
#include "text_editor.hpp"
#include "transfers_page.hpp"
#include "workspace_host/quick_placeholder.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QMimeDatabase>
#include <QProcess>
#include <QQmlEngine>
#include <QQuickItem>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;

namespace {

const auto threads = u"files.transfers"_s;
const auto uploadLimit = u"files.uploadLimit"_s;
const auto downloadLimit = u"files.downloadLimit"_s;
const auto whenExists = u"files.whenExists"_s;
const auto keepTimes = u"files.keepTimes"_s;
const auto excludeMask = u"files.exclude"_s;
const auto notifyWhenDone = u"files.notifyWhenDone"_s;
const auto editor = u"files.editor"_s;
const auto sizeFormat = u"files.sizeFormat"_s;
const auto editors = u"files.editors"_s;
const auto progressItem = u"files.progress"_s;
const auto whatField = u"what"_s;
// Of a comparison.
const auto leftPlace = u"leftPlace"_s;
const auto leftFolder = u"leftFolder"_s;
const auto rightPlace = u"rightPlace"_s;
const auto rightFolder = u"rightFolder"_s;
const auto allField = u"all"_s;
const auto filesStateKey = u"files"_s;
const auto viewStateKey = u"view"_s;
const auto columnsStateKey = u"columns"_s;
const auto sortRoleStateKey = u"sortRole"_s;
const auto sortDescendingStateKey = u"sortDescending"_s;
const auto masksStateKey = u"masks"_s;

QJsonObject runtimeContents(const QString& path)
{
    JsonFile file;
    QString error;
    return file.read(path, &error) ? file.value.toObject() : QJsonObject();
}

// Of a session that is not there any more.
class MissingPlace final : public FilePlace {
public:
    explicit MissingPlace(QString id)
        : id_(std::move(id))
    {
    }
    QString id() const override { return id_; }
    bool isServer() const override { return true; }
    std::shared_ptr<FileSystem> open(const std::stop_token&, FileError* error) override
    {
        *error = {FileError::Kind::NotFound, QCoreApplication::translate("Muxora", "The session of this folder does not exist any more.")};
        return nullptr;
    }

private:
    const QString id_;
};

QString describe(const FileInfo& info)
{
    const QString size = QLocale().formattedDataSize(qint64(info.size), 1, QLocale::DataSizeTraditionalFormat);
    return info.modified ? size + u", "_s + QLocale().toString(QDateTime::fromSecsSinceEpoch(*info.modified), QLocale::ShortFormat) : size;
}

} // namespace

void FilesSetup::declareSettings(SettingsRegistry& settings)
{
    const auto category = u"files"_s;
    const auto transfers = u"files/transfers"_s;
    settings.addCategory({.id = category, .title = QCoreApplication::translate("Muxora", "Files"), .symbol = u"folder"_s, .color = QColor(0x30b0c7)});
    settings.addCategory({.id = transfers, .title = QCoreApplication::translate("Muxora", "Transfers")});
    settings.add({.category = transfers, .id = threads,
                  .title = QCoreApplication::translate("Muxora", "Files copied at the same time"),
                  .kind = SettingDefinition::Kind::Integer, .defaultValue = 2, .minimum = 1, .maximum = 10});
    for (const auto& [id, title] : {std::pair(uploadLimit, QCoreApplication::translate("Muxora", "Limit for uploads")),
                                    std::pair(downloadLimit, QCoreApplication::translate("Muxora", "Limit for downloads"))}) {
        settings.add({.category = transfers, .id = id, .title = title,
                      .description = QCoreApplication::translate("Muxora", "For all transfers together. 0 for no limit."),
                      .kind = SettingDefinition::Kind::Integer, .defaultValue = 0, .minimum = 0, .maximum = 10'000'000, .suffix = u" KB/s"_s});
    }
    QVector<SettingDefinition::Choice> choices;
    for (const WayWhenExists& way : waysWhenExists())
        choices.append({way.title, way.id});
    settings.add({.category = transfers, .id = whenExists,
                  .title = QCoreApplication::translate("Muxora", "When a file is there already"),
                  .kind = SettingDefinition::Kind::Choice, .defaultValue = u"ask"_s, .choices = choices});
    settings.add({.category = transfers, .id = keepTimes,
                  .title = QCoreApplication::translate("Muxora", "Copies keep the time of the last change"), .defaultValue = true});
    settings.add({.category = transfers, .id = excludeMask,
                  .title = QCoreApplication::translate("Muxora", "Files and folders to skip"),
                  .description = QCoreApplication::translate("Muxora", "Masks skipped when copying, comparing or syncing folders, for example *.tmp; .git/; node_modules/."),
                  .kind = SettingDefinition::Kind::Text, .defaultValue = QString(),
                  .placeholder = QCoreApplication::translate("Muxora", "*.tmp; .git/; node_modules/")});
    settings.add({.category = transfers, .id = notifyWhenDone,
                  .title = QCoreApplication::translate("Muxora", "Notify when all transfers finish"),
                  .description = QCoreApplication::translate("Muxora", "Shows a system notification when Muxora is in the background."),
                  .defaultValue = true});
    settings.add({.category = category, .id = editor,
                  .title = QCoreApplication::translate("Muxora", "Text editor"),
                  .description = QCoreApplication::translate("Muxora", "The command that opens a file to edit; the file comes after it. Files of servers are sent back each time you save."),
                  .kind = SettingDefinition::Kind::Text, .defaultValue = QString(),
                  .placeholder = QCoreApplication::translate("Muxora", "The one for text files")});
    settings.add({.category = category, .id = sizeFormat,
                  .title = QCoreApplication::translate("Muxora", "File sizes"),
                  .kind = SettingDefinition::Kind::Choice, .defaultValue = u"auto"_s,
                  .choices = {{QCoreApplication::translate("Muxora", "Automatic"), u"auto"_s},
                              {QCoreApplication::translate("Muxora", "Bytes"), u"bytes"_s},
                              {QCoreApplication::translate("Muxora", "Kilobytes"), u"kb"_s}}});
    settings.add({.category = category, .id = editors,
                  .title = QCoreApplication::translate("Muxora", "Editors by file mask"),
                  .description = QCoreApplication::translate("Muxora", "Rules tried in order before the default text editor: [{\"mask\": \"*.md; *.txt\", \"command\": \"code --wait\"}]."),
                  .kind = SettingDefinition::Kind::Json, .defaultValue = QJsonArray(), .jsonError = editorsProblem});
    settings.add({.category = category, .id = u"files.bookmarks"_s,
                  .title = QCoreApplication::translate("Muxora", "Bookmarks"),
                  .description = QCoreApplication::translate("Muxora", "Folders that you go to often. Easier to change on the page of the files."),
                  .kind = SettingDefinition::Kind::Json, .defaultValue = QJsonArray()});
}

FilesSetup::FilesSetup(WindowManager& windows, QuickWorkspace& workspace, SshSetup& ssh, QQmlEngine& engine,
                       const QString& stateDirectory, ShowNotification notify)
    : QObject(&workspace)
    , windows_(windows)
    , workspace_(workspace)
    , ssh_(ssh)
    , engine_(engine)
    , notify_(std::move(notify))
    , transfersFile_(QDir(stateDirectory).filePath(u"transfers.json"_s))
    , runtimeFile_(QDir(stateDirectory).filePath(u"runtime.json"_s))
    , local_(std::make_shared<LocalPlace>())
    , edits_(QDir(stateDirectory).filePath(u"edits"_s))
    , services_{windows, workspace,
                [this](TransferQueue::Request request) {
                    const QString what = windows_.settings().value(whenExists).toString();
                    const QList<WayWhenExists> ways = waysWhenExists();
                    const auto way = std::ranges::find(ways, what, &WayWhenExists::id);
                    if (request.whenExists == WhenExists::Ask && way != ways.end())
                        request.whenExists = way->what;
                    request.keepTimes = windows_.settings().value(keepTimes).toBool();
                    if (request.mask.isEmpty())
                        request.mask = FileMasks::asExclude(windows_.settings().value(excludeMask).toString());
                    return transfers_.add(request);
                },
                [this](const QString& id) { return place(id); },
                [this] { return places(); },
                [this](const auto& place, const FilePath& file, bool asText) { open(place, file, asText); },
                [this](const auto& place, const FilePath& folder) { openTerminal(place, folder); },
                [this](const FileBrowser& left, const FileBrowser& right) {
                    windows_.addTab(windows_.context().window, {QCoreApplication::translate("Muxora", "Comparison"), ComparePage::contentType,
                        {{leftPlace, left.placeId()}, {leftFolder, left.folder().encoded()}, {rightPlace, right.placeId()}, {rightFolder, right.folder().encoded()}}});
                },
                [this] { return lastView_; },
                [this](const QString& mode) { rememberView(mode); },
                [this] { return columns_; },
                [this](const QVariantList& columns) { setColumns(columns); },
                [this] { return std::pair{sortRole_, sortDescending_}; },
                [this](const QString& role, bool descending) { rememberSort(role, descending); },
                [this] { return recentMasks_; },
                [this](const QString& mask) { rememberMask(mask); },
                runtimeFile_,
                [this](TransferQueue::Request request) { return transfers_.add(request); },
                [this](const auto& place, const FilePath& file) { view(place, file); },
                [this](const FileBrowser& from) { openSearch(from); },
                [this](const QString& placeId, const FilePath& target) { reveal(placeId, target); },
                [this](const QString& placeId) { refresh(placeId, {}); }}
{
    FileIconProvider::addTo(engine_);
    loadViewState();
    windows_.setContentSymbol(FilesPage::contentType, u"folder"_s);
    windows_.setContentSymbol(ComparePage::contentType, u"compare"_s);
    windows_.setContentSymbol(TransfersPage::contentType, u"transfers"_s);
    windows_.setContentSymbol(FileSearchPage::contentType, u"search"_s);
    useSettings();
    connect(&windows_.settings(), &SettingsRegistry::changed, this, &FilesSetup::useSettings);
    connect(&transfers_, &TransferQueue::changed, this, &FilesSetup::showProgress);
    connect(&transfers_, &TransferQueue::questionChanged, this, &FilesSetup::askAboutExisting);
    connect(&transfers_, &TransferQueue::finished, this, &FilesSetup::transferFinished);
    connect(&edits_, &RemoteEdits::ready, this, [this](quint64 id, const QString& file) { show(file, asText_.value(id)); });
    connect(&edits_, &RemoteEdits::changed, this, &FilesSetup::editChanged);

    const auto pageAt = [this]<typename Page>(const char* property) {
        return [this, property](const CommandContext& context) {
            const QQuickItem* item = workspace_.content(context.pane);
            return item ? qobject_cast<Page*>(item->property(property).template value<QObject*>()) : nullptr;
        };
    };
    FilesPage::addCommands(windows_, pageAt.operator()<FilesPage>("files"));
    TransfersPage::addCommands(windows_, pageAt.operator()<TransfersPage>("transfers"));
    windows_.commands().add({.id = u"terminal.files"_s, .title = QCoreApplication::translate("Muxora", "Open files beside terminal"),
                             .category = u"terminal"_s,
                             .enabled = [this](const CommandContext& context) {
                                 const TabOptions terminal = windows_.paneOptions(context.pane);
                                 const QString server = SshSetup::serverOf(terminal);
                                 return terminal.contentType.startsWith("terminal."_L1) && (server.isEmpty() || ssh_.hasFiles(server));
                             },
                             .execute = [this](const CommandContext& context) {
                                 openFrom(context);
                                 return true;
                             },
                             .menuPath = {u"terminal"_s}, .menuOrder = 75,
                             .contextMenus = {{ContextMenuTarget::Pane, {}, u"terminal.local"_s, 30, true}, {ContextMenuTarget::Pane, {}, u"terminal.ssh"_s, 30, true}},
                             .icon = u"folder"_s, .label = QCoreApplication::translate("Muxora", "Files")});
    windows_.commands().add({.id = u"transfers.show"_s, .title = QCoreApplication::translate("Muxora", "Transfers"), .category = u"files"_s,
                             .execute = [this](const CommandContext& context) {
                                 for (const TabId& tab : windows_.model().tabs().keys()) {
                                     if (windows_.tabOptions(tab).contentType == TransfersPage::contentType)
                                         return windows_.activateTab(tab);
                                 }
                                 return !windows_.addTab(context.window, {QCoreApplication::translate("Muxora", "Transfers"), TransfersPage::contentType, {}}).isNull();
                             },
                             .menuPath = {u"server"_s}, .menuOrder = 70, .icon = u"transfers"_s, .label = QCoreApplication::translate("Muxora", "Transfers")});
    windows_.commands().add({.id = u"ssh.config.open"_s, .title = QCoreApplication::translate("Muxora", "Open OpenSSH configuration"), .category = u"ssh"_s,
                             .execute = [this](const CommandContext&) {
                                 show(ssh_.catalog().configFile(), true);
                                 return true;
                             },
                             .menuPath = {u"server"_s}, .menuOrder = 90});
    windows_.registerStatusItem({progressItem, {}, QCoreApplication::translate("Muxora", "Click to show the transfers"), u"transfers.show"_s});
    restoreTransfers();
    if (const QDir unsent(QDir(stateDirectory).filePath(u"edits"_s)); !unsent.isEmpty(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QMetaObject::invokeMethod(this, [this, path = QDir::toNativeSeparators(unsent.path())] { // Once there is a window.
            windows_.setStatus(windows_.context().window, QCoreApplication::translate("Muxora", "Changed files that did not get to their server are kept in %1").arg(path));
        }, Qt::QueuedConnection);
    }
}

QQuickItem* FilesSetup::create(const TabOptions& options, PaneId pane)
{
    if (options.contentType == FilesPage::contentType) {
        auto* page = new FilesPage(services_, pane);
        if (const QByteArray select = pendingSelect_.take(pane); !select.isEmpty())
            page->left()->open(page->left()->folder(), select);
        pages_.removeAll(nullptr);
        pages_ << page;
        connect(&ssh_.catalog(), &SessionCatalog::changed, page, &FilesPage::placesChanged);
        connect(page, &FilesPage::changed, this, [this](const QString& place, const FileBrowser* from) { refresh(place, {}, from); });
        QQuickItem* item = createPage(engine_, u"FilesPage"_s, {{u"files"_s, QVariant::fromValue<QObject*>(page)}});
        page->setParent(item);
        return item;
    }
    if (options.contentType == ComparePage::contentType)
        return createComparison(options.state, pane);
    if (options.contentType == TransfersPage::contentType) {
        auto* page = new TransfersPage(windows_, transfers_, [this](const QString& id) {
            if (id == LocalPlace::localId)
                return QCoreApplication::translate("Muxora", "This computer");
            const auto server = ssh_.catalog().find(id);
            return server ? server->name : id;
        });
        connect(&ssh_.catalog(), &SessionCatalog::changed, page, &TransfersPage::refresh);
        QQuickItem* item = createPage(engine_, u"TransfersPage"_s, {{u"transfers"_s, QVariant::fromValue<QObject*>(page)}});
        page->setParent(item);
        return item;
    }
    if (options.contentType == FileSearchPage::contentType) {
        auto* page = new FileSearchPage(services_, pane);
        connect(&ssh_.catalog(), &SessionCatalog::changed, page, &FileSearchPage::placesChanged);
        QQuickItem* item = createPage(engine_, u"FileSearchPage"_s, {{u"search"_s, QVariant::fromValue<QObject*>(page)}});
        page->setParent(item);
        return item;
    }
    return nullptr;
}

void FilesSetup::copyHere(const QStringList& files, const QString& folder, bool keepBoth)
{
    QList<FilePath> from;
    for (const QString& file : files)
        from << LocalFiles::path(file);
    // Not by way of the services, which put the user's setting for Ask.
    transfers_.add({.source = local_, .target = local_, .from = from, .to = LocalFiles::path(folder),
                    .whenExists = keepBoth ? WhenExists::KeepBoth : WhenExists::Ask,
                    .keepTimes = windows_.settings().value(keepTimes).toBool()});
}

QQuickItem* FilesSetup::createComparison(const QVariantMap& state, PaneId pane)
{
    const auto side = [&](const QString& placeKey, const QString& folderKey) {
        const QString id = state.value(placeKey).toString();
        const auto there = place(id);
        return FolderSync::Side{there ? there : std::make_shared<MissingPlace>(id), FilePath::decoded(state.value(folderKey).toString())};
    };
    const FolderSync::Side left = side(leftPlace, leftFolder), right = side(rightPlace, rightFolder);
    auto sync = std::make_unique<FolderSync>(left, right, transfers_, services_.copy);
    connect(sync.get(), &FolderSync::removed, this, [this, left, right] {
        refresh(left.place->id(), {});
        refresh(right.place->id(), {});
    });
    const auto text = [this](const FolderSync::Side& side) {
        QString name;
        for (const QVariant& known : places()) {
            if (side.place->isServer() && known.toMap().value(u"value"_s) == side.place->id())
                name = known.toMap().value(u"text"_s).toString() + u':';
        }
        return name + side.place->text(side.folder);
    };
    auto* page = new ComparePage(windows_, pane, std::move(sync), text(left), text(right), runtimeFile_);
    QQuickItem* item = createPage(engine_, u"ComparePage"_s, {{u"comparison"_s, QVariant::fromValue<QObject*>(page)}});
    page->setParent(item);
    return item;
}

std::shared_ptr<FilePlace> FilesSetup::place(const QString& id)
{
    return id.isEmpty() || id == LocalPlace::localId ? local_ : ssh_.files(id);
}

QVariantList FilesSetup::places() const
{
    QVariantList places{QVariantMap{{u"text"_s, QCoreApplication::translate("Muxora", "This computer")}, {u"value"_s, LocalPlace::localId}}};
    const auto add = [&](const QString& name, const QString& reference) { places << QVariantMap{{u"text"_s, name}, {u"value"_s, reference}}; };
    const SessionCatalog& catalog = ssh_.catalog();
    const auto& sessions = ssh_.catalog().sessions().sessions();
    for (auto it = sessions.cbegin(); it != sessions.cend(); ++it) {
        if (std::holds_alternative<SshTarget>(it->target))
            add(it->name, SessionCatalog::reference(it.key()));
    }
    for (const QString& host : catalog.hosts().names())
        add(host, SessionCatalog::hostReference(host));
    return places;
}

void FilesSetup::useSettings()
{
    const SettingsRegistry& settings = windows_.settings();
    transfers_.setThreads(settings.value(threads).toInt());
    transfers_.setLimits(settings.value(uploadLimit).toInteger() * 1024, settings.value(downloadLimit).toInteger() * 1024);
    // Called on the threads of the queue.
    const auto [again, limit] = ssh_.retries();
    transfers_.setRetries([again, limit](const FilePlace&, int attempt) { return again && (limit == 0 || attempt <= limit); });
}

void FilesSetup::openFrom(const CommandContext& context)
{
    const TabOptions terminal = windows_.paneOptions(context.pane);
    const std::shared_ptr<FilePlace> from = place(SshSetup::serverOf(terminal));
    if (!from)
        return;
    const FilePath folder = from->path(terminal.state.value(TerminalSetup::directoryKey).toString());
    windows_.splitPane(context.tab, context.pane, Placement::Right,
                       {QCoreApplication::translate("Muxora", "Files"), FilesPage::contentType, FilesPage::stateFor(from->id(), folder, context.pane)});
}

void FilesSetup::openTerminal(const std::shared_ptr<FilePlace>& place, const FilePath& folder)
{
    if (place->isServer())
        ssh_.open(place->id(), folder.text());
    else
        windows_.execute(u"terminal.new"_s, {{TerminalSetup::directoryKey, LocalFiles::native(folder)}});
}

void FilesSetup::refresh(const QString& place, const std::optional<FilePath>& folder, const FileBrowser* except)
{
    for (const auto& page : pages_) {
        if (page)
            page->refreshWhere(place, folder, except);
    }
}

// Transfers.

void FilesSetup::restoreTransfers()
{
    if (QFile file(transfersFile_); file.open(QIODevice::ReadOnly))
        transfers_.restore(QJsonDocument::fromJson(file.readAll()).array(), [this](const QString& id) { return place(id); });
}

void FilesSetup::loadViewState()
{
    const QJsonObject section = runtimeContents(runtimeFile_).value(filesStateKey).toObject();
    if (const QString savedView = section.value(viewStateKey).toString(); FilesPage::isValidView(savedView))
        lastView_ = savedView;
    QVariantList parsed;
    for (const QJsonValue& item : section.value(columnsStateKey).toArray()) {
        if (item.isObject())
            parsed.append(item.toObject().toVariantMap());
    }
    columns_ = FilesPage::normalizeColumns(parsed);
    if (const QString savedSort = section.value(sortRoleStateKey).toString(); !savedSort.isEmpty())
        sortRole_ = savedSort;
    sortDescending_ = section.value(sortDescendingStateKey).toBool();
    recentMasks_.clear();
    for (const QJsonValue& item : section.value(masksStateKey).toArray()) {
        if (const QString text = item.toString().trimmed(); !text.isEmpty() && !recentMasks_.contains(text))
            recentMasks_.append(text);
    }
}

void FilesSetup::saveViewState() const
{
    QJsonObject all = runtimeContents(runtimeFile_);
    QJsonArray columnsArray;
    for (const QVariant& item : columns_)
        columnsArray.append(QJsonObject::fromVariantMap(item.toMap()));
    QJsonArray masksArray;
    for (const QString& mask : recentMasks_)
        masksArray.append(mask);
    all.insert(filesStateKey, QJsonObject{{viewStateKey, lastView_}, {columnsStateKey, columnsArray},
                                          {sortRoleStateKey, sortRole_}, {sortDescendingStateKey, sortDescending_},
                                          {masksStateKey, masksArray}});
    QString error;
    if (!JsonFile::write(runtimeFile_, QJsonDocument(all).toJson(), &error))
        qWarning().noquote() << error;
}

void FilesSetup::rememberMask(const QString& mask)
{
    const QString trimmed = mask.trimmed();
    if (trimmed.isEmpty() || (!recentMasks_.isEmpty() && recentMasks_.first() == trimmed))
        return;
    recentMasks_.removeAll(trimmed);
    recentMasks_.prepend(trimmed);
    if (recentMasks_.size() > 20)
        recentMasks_.resize(20);
    saveViewState();
}

void FilesSetup::rememberView(const QString& mode)
{
    if (!FilesPage::isValidView(mode) || lastView_ == mode)
        return;
    lastView_ = mode;
    saveViewState();
}

void FilesSetup::setColumns(const QVariantList& columns)
{
    const QVariantList normalized = FilesPage::normalizeColumns(columns);
    if (columns_ == normalized)
        return;
    columns_ = normalized;
    saveViewState();
    pages_.removeAll(nullptr);
    for (const auto& page : pages_) {
        if (page)
            emit page->columnsChanged();
    }
}

void FilesSetup::rememberSort(const QString& role, bool descending)
{
    if (role.isEmpty() || (sortRole_ == role && sortDescending_ == descending))
        return;
    sortRole_ = role;
    sortDescending_ = descending;
    saveViewState();
}

void FilesSetup::stop()
{
    transfers_.stop();
    const QJsonArray left = transfers_.save();
    if (left.isEmpty())
        QFile::remove(transfersFile_);
    else if (const QString error = saveFile(transfersFile_, QJsonDocument(left).toJson()); !error.isEmpty())
        qWarning().noquote() << error;
}

void FilesSetup::showProgress()
{
    int count = 0;
    qint64 speed = 0;
    for (const TransferQueue::Status& status : transfers_.list()) {
        count += status.state == TransferQueue::State::Running || status.state == TransferQueue::State::Waiting || status.state == TransferQueue::State::Retrying;
        speed += status.bytesPerSecond;
    }
    windows_.setStatusItemText(progressItem, count == 0 ? QString()
        : QCoreApplication::translate("Muxora", "%n transfers", nullptr, count) + u" · "_s
            + QCoreApplication::translate("Muxora", "%1/s").arg(QLocale().formattedDataSize(speed, 1, QLocale::DataSizeTraditionalFormat)));
}

void FilesSetup::askAboutExisting()
{
    const auto question = transfers_.question();
    if (asking_ || !question)
        return;
    DialogRequest request;
    request.name = u"FileExistsDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "The file is there already");
    request.text = QCoreApplication::translate("Muxora", "%1\n\nThere: %2\nNew: %3").arg(question->toText, describe(question->target), describe(question->source));
    DialogField what{.id = whatField, .label = {}, .kind = DialogField::Kind::Choice, .value = 0};
    for (const WayWhenExists& way : waysWhenExists().sliced(1)) // Not to ask again.
        what.choices.append({way.title, int(way.what)});
    what.value = what.choices.first().second;
    request.fields = {what, {allField, QCoreApplication::translate("Muxora", "Do the same with all others of this transfer"), DialogField::Kind::Check, false}};
    request.acceptText = QCoreApplication::translate("Muxora", "Go on");
    request.cancelText = QCoreApplication::translate("Muxora", "Pause the transfer");
    request.minimumSize = QSize(420, 0);
    request.applies = [this, id = question->id] { return transfers_.status(id).has_value(); };
    const auto answered = std::make_shared<bool>(false);
    request.accepted = [this, question, answered](const QVariantMap& values) {
        *answered = true;
        transfers_.answer(*question, WhenExists(values.value(whatField).toInt()), values.value(allField).toBool());
    };
    request.finished = [self = QPointer(this), id = question->id, answered] {
        if (!self)
            return;
        if (!*answered)
            self->transfers_.pause(id);
        self->asking_ = false;
        QMetaObject::invokeMethod(self, &FilesSetup::askAboutExisting, Qt::QueuedConnection);
    };
    asking_ = windows_.openDialog(windows_.context().window, std::move(request)) != 0;
}

void FilesSetup::transferFinished(quint64 id)
{
    if (const auto status = transfers_.status(id)) {
        refresh(status->target, status->to);
        if (status->deleteSource)
            refresh(status->source, {});
        ++(status->state == TransferQueue::State::Failed ? batchFailed_ : batchDone_);
    }
    QMetaObject::invokeMethod(this, &FilesSetup::notifyBatchDone, Qt::QueuedConnection);
}

void FilesSetup::notifyBatchDone()
{
    if (batchDone_ + batchFailed_ == 0)
        return;
    const bool anyActive = std::ranges::any_of(transfers_.list(), [](const TransferQueue::Status& item) {
        return item.state == TransferQueue::State::Waiting || item.state == TransferQueue::State::Running
            || item.state == TransferQueue::State::Retrying || item.state == TransferQueue::State::Asking;
    });
    if (anyActive)
        return;
    const int done = std::exchange(batchDone_, 0);
    const int failed = std::exchange(batchFailed_, 0);
    if (!notify_ || QGuiApplication::applicationState() == Qt::ApplicationActive
        || !windows_.settings().value(notifyWhenDone).toBool())
        return;
    if (windows_.settings().find(u"notifications.system"_s) && !windows_.settings().value(u"notifications.system"_s).toBool())
        return;
    PaneId transfersPane;
    WindowId targetWindow = windows_.context().window;
    for (const TabId& tab : windows_.model().tabs().keys()) {
        if (windows_.tabOptions(tab).contentType == TransfersPage::contentType) {
            if (const auto panes = windows_.model().panes(tab); !panes.isEmpty()) {
                transfersPane = panes.first();
                if (const auto* group = windows_.model().group(windows_.model().groupForTab(tab)))
                    targetWindow = group->windowId;
                break;
            }
        }
    }
    QString text;
    if (failed == 0)
        text = QCoreApplication::translate("Muxora", "%n transfers finished.", nullptr, done);
    else if (done == 0)
        text = QCoreApplication::translate("Muxora", "%n transfers finished with errors.", nullptr, failed);
    else
        text = QCoreApplication::translate("Muxora", "%1 finished, %2 failed.").arg(done).arg(failed);
    notify_({QCoreApplication::translate("Muxora", "Transfers finished"), text, targetWindow, transfersPane});
}

void FilesSetup::openSearch(const FileBrowser& from)
{
    windows_.addTab(windows_.context().window,
                    {QCoreApplication::translate("Muxora", "Find files"), FileSearchPage::contentType,
                     FileSearchPage::stateFor(from.placeId(), from.folder())});
}

void FilesSetup::reveal(const QString& placeId, const FilePath& target)
{
    const WindowId currentWindow = windows_.context().window;
    PaneId foundPane;
    FilesPage* foundPage = nullptr;
    for (const TabId& tab : windows_.model().tabs().keys()) {
        if (windows_.tabOptions(tab).contentType != FilesPage::contentType)
            continue;
        const auto* group = windows_.model().group(windows_.model().groupForTab(tab));
        const bool inWindow = group && group->windowId == currentWindow;
        for (const PaneId& pane : windows_.model().panes(tab)) {
            const QQuickItem* item = workspace_.content(pane);
            auto* page = item ? qobject_cast<FilesPage*>(item->property("files").value<QObject*>()) : nullptr;
            if (!page)
                continue;
            foundPane = pane;
            foundPage = page;
            if (inWindow)
                break;
        }
        if (foundPage && inWindow)
            break;
    }
    if (foundPage) {
        windows_.goToPane(foundPane);
        foundPage->reveal(placeId, target);
        return;
    }
    const FilePath parent = target.parent();
    const TabId tab = windows_.addTab(currentWindow, {QCoreApplication::translate("Muxora", "Files"), FilesPage::contentType,
                                                      FilesPage::stateFor(placeId, parent)});
    if (parent != target && !tab.isNull())
        pendingSelect_.insert(windows_.model().panes(tab).first(), target.name());
}

// Files that are opened.

void FilesSetup::open(const std::shared_ptr<FilePlace>& place, const FilePath& file, bool asText)
{
    if (place->isServer())
        asText_[edits_.open(place, file)] = asText;
    else
        show(LocalFiles::native(file), asText);
}

void FilesSetup::view(const std::shared_ptr<FilePlace>& place, const FilePath& file)
{
    asText_[edits_.open(place, file, true)] = true;
}

void FilesSetup::show(const QString& file, bool asText)
{
    const auto tell = [this, name = QFileInfo(file).fileName()](const QString& text) {
        windows_.setStatus(windows_.context().window, name + u": "_s + text);
    };
    const QMimeType type = QMimeDatabase().mimeTypeForFile(file, QMimeDatabase::MatchExtension);
    if (!asText && !type.isDefault() && !type.inherits(u"text/plain"_s)) {
        if (isProgram(file))
            tell(QCoreApplication::translate("Muxora", "Programs are not started from here."));
        else if (!QDesktopServices::openUrl(QUrl::fromLocalFile(file)))
            tell(QCoreApplication::translate("Muxora", "There is no program to open it."));
        return;
    }
    const QString command = editorCommandFor(QFileInfo(file).fileName(), windows_.settings().value(editors).toArray(),
                                             windows_.settings().value(editor).toString());
    QStringList arguments = QProcess::splitCommand(command);
    if (arguments.isEmpty())
        arguments = {textEditor()};
    const QString program = arguments.takeFirst();
    if (!QProcess::startDetached(program, arguments << QDir::toNativeSeparators(file)))
        tell(QCoreApplication::translate("Muxora", "The editor could not be started: %1").arg(program));
}

void FilesSetup::editChanged(quint64 id)
{
    const RemoteEdits::Status edit = edits_.status(id);
    const QString name = QString::fromUtf8(edit.remote.name());
    using State = RemoteEdits::State;
    switch (edit.state) {
    case State::Downloading:
    case State::Viewing:
        return;
    case State::Uploading:
        windows_.setStatus(windows_.context().window, QCoreApplication::translate("Muxora", "Sending %1 to the server…").arg(name));
        return;
    case State::Watching:
        windows_.setStatus(windows_.context().window, QCoreApplication::translate("Muxora", "%1 is up to date on the server").arg(name));
        refresh(edit.place, edit.remote.parent());
        return;
    case State::Conflict: {
        DialogRequest request;
        request.name = u"EditConflictDialog"_s;
        request.title = QCoreApplication::translate("Muxora", "The file was changed on the server");
        request.text = QCoreApplication::translate("Muxora", "%1 is not the same any more as when you opened it.").arg(edit.remote.text());
        request.fields = {{.id = whatField, .label = {}, .kind = DialogField::Kind::Choice, .value = true,
                           .choices = {{QCoreApplication::translate("Muxora", "Replace it with what you have saved"), true},
                                       {QCoreApplication::translate("Muxora", "Give up your changes and get the new one"), false}}}};
        request.cancelText = QCoreApplication::translate("Muxora", "Later");
        request.accepted = [this, id](const QVariantMap& values) { values.value(whatField).toBool() ? edits_.overwrite(id) : edits_.reload(id); };
        ask(id, std::move(request));
        return;
    }
    case State::Failed: {
        DialogRequest request;
        request.name = u"EditFailedDialog"_s;
        request.title = name;
        request.text = !QFileInfo::exists(edit.localFile) ? edit.text
            : QCoreApplication::translate("Muxora", "Your changes are not on the server: %1\n\nThey are kept in %2").arg(edit.text, QDir::toNativeSeparators(edit.localFile));
        request.acceptText = QCoreApplication::translate("Muxora", "Try again");
        request.cancelText = QCoreApplication::translate("Muxora", "Later");
        request.accepted = [this, id](const QVariantMap&) { edits_.retry(id); };
        ask(id, std::move(request));
        return;
    }
    }
}

void FilesSetup::ask(quint64 id, DialogRequest request)
{
    if (asked_.contains(id))
        return;
    request.finished = [self = QPointer(this), id] {
        if (self)
            self->asked_.remove(id);
    };
    if (windows_.openDialog(windows_.context().window, std::move(request)))
        asked_ << id;
}

} // namespace muxora
