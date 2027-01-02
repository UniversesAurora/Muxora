#include "control/file_control.hpp"

#include "control/session_control.hpp"
#include "files/file_browser.hpp"
#include "files/file_copy.hpp"
#include "files/file_operations.hpp"
#include "files/local_files.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/settings_registry.hpp>

#include <QCoreApplication>
#include <QDateTime>
#include <QMimeDatabase>
#include <QPointer>
#include <QQuickItem>
#include <QTemporaryFile>
#include <QTimeZone>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <vector>

using namespace std::chrono_literals;
using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

constexpr qsizetype sniffSize = 8 * 1024;
constexpr size_t bufferSize = 64 * 1024;
constexpr qsizetype maxLineBytes = 16 * 1024 * 1024;
constexpr qsizetype mostShownOfMatch = 1000;
constexpr qsizetype mostShownOfContext = 200;
constexpr quint64 maxEditableBytes = 16 * 1024 * 1024;
constexpr qsizetype mostTransferFailures = 20;
constexpr int maxPoolThreads = 4;
constexpr auto idleTimeout = 30s;

ResolvedFilePlace filePlaceFromPane(PaneId pane, bool explicitPane, const WindowManager& windows,
                                    const QuickWorkspace& workspace, const FilePlaceLookup& findPlace,
                                    FilePlaceError* problem)
{
    const TabOptions options = windows.paneOptions(pane);
    if (options.contentType == "files"_L1) {
        const QQuickItem* item = workspace.content(pane);
        if (const auto* page = item ? item->property("files").value<QObject*>() : nullptr) {
            const auto* left = qobject_cast<const FileBrowser*>(page->property("left").value<QObject*>());
            const auto* right = qobject_cast<const FileBrowser*>(page->property("right").value<QObject*>());
            if (const FileBrowser* side = page->property("active").toInt() == 1 && right ? right : left)
                return {side->place(), side->folder(), pane};
        }
        auto place = findPlace(options.state.value(u"place"_s).toString());
        return {place ? place : findPlace(LocalPlace::localId),
                FilePath::decoded(options.state.value(u"folder"_s).toString()), pane};
    }
    if (options.contentType == "terminal.ssh"_L1 || options.contentType == "terminal.local"_L1) {
        const QString id = options.contentType == "terminal.local"_L1 ? LocalPlace::localId : remoteSessionReference(options);
        if (const auto place = id.isEmpty() ? nullptr : findPlace(id)) {
            const QString directory = options.state.value(u"directory"_s).toString();
            return {place, directory.isEmpty() ? FilePath{} : place->path(directory), pane};
        }
    }
    if (explicitPane) {
        *problem = FilePlaceError::NoFilesInPane;
        return {.pane = pane};
    }
    return {findPlace(LocalPlace::localId), {}, {}};
}

QByteArrayView completeUtf8(QByteArrayView bytes, bool atEof)
{
    if (atEof)
        return bytes;
    for (qsizetype k = 1; k <= 3 && k <= bytes.size(); ++k) {
        const uchar b = uchar(bytes[bytes.size() - k]);
        if ((b & 0x80) == 0)
            break;
        if ((b & 0xC0) == 0xC0) {
            if (const int len = (b & 0xE0) == 0xC0 ? 2 : (b & 0xF0) == 0xE0 ? 3 : (b & 0xF8) == 0xF0 ? 4 : 1; len > k)
                bytes.chop(k);
            break;
        }
    }
    return bytes;
}

bool looksBinary(QByteArrayView start, quint64 fileSize)
{
    const QByteArrayView head = start.first(std::min(start.size(), sniffSize));
    return head.contains('\0') || !completeUtf8(head, fileSize <= quint64(head.size())).isValidUtf8();
}

class LineReader {
public:
    explicit LineReader(std::unique_ptr<FileReader> reader) : reader_(std::move(reader)), buffer_(bufferSize) {}

    // What has been read and not given out yet.
    [[nodiscard]] QByteArrayView ready() const { return QByteArrayView(buffer_.data() + from_, to_ - from_); }

    bool fill(FileError* error)
    {
        from_ = to_ = 0;
        const qint64 count = reader_->read(buffer_, error);
        to_ = std::max<qint64>(0, count);
        return count >= 0;
    }

