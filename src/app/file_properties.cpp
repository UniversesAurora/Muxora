#include "file_properties.hpp"

#include "common/background_jobs.hpp"
#include "file_actions.hpp"
#include "files/file_operations.hpp"

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QLocale>
#include <QPointer>
#include <algorithm>
#include <array>
#include <iterator>
#include <limits>
#include <memory>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

const auto sizeField = u"size"_s;
const auto permissionsField = u"permissions"_s;
const auto checksumAlgorithmField = u"checksumAlgorithm"_s;
const auto checksumResultField = u"checksumResult"_s;

struct SpecialBit {
    QLatin1StringView id;
    quint32 bit;
    const char* label;
};
constexpr std::array<SpecialBit, 3> specialBits = {{
    {"setuid"_L1, 04000u, QT_TRANSLATE_NOOP("Muxora", "Set user ID (setuid)")},
    {"setgid"_L1, 02000u, QT_TRANSLATE_NOOP("Muxora", "Set group ID (setgid)")},
    {"sticky"_L1, 01000u, QT_TRANSLATE_NOOP("Muxora", "Sticky bit")},
}};

DialogField makeField(const QString& id, const QString& label, DialogField::Kind kind, QVariant value)
{
    return {.id = id, .label = label, .kind = kind, .value = std::move(value)};
}

TreeSize addTrees(TreeSize a, const TreeSize& b) { return {a.bytes + b.bytes, a.files + b.files, a.folders + b.folders, a.skipped + b.skipped}; }

QString formatBytes(quint64 bytes)
{
    const QLocale locale;
    const QString exact = QCoreApplication::translate("Muxora", "%1 bytes").arg(locale.toString(bytes));
    return bytes < 1024 ? exact
                        : QCoreApplication::translate("Muxora", "%1 (%2)")
                              .arg(locale.formattedDataSize(qint64(bytes), 1, QLocale::DataSizeTraditionalFormat), exact);
}

QString formatTreeSize(const TreeSize& size)
{
    const auto clamped = [](quint64 n) { return int(std::min<quint64>(n, quint64(std::numeric_limits<int>::max()))); };
    QStringList parts;
    if (size.files > 0) parts << QCoreApplication::translate("Muxora", "%n files", nullptr, clamped(size.files));
    if (size.folders > 0) parts << QCoreApplication::translate("Muxora", "%n folders", nullptr, clamped(size.folders));
    if (size.skipped > 0) parts << QCoreApplication::translate("Muxora", "%n unreadable", nullptr, clamped(size.skipped));
    const QString text = formatBytes(size.bytes);
    return parts.isEmpty() ? text : text + u" · "_s + parts.join(u", "_s);
}

QString typeName(const FileInfo& info)
{
    switch (info.kind) {
    case FileInfo::Kind::File: return QCoreApplication::translate("Muxora", "File");
    case FileInfo::Kind::Directory: return QCoreApplication::translate("Muxora", "Folder");
    case FileInfo::Kind::Link:
        return info.leadsToDirectory ? QCoreApplication::translate("Muxora", "Symbolic link (folder)")
                                     : QCoreApplication::translate("Muxora", "Symbolic link");
    case FileInfo::Kind::Other: return QCoreApplication::translate("Muxora", "Other");
    }
    return {};
}

QString commonText(const QList<FileInfo>& infos, const auto& pick)
{
    if (infos.isEmpty())
        return {};
    const QString first = pick(infos.first());
    return std::ranges::all_of(infos, [&](const FileInfo& i) { return pick(i) == first; }) ? first : QString();
}

QString formatOctal(quint32 bits) { return QString::number(bits & 07777, 8).rightJustified((bits & 07000) ? 4 : 3, u'0'); }

std::optional<quint32> parseOctal(const QString& text)
{
    bool ok = false;
    const uint bits = text.trimmed().toUInt(&ok, 8);
    return ok && bits <= 07777 ? std::optional<quint32>(bits) : std::nullopt;
}

struct PropertiesState {
    QPointer<WindowManager> windows;
    quint64 dialogId = 0;
    std::shared_ptr<FilePlace> place;
    QList<FilePath> dirPaths, filePaths;
    QList<QByteArray> fileNames;
    TreeSize baseFiles;
    // Resetting a job cancels its detached worker without waiting.
    std::shared_ptr<BackgroundJobs> sizeJob, checksumJob, linkJob;
    QString checksumText;
    bool permissionsEdited = false, entersEdited = false;
    quint32 specialEdited = 0; // Bits that were ticked or unticked.

    void setField(const QString& id, const QVariant& value, const std::optional<QString>& actionText = {}) const
    {
        if (windows && dialogId) windows->setDialogField(dialogId, id, value, actionText);
    }

    using Post = std::function<void(std::function<void(PropertiesState&)>)>;

    void runJob(const std::shared_ptr<PropertiesState>& self, std::shared_ptr<BackgroundJobs>& slot,
                std::function<void(FileSystem&, const std::stop_token&, const Post&)> work,
                std::function<void(PropertiesState&, const QString&)> onFailed)
    {
        slot = std::make_shared<BackgroundJobs>();
        Post post = [weak = std::weak_ptr(self), run = std::weak_ptr(slot)](std::function<void(PropertiesState&)> fn) {
            QMetaObject::invokeMethod(qApp, [weak, run, fn = std::move(fn)] {
                if (const auto s = weak.lock(); s && !run.expired()) fn(*s);
            });
        };
        slot->add([place = place, post = std::move(post), work = std::move(work), onFailed = std::move(onFailed)](const std::stop_token& stop) {
            FileError error;
            if (const auto files = place->open(stop, &error))
                work(*files, stop, post);
            else if (!stop.stop_requested())
                post([text = error.text, onFailed](PropertiesState& s) { onFailed(s, text); });
        });
    }

    void finishSize(const QString& text)
    {
        sizeJob.reset();
        setField(sizeField, text, QCoreApplication::translate("Muxora", "Calculate"));
    }

    void finishChecksum(const QString& text, bool copyable)
    {
        checksumJob.reset();
        checksumText = copyable ? text : QString();
        setField(checksumAlgorithmField, {}, QCoreApplication::translate("Muxora", "Calculate"));
        setField(checksumResultField, text, copyable ? QCoreApplication::translate("Muxora", "Copy") : QString());
    }

    void toggleSize(const std::shared_ptr<PropertiesState>& self)
    {
        if (sizeJob) return finishSize(QCoreApplication::translate("Muxora", "Stopped"));
        setField(sizeField, QCoreApplication::translate("Muxora", "Calculating…"), QCoreApplication::translate("Muxora", "Stop"));
        runJob(self, sizeJob, [dirs = dirPaths, base = baseFiles](FileSystem& files, const std::stop_token& stop, const Post& post) {
                TreeSize total = base;
                QElapsedTimer timer;
                timer.start();
                FileError error;
                for (const FilePath& dir : dirs) {
                    const auto part = sizeOfTree(files, dir, stop, [&](const TreeSize& current) {
                        if (timer.elapsed() >= 100) {
                            timer.restart();
                            post([text = formatTreeSize(addTrees(total, current))](PropertiesState& s) { s.setField(sizeField, text); });
                        }
                    }, &error);
                    if (!part) {
                        if (!stop.stop_requested()) post([text = error.text](PropertiesState& s) { s.finishSize(text); });
                        return;
                    }
                    total = addTrees(total, *part);
                }
                if (!stop.stop_requested()) post([text = formatTreeSize(total)](PropertiesState& s) { s.finishSize(text); }); }, [](PropertiesState& s, const QString& text) { s.finishSize(text); });
    }