    // With its line break; empty at the end of the file. Of a line longer than
    // maxLineBytes the beginning.
    bool next(QByteArray* line, const std::stop_token& stop, FileError* error)
    {
        line->clear();
        cut_ = false;
        for (;;) {
            const qsizetype end = ready().indexOf('\n');
            const QByteArrayView part = end < 0 ? ready() : ready().first(end + 1);
            line->append(part.first(std::min(part.size(), maxLineBytes - line->size())));
            cut_ = cut_ || (line->size() == maxLineBytes && part.size() > 0);
            from_ += part.size();
            if (end >= 0)
                return true;
            if (stop.stop_requested() || !fill(error))
                return false;
            if (ready().isEmpty())
                return true;
        }
    }

    // Whether the last line had more.
    [[nodiscard]] bool wasCut() const { return cut_; }

private:
    std::unique_ptr<FileReader> reader_;
    std::vector<char> buffer_;
    qsizetype from_ = 0;
    qsizetype to_ = 0;
    bool cut_ = false;
};

struct Tail {
    quint64 start = 0;
    qint64 lines = 0; // Fewer than wanted when the file has no more.
};

// Goes back from the end, so that a large file is not read as a whole.
std::optional<Tail> findTail(FileSystem& files, const FilePath& file, quint64 size, qint64 wanted,
                             const std::stop_token& stop, FileError* error)
{
    std::vector<char> buffer(bufferSize);
    qint64 breaks = 0;
    for (quint64 to = size; to > 0;) {
        const quint64 from = to - std::min<quint64>(to, buffer.size());
        const std::span<char> block = std::span(buffer).first(size_t(to - from));
        const auto reader = files.read(file, from, error);
        if (!reader)
            return {};
        reader->expectedEnd = to;
        for (size_t filled = 0; filled < block.size();) {
            const qint64 count = stop.stop_requested() ? -1 : reader->read(block.subspan(filled), error);
            if (count == 0)
                *error = {FileError::Kind::Other, u"The file became shorter while it was read. Read it again."_s};
            if (count <= 0)
                return {};
            filled += size_t(count);
        }
        for (size_t at = block.size(); at-- > 0;) {
            // The break that ends the file begins no other line.
            if (block[at] == '\n' && from + at + 1 < size && ++breaks == wanted)
                return Tail{from + at + 1, wanted};
        }
        to = from;
    }
    return Tail{0, size > 0 ? breaks + 1 : 0};
}

struct OpenText {
    FilePath file;
    quint64 size = 0;
    QString binaryType; // Empty for text.
    LineReader lines;
    qint64 line = 1;   // The number of the next one; negative ones count from the end.
    qint64 wanted = 1; // The first one asked for.
};

std::optional<OpenText> openText(const FilePlace& place, FileSystem& files, const QString& path, const FilePath& current,
                                 qint64 fromLine, const std::stop_token& stop, FileError* error)
{
    const auto file = resolvePath(place, files, path, current, true, error);
    const auto info = file ? files.stat(*file, true, error) : std::nullopt;
    if (!info)
        return {};
    if (info->kind == FileInfo::Kind::Directory) {
        *error = {FileError::Kind::Other, u"This path is a folder, not a file. Use file_list to list it."_s};
        return {};
    }
    auto reader = files.read(*file, 0, error);
    if (!reader)
        return {};
    if (fromLine < 0)
        reader->expectedEnd = std::min<quint64>(info->size, sniffSize);
    OpenText text{.file = *file, .size = info->size, .lines = LineReader(std::move(reader)), .wanted = fromLine};
    if (!text.lines.fill(error))
        return {};
    if (const QByteArrayView start = text.lines.ready(); looksBinary(start, info->size)) {
        text.binaryType = QMimeDatabase().mimeTypeForFileNameAndData(QString::fromUtf8(file->name()),
                                                                     start.first(std::min(start.size(), sniffSize)).toByteArray()).name();
        return text;
    }
    if (fromLine < 0) {
        const auto tail = findTail(files, *file, info->size, -fromLine, stop, error);
        reader = tail ? files.read(*file, tail->start, error) : nullptr;
        if (!reader)
            return {};
        reader->expectedEnd = info->size;
        text.lines = LineReader(std::move(reader));
        text.line = text.wanted = -tail->lines;
    }
    return text;
}

qsizetype lengthWithoutBreak(QStringView line)
{
    if (line.endsWith(u'\n'))
        line.chop(1);
    if (line.endsWith(u'\r'))
        line.chop(1);
    return line.size();
}

QStringView partOf(QStringView line, qsizetype from, qsizetype most)
{
    QStringView part = line.sliced(std::min(from, line.size()));
    if (part.size() > most) {
        part.truncate(most);
        if (!part.isEmpty() && part.back().isHighSurrogate())
            part.chop(1);
    }
    return part;
}

// Of a long line only the part from there on.
FileLine shownLine(qint64 number, QStringView text, qsizetype from, qsizetype most)
{
    const QStringView part = partOf(text, from, most);
    FileLine shown{.line = number, .text = part.toString(), .column = from};
    if (part.size() < text.size())
        shown.lineLength = text.size();
    if (from + part.size() < text.size())
        shown.nextColumn = from + part.size();
    return shown;
}

} // namespace

ResolvedFilePlace resolveFilePlace(const QString& wanted, PaneId matchedPane, PaneId defaultPane,
                                   const WindowManager& windows, const QuickWorkspace& workspace,
                                   const FilePlaceLookup& findPlace, FilePlaceError* problem)
{
    *problem = FilePlaceError::None;
    const QString trimmed = wanted.trimmed();
    if (trimmed.isEmpty()) {
        return defaultPane.isNull() ? ResolvedFilePlace{findPlace(LocalPlace::localId), {}, {}}
                                    : filePlaceFromPane(defaultPane, false, windows, workspace, findPlace, problem);
    }
    if (!matchedPane.isNull() && !windows.model().tabForPane(matchedPane).isNull())
        return filePlaceFromPane(matchedPane, true, windows, workspace, findPlace, problem);
    if (const auto place = findPlace(trimmed))
        return {place, {}, {}};
    *problem = FilePlaceError::UnknownPlace;
    return {};
}

static QString fileKindName(FileInfo::Kind kind)
{
    switch (kind) {
    case FileInfo::Kind::File: return u"file"_s;
    case FileInfo::Kind::Directory: return u"directory"_s;
    case FileInfo::Kind::Link: return u"link"_s;
    case FileInfo::Kind::Other: break;
    }
    return u"other"_s;
}

QVariantMap describeFileEntryVariant(const FileInfo& info)
{
    QVariantMap item{{u"name"_s, QString::fromUtf8(info.name)},
                     {u"kind"_s, fileKindName(info.kind)},
                     {u"size"_s, qint64(info.size)}};
    if (!info.name.isValidUtf8())
        item.insert(u"unreadable_name"_s, true);
    if (info.modified)
        item.insert(u"modified"_s, QDateTime::fromSecsSinceEpoch(*info.modified, QTimeZone::UTC).toString(Qt::ISODate));
    if (info.permissions)
        item.insert(u"permissions"_s, formatOctalPermissions(*info.permissions));
    return item;
}

QJsonObject describeFileEntry(const FileInfo& info)
{
    return QJsonObject::fromVariantMap(describeFileEntryVariant(info));
}

QString fileErrorText(const FileError& error)
{
    if (!error.text.isEmpty())
        return error.text;
    switch (error.kind) {
    case FileError::Kind::NotFound: return QCoreApplication::translate("Muxora", "File or folder not found.");
    case FileError::Kind::Denied: return QCoreApplication::translate("Muxora", "Permission denied.");
    case FileError::Kind::Exists: return QCoreApplication::translate("Muxora", "A file or folder with this name already exists.");
    case FileError::Kind::Unsupported: return QCoreApplication::translate("Muxora", "Operation is not supported.");
    case FileError::Kind::Full: return QCoreApplication::translate("Muxora", "No space left on device.");
    case FileError::Kind::Lost: return QCoreApplication::translate("Muxora", "Connection lost.");
    case FileError::Kind::Other: break;
    }
    return QCoreApplication::translate("Muxora", "File operation failed.");
}