    void toggleChecksum(const std::shared_ptr<PropertiesState>& self, const QVariantMap& values)
    {
        if (checksumJob)
            return finishChecksum(checksumText.isEmpty() ? QCoreApplication::translate("Muxora", "Stopped") : checksumText, !checksumText.isEmpty());
        checksumText.clear();
        const auto algorithm = FileSystem::Checksum(values.value(checksumAlgorithmField).toInt());
        setField(checksumAlgorithmField, {}, QCoreApplication::translate("Muxora", "Stop"));
        setField(checksumResultField, QCoreApplication::translate("Muxora", "Calculating…"), QString());
        runJob(self, checksumJob, [filesToHash = filePaths, names = fileNames, algorithm](FileSystem& files, const std::stop_token& stop, const Post& post) {
                QStringList lines;
                bool anyHash = false;
                const bool multi = filesToHash.size() > 1;
                QElapsedTimer timer;
                timer.start();
                for (qsizetype i = 0; i < filesToHash.size() && !stop.stop_requested(); ++i) {
                    FileError fileError;
                    const auto digest = files.checksum(filesToHash[i], algorithm, stop, &fileError);
                    if (stop.stop_requested()) return;
                    if (digest) {
                        anyHash = true;
                        const QString hex = QString::fromLatin1(*digest);
                        lines << (multi ? hex + u"  "_s + QString::fromUtf8(names[i]) : hex);
                    } else {
                        const char* fallback = fileError.kind == FileError::Kind::Unsupported
                            ? QT_TRANSLATE_NOOP("Muxora", "This server does not support computing checksums.")
                            : QT_TRANSLATE_NOOP("Muxora", "Could not compute the checksum.");
                        const QString reason = fileError.text.isEmpty() ? QCoreApplication::translate("Muxora", fallback) : fileError.text;
                        if (fileError.kind == FileError::Kind::Unsupported) { lines = {reason}; break; }
                        lines << (multi ? QString::fromUtf8(names[i]) + u": "_s + reason : reason);
                    }
                    if (timer.elapsed() < 100)
                        continue;
                    timer.restart();
                    post([joined = lines.join(u'\n')](PropertiesState& s) { s.checksumText = joined; s.setField(checksumResultField, joined); });
                }
                if (!stop.stop_requested())
                    post([finalText = lines.join(u'\n'), anyHash](PropertiesState& s) { s.finishChecksum(finalText, anyHash); }); }, [](PropertiesState& s, const QString& text) { s.finishChecksum(text, false); });
    }
};

} // namespace