std::optional<DirectorySlice> listDirectory(const FilePlace& place, FileSystem& files, const QString& path,
                                            const FilePath& current, const std::optional<FileMasks>& masks,
                                            qsizetype from, qsizetype limit, const std::stop_token& stop,
                                            FileError* error)
{
    const auto folder = resolvePath(place, files, path, current, true, error);
    const auto folderInfo = folder ? files.stat(*folder, true, error) : std::nullopt;
    if (!folderInfo)
        return {};
    if (folderInfo->kind != FileInfo::Kind::Directory) {
        *error = {FileError::Kind::Other, QCoreApplication::translate("Muxora", "This path is not a folder.")};
        return {};
    }

    const QDateTime now = masks ? QDateTime::currentDateTime() : QDateTime();
    const bool wantFiles = !masks || masks->includesAny(false) || !masks->includesAny(true);
    const bool wantFolders = !masks || masks->includesAny(true) || !masks->includesAny(false);
    QList<FileInfo> matched;
    const bool ok = files.list(*folder, [&](const QList<FileInfo>& batch) {
        for (const FileInfo& info : batch) {
            const bool isDir = info.kind == FileInfo::Kind::Directory;
            if (masks) {
                const FileMasks::Item item{.name = QString::fromUtf8(info.name), .isFolder = isDir,
                                           .size = info.kind == FileInfo::Kind::File ? info.size : 0, .modified = info.modified};
                if (!(isDir ? wantFolders : wantFiles) || !masks->matches(item, now))
                    continue;
            }
            matched.append(info);
        }
        return !stop.stop_requested();
    }, error);
    if (!ok || stop.stop_requested())
        return {};

    std::ranges::sort(matched, [](const FileInfo& a, const FileInfo& b) {
        if ((a.kind == FileInfo::Kind::Directory) != (b.kind == FileInfo::Kind::Directory))
            return a.kind == FileInfo::Kind::Directory;
        const int cmp = QString::fromUtf8(a.name).compare(QString::fromUtf8(b.name), Qt::CaseInsensitive);
        return cmp != 0 ? cmp < 0 : a.name < b.name;
    });

    const qsizetype start = std::clamp<qsizetype>(from, 0, matched.size());
    return DirectorySlice{*folder, matched.sliced(start, std::clamp<qsizetype>(limit, 0, matched.size() - start)), matched.size()};
}

std::optional<FileSlice> readFileLines(const FilePlace& place, FileSystem& files, const QString& path,
                                       const FilePath& current, qint64 fromLine, qint64 maxLines,
                                       qint64 column, qsizetype maxChars, const std::stop_token& stop,
                                       FileError* error)
{
    auto open = openText(place, files, path, current, fromLine, stop, error);
    if (!open)
        return {};
    FileSlice slice{.file = open->file, .fileSize = open->size, .binary = !open->binaryType.isEmpty(), .fromEnd = fromLine < 0,
                    .mimeType = open->binaryType, .firstLine = open->wanted, .lastLine = open->wanted - 1, .column = column};
    QByteArray bytes;
    bool full = false;
    for (qint64 line = open->line; line != 0 && !slice.binary; ++line) { // From the end, -1 is the last.
        if (!open->lines.next(&bytes, stop, error))
            return {};
        if (bytes.isEmpty())
            break;
        if (line < open->wanted)
            continue;
        if (line - open->wanted == maxLines || full) {
            slice.nextLine = line;
            break;
        }
        const QString text = QString::fromUtf8(bytes);
        const qsizetype from = line == open->wanted ? qsizetype(std::min<qint64>(column, text.size())) : 0;
        const qsizetype room = maxChars - slice.text.size();
        const qsizetype length = lengthWithoutBreak(text);
        if (text.size() - from <= room) {
            slice.text += QStringView(text).sliced(from);
        } else if (length - from <= room) { // Without its break, so nothing can follow.
            slice.text += QStringView(text).first(length).sliced(from);
            full = true;
        } else {
            const QStringView part = partOf(QStringView(text).first(length), from, room);
            // Only one that does not fit into any answer is given in parts.
            if (part.isEmpty() || (line > open->wanted && length <= maxChars)) {
                slice.nextLine = line;
                break;
            }
            full = true;
            slice.text += part;
            slice.column = from;
            slice.lineLength = length;
            slice.nextColumn = from + part.size();
        }
        slice.lastLine = line;
        if (open->lines.wasCut())
            slice.cutLine = line;
        slice.damaged = slice.damaged || !bytes.isValidUtf8();
    }
    return slice;
}

std::optional<FileMatches> findFileLines(const FilePlace& place, FileSystem& files, const QString& path,
                                         const FilePath& current, const FileSearch& search,
                                         const std::stop_token& stop, FileError* error)
{
    const auto deadline = std::chrono::steady_clock::now() + search.timeLimit;
    auto open = openText(place, files, path, current, search.fromLine, stop, error);
    if (!open)
        return {};
    FileMatches found{.file = open->file, .fileSize = open->size, .binary = !open->binaryType.isEmpty(),
                      .fromEnd = search.fromLine < 0, .mimeType = open->binaryType};
    QList<FileLine> before;
    qsizetype used = 0;
    QByteArray bytes;
    for (qint64 line = open->line; line != 0 && !found.binary; ++line) {
        if (std::chrono::steady_clock::now() >= deadline) {
            found.timedOut = true;
            found.nextLine = std::max(line, open->wanted);
            break;
        }
        if (!open->lines.next(&bytes, stop, error))
            return {};
        if (bytes.isEmpty())
            break;
        if (line < open->wanted - search.before)
            continue;
        QString text = QString::fromUtf8(bytes);
        text.truncate(lengthWithoutBreak(text));
        if (open->lines.wasCut() && !found.cutLine)
            found.cutLine = line;
        const bool full = found.matches.size() == search.most || used >= search.maxChars;
        if (full && !found.nextLine)
            found.nextLine = line;
        if (const auto match = full || line < open->wanted ? QRegularExpressionMatch() : search.pattern.match(text); match.hasMatch()) {
            const qsizetype from = text.size() > mostShownOfMatch ? std::max<qsizetype>(0, match.capturedStart() - mostShownOfContext) : 0;
            found.matches.append({.match = shownLine(line, text, from, mostShownOfMatch), .before = std::exchange(before, {})});
            used += found.matches.last().match.text.size();
            for (const FileLine& each : found.matches.last().before)
                used += each.text.size();
            continue;
        }
        const bool follows = !found.matches.isEmpty() && line - found.matches.last().match.line <= search.after;
        if (follows) {
            found.matches.last().after.append(shownLine(line, text, 0, mostShownOfContext));
            used += found.matches.last().after.last().text.size();
        } else if (full) {
            break;
        }
        before.append(shownLine(line, text, 0, mostShownOfContext));
        if (before.size() > search.before)
            before.removeFirst();
    }
    return found;
}

bool writeBytes(FileSystem& target, const FilePath& to, QByteArrayView bytes, bool overwrite,
                const std::stop_token& stop, FileError* error)
{
    QTemporaryFile temp;
    if (!temp.open() || temp.write(bytes.data(), bytes.size()) != bytes.size() || !temp.flush()) {
        *error = {FileError::Kind::Other, temp.errorString()};
        return false;
    }
    temp.close();
    LocalFiles local;
    FileCopy copy{.from = LocalFiles::path(temp.fileName()), .to = to,
                  .whenExists = overwrite ? WhenExists::Replace : WhenExists::Ask};
    const FileCopy::Result result = copy.run(local, target, {.keepTimes = false}, stop, error);
    if (result == FileCopy::Result::Done)
        return true;
    const bool direct = copy.part && copy.part->file == to;
    copy.discard(target);
    if (direct)
        error->text += u" It had to be written directly, not replaced by a new one, so it may be incomplete now."_s;
    if (result == FileCopy::Result::Exists)
        *error = {FileError::Kind::Exists, u"The file already exists. Pass overwrite: true to replace it, or old_text to edit part of it."_s};
    return false;
}

bool replaceInTextFile(FileSystem& files, const FilePath& path, const QString& oldText, const QString& newText,
                       const std::stop_token& stop, FileError* error)
{
    const auto before = files.stat(path, true, error);
    if (!before)
        return false;
    if (before->kind != FileInfo::Kind::File) {
        *error = {FileError::Kind::Other, u"This path is not a regular file."_s};
        return false;
    }
    if (before->size > maxEditableBytes) {
        *error = {FileError::Kind::Unsupported, u"The file is larger than 16 MB; edit it in a terminal or transfer it."_s};
        return false;
    }

    auto reader = files.read(path, 0, error);
    if (!reader)
        return false;
    QByteArray raw;
    raw.reserve(qsizetype(before->size));
    std::vector<char> buffer(bufferSize);
    for (;;) {
        if (stop.stop_requested())
            return false;
        const qint64 n = reader->read(buffer, error);
        if (n < 0)
            return false;
        if (n == 0)
            break;
        if (quint64(raw.size() + n) > maxEditableBytes) {
            *error = {FileError::Kind::Unsupported, u"The file is larger than 16 MB."_s};
            return false;
        }
        raw.append(buffer.data(), n);
    }
    const auto after = reader->info(error);
    if (!after)
        return false;
    reader.reset();
    if (after->size != before->size || after->modified != before->modified) {
        *error = {FileError::Kind::Other, u"The file changed while it was being read."_s};
        return false;
    }
    if (raw.contains('\0') || !raw.isValidUtf8()) {
        *error = {FileError::Kind::Unsupported, u"The file is not valid UTF-8 text."_s};
        return false;
    }

    // As bytes, so that all the rest stays as it is, such as a mark at the beginning.
    QByteArray needle = oldText.toUtf8(), replacement = newText.toUtf8();
    qsizetype at = raw.indexOf(needle);
    if (at < 0 && raw.contains("\r\n") && !needle.contains("\r\n") && needle.contains('\n')) {
        needle.replace("\n", "\r\n");
        at = raw.indexOf(needle);
        if (at >= 0 && !replacement.contains("\r\n"))
            replacement.replace("\n", "\r\n");
    }
    if (at < 0) {
        *error = {FileError::Kind::NotFound, u"old_text was not found in the file."_s};
        return false;
    }
    if (raw.indexOf(needle, at + 1) >= 0) {
        *error = {FileError::Kind::Other, u"old_text appears more than once in the file. Include more surrounding text."_s};
        return false;
    }
    raw.replace(at, needle.size(), replacement);
    return writeBytes(files, path, raw, true, stop, error);
}