void openFileProperties(WindowManager& windows, WindowId window, FileBrowser& browser)
{
    const QList<FileInfo> selected = browser.selected();
    const QList<FilePath> paths = browser.selectedPaths();
    Q_ASSERT(!selected.isEmpty() && selected.size() == paths.size());

    const FileInfo& first = selected.first();
    const bool single = selected.size() == 1;
    QList<FileInfo> changeable; // Links are never changed.
    std::ranges::copy_if(selected, std::back_inserter(changeable), [](const FileInfo& i) { return i.kind != FileInfo::Kind::Link; });
    const auto bitsOf = [](const FileInfo& i) { return i.permissions.value_or(0) & 07777; };
    const bool hasPermissions = !changeable.isEmpty() && changeable.first().permissions.has_value();
    const bool hasOwner = hasPermissions || std::ranges::any_of(changeable, [](const FileInfo& i) { return i.user || i.group || !i.userName.isEmpty() || !i.groupName.isEmpty(); });

    auto state = std::make_shared<PropertiesState>();
    state->windows = &windows;
    state->place = browser.place();
    for (qsizetype i = 0; i < selected.size(); ++i) {
        const FileInfo& info = selected[i];
        if (info.kind == FileInfo::Kind::Directory) {
            state->dirPaths << paths[i];
            continue;
        }
        state->baseFiles.bytes += info.kind == FileInfo::Kind::File ? info.size : 0;
        ++state->baseFiles.files;
        if (info.kind == FileInfo::Kind::File || (info.kind == FileInfo::Kind::Link && !info.leadsToDirectory)) {
            state->filePaths << paths[i];
            state->fileNames << info.name;
        }
    }
    const bool hasDirs = !state->dirPaths.isEmpty();

    DialogRequest request;
    request.name = u"FilePropertiesDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Properties of %1").arg(joinedNames(selected));
    request.minimumSize = QSize(480, 0);

    DialogField size = makeField(sizeField, QCoreApplication::translate("Muxora", "Size"), DialogField::Kind::Info,
                                 formatBytes(single ? first.size : state->baseFiles.bytes));
    if (hasDirs) {
        size.value = state->baseFiles.bytes > 0
                         ? QCoreApplication::translate("Muxora", "%1 (excluding folders)").arg(formatBytes(state->baseFiles.bytes))
                         : QCoreApplication::translate("Muxora", "Not calculated");
        size.actionText = QCoreApplication::translate("Muxora", "Calculate");
        size.action = [state](const QVariantMap&) { state->toggleSize(state); };
    }
    const auto location = makeField(u"location"_s, QCoreApplication::translate("Muxora", "Location"), DialogField::Kind::Info, browser.address());
    if (single) {
        request.fields << makeField(u"name"_s, QCoreApplication::translate("Muxora", "Name"), DialogField::Kind::Info, QString::fromUtf8(first.name))
                       << location << makeField(u"type"_s, QCoreApplication::translate("Muxora", "Type"), DialogField::Kind::Info, typeName(first)) << std::move(size);
        if (first.modified)
            request.fields << makeField(u"modified"_s, QCoreApplication::translate("Muxora", "Modified"), DialogField::Kind::Info,
                                        QLocale().toString(QDateTime::fromSecsSinceEpoch(*first.modified), QLocale::LongFormat));
        if (first.kind == FileInfo::Kind::Link)
            request.fields << makeField(u"linkTarget"_s, QCoreApplication::translate("Muxora", "Link target"), DialogField::Kind::Info,
                                        QCoreApplication::translate("Muxora", "Reading…"));
    } else {
        request.fields << location << makeField(u"items"_s, QCoreApplication::translate("Muxora", "Items"), DialogField::Kind::Info, joinedNames(selected)) << std::move(size);
    }

    // What differs starts empty, and stays as it is when it is left so.
    const quint32 initialBits = hasPermissions ? bitsOf(changeable.first()) : 0;
    const bool mixed = !std::ranges::all_of(changeable, [&](const FileInfo& i) { return bitsOf(i) == initialBits; });
    const QString initialOwner = commonText(changeable, [](const FileInfo& i) { return i.userName.isEmpty() && i.user ? QString::number(*i.user) : i.userName; });
    const QString initialGroup = commonText(changeable, [](const FileInfo& i) { return i.groupName.isEmpty() && i.group ? QString::number(*i.group) : i.groupName; });
    if (hasPermissions) {
        request.fields << makeField(permissionsField, QCoreApplication::translate("Muxora", "Permissions, as for chmod"), DialogField::Kind::Text, mixed ? QString() : formatOctal(initialBits));
        for (const SpecialBit& s : specialBits)
            request.fields << makeField(QString::fromLatin1(s.id), QCoreApplication::translate("Muxora", s.label), DialogField::Kind::Check, std::ranges::all_of(changeable, [&](const FileInfo& i) { return (bitsOf(i) & s.bit) != 0; }));
    }
    if (hasOwner)
        request.fields << makeField(u"owner"_s, QCoreApplication::translate("Muxora", "Owner"), DialogField::Kind::Text, initialOwner)
                       << makeField(u"group"_s, QCoreApplication::translate("Muxora", "Group"), DialogField::Kind::Text, initialGroup);
    if (hasDirs && (hasPermissions || hasOwner)) {
        request.fields << makeField(u"below"_s, QCoreApplication::translate("Muxora", "Also for everything in the folders"), DialogField::Kind::Check, false);
        if (hasPermissions)
            request.fields << makeField(u"enters"_s, QCoreApplication::translate("Muxora", "Whoever may read a folder may also enter it"), DialogField::Kind::Check, !mixed);
    }
    if (!state->filePaths.isEmpty()) {
        request.fields << DialogField{.id = checksumAlgorithmField, .label = QCoreApplication::translate("Muxora", "Checksum"), .kind = DialogField::Kind::Choice, .value = int(FileSystem::Checksum::Sha256), .choices = {{u"MD5"_s, int(FileSystem::Checksum::Md5)}, {u"SHA-1"_s, int(FileSystem::Checksum::Sha1)}, {u"SHA-256"_s, int(FileSystem::Checksum::Sha256)}, {u"SHA-512"_s, int(FileSystem::Checksum::Sha512)}}, .actionText = QCoreApplication::translate("Muxora", "Calculate"), .action = [state](const QVariantMap& v) { state->toggleChecksum(state, v); }}
                       << DialogField{.id = checksumResultField, .label = QCoreApplication::translate("Muxora", "Checksum result"), .kind = DialogField::Kind::Lines, .value = QString(), .readOnly = true, .shown = [](const QVariantMap& v) { return !v.value(checksumResultField).toString().isEmpty(); }, .action = [state](const QVariantMap&) { if (!state->checksumText.isEmpty()) QGuiApplication::clipboard()->setText(state->checksumText); }};
    }

    if (!state->filePaths.isEmpty() || hasPermissions) {
        request.changed = [state, mixed, hasPermissions](const QString& id, const QVariantMap& v) {
            if (id == checksumAlgorithmField) {
                state->finishChecksum({}, false);
                return;
            }
            if (!hasPermissions)
                return;
            if (id == permissionsField) {
                state->permissionsEdited = true;
                const auto bits = parseOctal(v.value(permissionsField).toString());
                if (bits)
                    for (const SpecialBit& s : specialBits) state->setField(QString::fromLatin1(s.id), (*bits & s.bit) != 0);
                if (mixed && !state->entersEdited) state->setField(u"enters"_s, bits.has_value());
            } else if (const auto s = std::ranges::find_if(specialBits, [&](const SpecialBit& bit) { return id == bit.id; }); s != specialBits.end()) {
                state->permissionsEdited = true;
                state->specialEdited |= s->bit;
                if (const auto bits = parseOctal(v.value(permissionsField).toString()))
                    state->setField(permissionsField, formatOctal(v.value(id).toBool() ? *bits | s->bit : *bits & ~s->bit));
            } else if (id == u"enters"_s)
                state->permissionsEdited = state->entersEdited = true;
        };
    }

    if (!hasPermissions && !hasOwner) {
        request.cancellable = false;
        request.acceptText = QCoreApplication::translate("Muxora", "Close");
    } else {
        if (hasPermissions)
            request.problem = [mixed](const QVariantMap& v) {
                const QString text = v.value(permissionsField).toString();
                return parseOctal(text) || (mixed && text.trimmed().isEmpty()) ? QString() : QCoreApplication::translate("Muxora", "Enter octal permissions from 0000 to 7777.");
            };
        request.accepted = [side = QPointer(&browser), paths, state, hasPermissions, hasOwner, hasDirs, initialOwner, initialGroup](const QVariantMap& v) {
            if (!side) return;
            PermissionChange change{.below = hasDirs && v.value(u"below"_s).toBool()};
            bool ownerEdited = false;
            if (hasOwner) {
                if (const QString o = v.value(u"owner"_s).toString().trimmed(); o != initialOwner && !o.isEmpty()) ownerEdited = !(change.user = o).isEmpty();
                if (const QString g = v.value(u"group"_s).toString().trimmed(); g != initialGroup && !g.isEmpty()) ownerEdited = !(change.group = g).isEmpty();
            }
            bool anyChange = ownerEdited;
            if (hasPermissions) {
                const auto bits = parseOctal(v.value(permissionsField).toString());
                if (state->permissionsEdited || (bits && change.below && !ownerEdited)) {
                    quint32 ticked = 0;
                    for (const SpecialBit& s : specialBits)
                        if (v.value(QString::fromLatin1(s.id)).toBool()) ticked |= s.bit;
                    change.set = bits.value_or(ticked & state->specialEdited);
                    change.clear = ~change.set & (bits ? 07777 : state->specialEdited);
                    change.entersFolders = hasDirs && v.value(u"enters"_s).toBool();
                    anyChange = true;
                }
            }
            if (anyChange)
                side->change(state->place, [paths, change](FileSystem& files, const std::stop_token& stop, FileError* error) {
                    return forEach(paths, stop, error, [&](const FilePath& p, FileError* problem) { return changePermissions(files, p, change, stop, problem); });
                });
        };
    }

    request.finished = [state] { state->dialogId = 0; state->sizeJob.reset(); state->checksumJob.reset(); state->linkJob.reset(); };
    state->dialogId = windows.openDialog(window, std::move(request));
    if (state->dialogId && single && first.kind == FileInfo::Kind::Link) {
        const auto finish = [](PropertiesState& s, const QString& text) { s.linkJob.reset(); s.setField(u"linkTarget"_s, text); };
        state->runJob(state, state->linkJob, [place = state->place, link = paths.first(), finish](FileSystem& files, const std::stop_token& stop, const PropertiesState::Post& post) {
                FileError error;
                const auto target = files.linkTarget(link, &error);
                if (!stop.stop_requested())
                    post([display = target ? place->text(*target) : error.text, finish](PropertiesState& s) { finish(s, display); }); }, finish);
    }
}

} // namespace muxora