std::optional<FilePath> moveEntry(const FilePlace& place, FileSystem& files, const FilePath& from, const QString& to,
                                  const FilePath& current, FileError* error)
{
    if (!files.stat(from, false, error))
        return {};
    const bool bareName = !to.contains(u'/') && !to.contains(u'\\') && !to.startsWith(u'~')
        && to != "."_L1 && to != ".."_L1;
    auto dest = resolvePath(place, files, to, bareName ? from.parent() : current, false, error);
    if (!dest)
        return {};

    const LocalFiles local;
    const auto sameNameOnDisk = [&](const FilePath& a, const FilePath& b) {
        return !place.isServer() && a.parent() == b.parent() && local.nameKey(a.name()) == local.nameKey(b.name());
    };
    FileError ignored;
    if (const auto existing = files.stat(*dest, true, &ignored);
        existing && existing->kind == FileInfo::Kind::Directory && !sameNameOnDisk(from, *dest)) {
        dest = dest->child(from.name());
    }
    if (*dest == from) {
        *error = {FileError::Kind::Other, QCoreApplication::translate("Muxora", "Source and destination are the same.")};
        return {};
    }
    if (dest->bytes.startsWith(from.child({}).bytes)) {
        *error = {FileError::Kind::Other, QCoreApplication::translate("Muxora", "A folder cannot be moved into itself.")};
        return {};
    }
    return files.rename(from, *dest, sameNameOnDisk(from, *dest), error) ? dest : std::nullopt;
}

DeleteOutcome deleteEntry(const FilePlace& place, FileSystem& files, const FilePath& path,
                          const std::stop_token& stop, FileError* error)
{
    if (!files.stat(path, false, error))
        return DeleteOutcome::Failed;
    if (!place.isServer() && !LocalFiles::native(path).startsWith(u"\\\\"_s))
        return files.trash(path, error) ? DeleteOutcome::Trashed : DeleteOutcome::Failed;
    return removeTree(files, path, stop, error) ? DeleteOutcome::RemovedPermanently : DeleteOutcome::Failed;
}

std::optional<WhenExists> parseWhenExists(const QString& text)
{
    if (text.isEmpty() || text == "ask"_L1) return WhenExists::Ask;
    if (text == "skip"_L1) return WhenExists::Skip;
    if (text == "replace"_L1) return WhenExists::Replace;
    if (text == "keep_both"_L1) return WhenExists::KeepBoth;
    if (text == "replace_older"_L1) return WhenExists::ReplaceOlder;
    if (text == "replace_other_size"_L1) return WhenExists::ReplaceOtherSize;
    if (text == "continue"_L1) return WhenExists::Continue;
    return std::nullopt;
}

QList<WayWhenExists> waysWhenExists()
{
    return {
        {WhenExists::Ask, u"ask"_s, QCoreApplication::translate("Muxora", "Ask")},
        {WhenExists::Replace, u"replace"_s, QCoreApplication::translate("Muxora", "Replace it")},
        {WhenExists::ReplaceOlder, u"replaceOlder"_s, QCoreApplication::translate("Muxora", "Replace it if the new one is newer")},
        {WhenExists::ReplaceOtherSize, u"replaceOtherSize"_s, QCoreApplication::translate("Muxora", "Replace it if the size differs")},
        {WhenExists::Continue, u"continue"_s, QCoreApplication::translate("Muxora", "Go on where it ends")},
        {WhenExists::KeepBoth, u"keepBoth"_s, QCoreApplication::translate("Muxora", "Keep both")},
        {WhenExists::Skip, u"skip"_s, QCoreApplication::translate("Muxora", "Skip")},
    };
}

WhenExists defaultWhenExists(const SettingsRegistry& settings)
{
    const QList<WayWhenExists> ways = waysWhenExists();
    const auto way = std::ranges::find(ways, settings.value(u"files.whenExists"_s).toString(), &WayWhenExists::id);
    return way == ways.end() ? WhenExists::Ask : way->what;
}

QString defaultTransferMask(const SettingsRegistry& settings)
{
    return FileMasks::asExclude(settings.value(u"files.exclude"_s).toString());
}

static QString transferStateName(TransferQueue::State state)
{
    using State = TransferQueue::State;
    switch (state) {
    case State::Waiting: return u"waiting"_s;
    case State::Running: return u"running"_s;
    case State::Paused: return u"paused"_s;
    case State::Asking: return u"asking"_s;
    case State::Retrying: return u"retrying"_s;
    case State::Failed: return u"failed"_s;
    case State::Done: return u"done"_s;
    }
    return u"waiting"_s;
}

QString transferLoginQuestion(const TransferQueue::Status& status,
                              const std::function<QString(const QString& place)>& questionAbout)
{
    using State = TransferQueue::State;
    if (status.state == State::Done || status.state == State::Failed || status.state == State::Paused)
        return {};
    const QString source = questionAbout(status.source);
    return source.isEmpty() ? questionAbout(status.target) : source;
}

bool isTransferStopped(const TransferQueue& queue, quint64 id,
                       const std::function<QString(const QString& place)>& questionAbout)
{
    const auto status = queue.status(id);
    using State = TransferQueue::State;
    return !status || status->state == State::Done || status->state == State::Failed
           || status->state == State::Asking || status->state == State::Paused || queue.allPaused()
           || !transferLoginQuestion(*status, questionAbout).isEmpty();
}

QVariantMap describeTransferVariant(const TransferQueue::Status& status, const TransferQueue& queue,
                                    const FilePlaceLookup& findPlace)
{
    const auto sourcePlace = findPlace(status.source);
    QVariantMap shown{{u"id"_s, qint64(status.id)},
                      {u"state"_s, transferStateName(status.state)},
                      {u"from_place"_s, status.source},
                      {u"to_place"_s, status.target},
                      {u"from"_s, sourcePlace ? sourcePlace->text(status.from) : status.from.text()},
                      {u"to"_s, status.toText},
                      {u"bytes"_s, qint64(status.bytes)},
                      {u"total_bytes"_s, qint64(status.allBytes)},
                      {u"files"_s, status.files},
                      {u"total_files"_s, status.allFiles},
                      {u"bytes_per_second"_s, status.bytesPerSecond}};
    if (status.roots > 1)
        shown.insert(u"items"_s, status.roots);
    if (status.counting)
        shown.insert(u"counting"_s, true);
    if (status.skipped > 0)
        shown.insert(u"skipped"_s, status.skipped);
    if (!status.text.isEmpty())
        shown.insert(u"error"_s, status.text);
    if (status.failed > 0) {
        shown.insert(u"failed_files"_s, status.failed);
        QVariantList failures;
        const QList<TransferQueue::Failure> all = queue.failures(status.id);
        for (const TransferQueue::Failure& failure : all.first(std::min(all.size(), mostTransferFailures)))
            failures.append(QVariantMap{{u"file"_s, failure.file}, {u"error"_s, failure.text}});
        shown.insert(u"failures"_s, failures);
    }
    return shown;
}

std::optional<QList<FilePath>> resolveTransferSources(const FilePlace& place, FileSystem& files,
                                                      const QStringList& from, const FilePath& current,
                                                      const std::stop_token& stop, FileError* error)
{
    QList<FilePath> resolved;
    resolved.reserve(from.size());
    for (const QString& item : from) {
        if (stop.stop_requested())
            return {};
        const auto path = resolveEntry(place, files, item, current, error);
        if (!path)
            return {};
        resolved.append(*path);
    }
    return resolved;
}

std::optional<ResolvedTransferDestination> resolveTransferDestination(
    const FilePlace& place, FileSystem& files, const QString& to, const FilePath& current,
    qsizetype sourceCount, FileError* error)
{
    const auto resolved = resolvePath(place, files, to, current, false, error);
    if (!resolved)
        return {};
    FileError statError;
    const auto existing = files.stat(*resolved, true, &statError);
    if (statError.kind == FileError::Kind::Lost) {
        *error = std::move(statError);
        return {};
    }
    if (existing && existing->kind == FileInfo::Kind::Directory)
        return ResolvedTransferDestination{.folder = *resolved};
    if (sourceCount == 1 && !to.endsWith(u'/') && !to.endsWith(u'\\') && resolved->parent() != *resolved)
        return ResolvedTransferDestination{.folder = resolved->parent(), .as = {*resolved}};
    return ResolvedTransferDestination{.folder = *resolved};
}

FileRunner::FileRunner(std::function<QString(const QString& place)> question, QObject* parent)
    : QObject(parent), question_(std::move(question)), idle_(new QTimer(this))
{
    idle_->setSingleShot(true);
    connect(idle_, &QTimer::timeout, this, [this] {
        if (running_ == 0)
            places_.clear();
    });
}

FileRunner::~FileRunner()
{
    // The application ends, so nobody else needs them either.
    for (const Place& entry : std::as_const(places_)) {
        if (entry.files)
            entry.files->abort();
    }
    clear();
}

void FileRunner::clear()
{
    ++generation_;
    if (idle_)
        idle_->stop();
    emit stopping();
    places_.clear();
    running_ = 0;
}

void FileRunner::submit(QObject& owner, std::shared_ptr<FilePlace> place,
                        std::function<void(FileSystem& files, const std::stop_token& stop, FileError* error)> work,
                        std::function<void(const QString& asksUser, const FileError& error)> done)
{
    const QString id = place->id();
    if (const QString question = question_(id); !question.isEmpty())
        return done(question, {});
    places_[id].place = place;

    if (!pool_) {
        pool_ = std::make_unique<QThreadPool>();
        pool_->setMaxThreadCount(maxPoolThreads);
    }
    if (idle_)
        idle_->stop();
    ++running_;

    struct Job {
        std::stop_source stop;
        std::atomic<bool> opening{true};
        std::atomic<bool> skipWork{false};
        bool answered = false;
    };
    const auto job = std::make_shared<Job>();
    auto* scope = new QObject(this);
    const QPointer guard(&owner);
    connect(this, &FileRunner::stopping, scope, [job] { job->stop.request_stop(); });
    connect(&owner, &QObject::destroyed, scope, [job] {
        if (!job->answered)
            job->stop.request_stop();
    });
    connect(this, &FileRunner::placeAsks, scope, [this, id, job, guard, done](const QString& asking) {
        if (asking != id || job->answered || !job->opening.load())
            return;
        job->answered = true;
        job->skipWork.store(true);
        if (guard)
            done(question_(id), {});
    });

    const QPointer self(this);
    const QPointer scopeGuard(scope);
    const quint64 generation = generation_;
    pool_->start([self, generation, id, place = std::move(place), job, scopeGuard, guard,
                  work = std::move(work), done = std::move(done)]() mutable {
        const std::stop_token stop = job->stop.get_token();
        FileError error;
        std::shared_ptr<FileSystem> files = stop.stop_requested() ? nullptr : place->open(stop, &error);
        job->opening.store(false);
        if (files && !job->skipWork.load() && !stop.stop_requested())
            work(*files, stop, &error);
        if (!self)
            return;
        QMetaObject::invokeMethod(self, [self, generation, id, files = std::move(files), error = std::move(error),
                                         job, scopeGuard, guard, done = std::move(done)]() mutable {
            delete scopeGuard;
            if (!self || generation != self->generation_)
                return;
            if (const auto it = self->places_.find(id); it != self->places_.end()) {
                if (files && error.kind != FileError::Kind::Lost)
                    it->files = std::move(files);
                else if (error.kind == FileError::Kind::Lost)
                    it->files.reset();
            }
            if (--self->running_ == 0)
                self->armIdle();
            if (!job->answered && guard && !job->stop.stop_requested()) {
                job->answered = true;
                done({}, error);
            }
        }, Qt::QueuedConnection);
    });
}

void FileRunner::armIdle()
{
    idle_->start(idleTimeout);
}

} // namespace muxora
