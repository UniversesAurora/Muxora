#include "trzsz.hpp"

#include "file_transfer.hpp"
#include "files/file_copy.hpp"
#include "files/local_files.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <zlib.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <utility>

namespace muxora {

using namespace Qt::StringLiterals;

namespace {

constexpr QByteArrayView triggerStart = "::TRZSZ:TRANSFER:";
constexpr qsizetype longestTrigger = 128;
constexpr qsizetype longestText = 1024 * 1024; // Of names, settings and messages.
constexpr qint64 firstChunk = 1024;
constexpr char escapeByte = '\xEE';

// Of what the other side sends, which may be short and still become huge.
std::optional<QByteArray> uncompressed(const QByteArray& base64, qint64 longest)
{
    const auto data = QByteArray::fromBase64Encoding(base64, QByteArray::AbortOnBase64DecodingErrors);
    z_stream stream{};
    if (!data || inflateInit(&stream) != Z_OK)
        return {};
    const auto end = qScopeGuard([&] { inflateEnd(&stream); });
    stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.decoded.constData()));
    stream.avail_in = uInt(data.decoded.size());
    QByteArray result;
    std::array<char, 64 * 1024> buffer;
    int state = Z_OK;
    while (state == Z_OK) {
        stream.next_out = reinterpret_cast<Bytef*>(buffer.data());
        stream.avail_out = uInt(buffer.size());
        state = inflate(&stream, Z_NO_FLUSH);
        result.append(buffer.data(), qsizetype(buffer.size() - stream.avail_out));
        if (result.size() > longest)
            return {};
    }
    if (state != Z_STREAM_END)
        return {};
    return result;
}

QByteArray compressed(QByteArrayView bytes)
{
    if (bytes.isEmpty())
        return "eJwDAAAAAAE="; // Qt leaves this out.
    // Without the size that Qt puts before it.
    return qCompress(reinterpret_cast<const uchar*>(bytes.data()), bytes.size()).sliced(4).toBase64();
}

// tmux sends its status line between what the program writes.
QByteArray withoutTmuxStatus(QByteArray line)
{
    for (;;) {
        const qsizetype begin = line.indexOf("\x1bP=");
        if (begin < 0)
            return line;
        const qsizetype second = line.indexOf("\x1bP=", begin + 3);
        const qsizetype end = second < 0 ? -1 : line.indexOf("\x1b\\", second + 3);
        if (end < 0)
            return line.first(begin);
        line.remove(begin, end + 2 - begin);
    }
}

} // namespace

std::optional<TrzszStart::Found> TrzszStart::find(QByteArrayView output)
{
    if (begun_.isEmpty() && !output.contains(':'))
        return {};
    // Up to where the line ends, or, in tmux, where the cursor goes elsewhere.
    static const QRegularExpression trigger(u"^::TRZSZ:TRANSFER:([SRD]):\\d+\\.\\d+\\.\\d+(?::(\\d{1,32}))?(?::\\d{1,5})?(?:#R)?(?:\\r\\n|\\r|\\n|(?=\\x1b))"_s);
    QByteArray combined;
    QByteArrayView all = output;
    const qsizetype shown = begun_.size();
    if (!begun_.isEmpty()) {
        combined = std::exchange(begun_, {}) + output;
        all = combined;
    }
    for (qsizetype at = all.indexOf(triggerStart); at >= 0; at = all.indexOf(triggerStart, at + 2)) {
        const QByteArrayView text = all.sliced(at, std::min(longestTrigger, all.size() - at));
        const auto match = trigger.match(QString::fromLatin1(text), 0, QRegularExpression::PartialPreferFirstMatch);
        if (match.hasPartialMatch() && text.size() < longestTrigger) {
            begun_ = text.toByteArray();
            return {};
        }
        if (!match.hasMatch())
            continue;
        const QByteArrayView rest = all.sliced(at + match.capturedEnd());
        // What a transfer that is over has left on the screen of tmux.
        constexpr std::array<QByteArrayView, 5> later{"#CFG:", "Saved", "Cancelled", "Stopped", "Interrupted"};
        if (std::ranges::any_of(later, [&](QByteArrayView word) { return rest.contains(word); }))
            continue;
        // tmux may also write the same once more. The programs say with the
        // last digits where they run: 00 is elsewhere, 10 is on Windows.
        const QString id = match.captured(2);
        const auto endsWith = [&](QStringView digits) { return id.size() == 13 && id.endsWith(digits); };
        if (id.size() > 6 && !endsWith(u"00")) {
            if (seen_.contains(id))
                continue;
            seen_.append(id);
        }
        return Found{
            .trigger = {.programSends = match.capturedView(1) == u'S',
                        .directory = match.capturedView(1) == u'D',
                        .windowsServer = id == u'1' || endsWith(u"10")},
            .before = std::max<qsizetype>(0, at - shown),
            .rest = rest.toByteArray(),
        };
    }
    for (qsizetype size = std::min(triggerStart.size() - 1, all.size()); size > 0; --size) {
        if (all.endsWith(triggerStart.first(size))) {
            begun_ = all.last(size).toByteArray();
            break;
        }
    }
    return {};
}

// The first version of the protocol, which every program knows: all is
// answered before more is sent, in lines such as "#SIZE:12".
class FileTransfer::TrzszEngine {
public:
    TrzszEngine(FileTransfer& transfer, const TrzszTrigger& trigger)
        : transfer_(transfer), throughConsole_(trigger.windowsServer || trigger.throughConsole), newline_(trigger.windowsServer ? "!\n" : "\n")
    {
    }

    [[nodiscard]] bool canceledThere() const { return canceledThere_; }

    bool answer(bool confirm)
    {
        answered_ = true;
        return sendJson("ACT", {
                                   {u"lang"_s, u"cpp"_s},
                                   {u"version"_s, u"1.2.2"_s},
                                   {u"confirm"_s, confirm},
                                   {u"newline"_s, throughConsole_ ? u"!\n"_s : u"\n"_s},
                                   {u"protocol"_s, 1},
                                   {u"binary"_s, !throughConsole_},
                                   {u"support_dir"_s, true},
                               });
    }

    // Ends it there too.
    void stop()
    {
        if (!answered_) {
            answer(false);
            return;
        }
        if (endedThere_)
            return;
        transfer_.tell(QCoreApplication::translate("Muxora", "Canceling the transfer…"), false);
        // First what is on the way, which would end up on the screen. Once the
        // last answer is there too, nothing more is sent without another.
        transfer_.flush();
        const QDeadlineTimer latest(std::chrono::seconds{answerSeconds});
        while (!latest.hasExpired() && transfer_.wait(500))
            transfer_.read_ = transfer_.input_.size();
        sendText("fail", failure_.isEmpty() ? "Stopped"_ba : failure_.toUtf8());
    }

    bool receive(const QString& folder)
    {
        folder_ = LocalFiles::path(folder);
        if (!answer(true) || !receiveSettings())
            return false;
        const auto count = receiveNumber("NUM");
        if (!count || !sendNumber("SUCC", *count))
            return false;
        for (qint64 i = 0; i < *count; ++i) {
            const auto entry = receiveName();
            const auto path = entry ? place(*entry) : std::nullopt;
            if (!path)
                return false;
            const QByteArray root = entry->names.size() > 1
                                        ? directories_.value({entry->id, entry->names.constFirst()}).name()
                                        : path->name();
            if (!sendText("SUCC", root) || (!entry->directory && !receiveFile(*path, entry->names.join('/'))))
                return false;
            keepName(root);
        }
        return sendText("EXIT", tmux_ ? QCoreApplication::translate("Muxora", "Received %1").arg(names_.join(u", "_s)).toUtf8() : QByteArray());
    }

    bool send(const QStringList& paths)
    {
        QList<Entry> entries;
        for (const QString& name : paths) {
            const FilePath path = LocalFiles::path(name);
            QSet<FilePath> within;
            if (!collect({.id = int(entries.size()), .names = {path.name()}, .path = path}, within, entries))
                return false;
        }
        if (!answer(true) || !receiveSettings())
            return false;
        QSet<QByteArray> names;
        for (const Entry& entry : std::as_const(entries)) {
            const QByteArray name = entry.names.join('/');
            if (entry.directory && !directory_)
                return fail(name, QCoreApplication::translate("Muxora", "It is a folder. “trz -d” takes folders."));
            if (overwrite_ && names.contains(name))
                return fail(name, QCoreApplication::translate("Muxora", "There are two with this name."));
            names.insert(name);
        }
        if (!sendNumber("NUM", entries.size()) || !isAnswered(entries.size()))
            return false;
        for (const Entry& entry : std::as_const(entries)) {
            if (!sendEntry(entry))
                return false;
        }
        return sendText("EXIT", tmux_ ? QCoreApplication::translate("Muxora", "Sent %1").arg(names_.join(u", "_s)).toUtf8() : QByteArray());
    }

private:
    struct Entry {
        int id = 0; // The same for all that is in one folder.
        QList<QByteArray> names; // From that folder on.
        bool directory = false;
        FilePath path;
        std::optional<quint32> permissions;
    };

    // What arrives of a file, no more than it was said to be.
    struct Content {
        std::FILE* file;
        qint64 left;
        QCryptographicHash hash{QCryptographicHash::Md5};

        bool add(QByteArrayView bytes)
        {
            if (bytes.size() > left || std::fwrite(bytes.data(), 1, size_t(bytes.size()), file) != size_t(bytes.size()))
                return false;
            hash.addData(bytes);
            left -= bytes.size();
            return true;
        }
    };

    bool fail(const QByteArray& name, const QString& why)
    {
        failure_ = QString::fromUtf8(name) + u": " + why;
        transfer_.tellFailure(name, why);
        return false;
    }

    void keepName(const QByteArray& name)
    {
        if (const QString text = QString::fromUtf8(name); !names_.contains(text))
            names_.append(text);
    }

    bool sendLine(QByteArrayView type, QByteArrayView content)
    {
        return transfer_.put('#' + type.toByteArray() + ':' + content + newline_);
    }
    bool sendNumber(QByteArrayView type, qint64 number) { return sendLine(type, QByteArray::number(number)); }
    bool sendText(QByteArrayView type, QByteArrayView text) { return sendLine(type, compressed(text)); }
    bool sendJson(QByteArrayView type, const QJsonObject& object)
    {
        return sendText(type, QJsonDocument(object).toJson(QJsonDocument::Compact));
    }

    // Whether there is something to read, after waiting for it.
    bool more() { return !transfer_.canceled() && transfer_.waitForInput(timeout_); }

    // Up to there, or all there is.
    QByteArrayView take(qsizetype end)
    {
        const auto input = QByteArrayView(transfer_.input_).sliced(transfer_.read_);
        const auto taken = end < 0 ? input : input.first(end);
        transfer_.read_ += taken.size();
        return taken;
    }
    [[nodiscard]] qsizetype findInput(char byte) const
    {
        const qsizetype at = transfer_.input_.indexOf(byte, transfer_.read_);
        return at < 0 ? -1 : at - transfer_.read_;
    }

    // `broken`: tmux breaks lines that are too long for it.
    std::optional<QByteArray> readLine(bool broken)
    {
        QByteArray line;
        while (more()) {
            const qsizetype end = findInput('\n');
            const auto part = take(end);
            if (part.contains('\x03')) { // Ctrl+C has ended the program.
                endedThere_ = canceledThere_ = true;
                return {};
            }
            line += part;
            if (line.size() > longestLine())
                return {};
            if (end < 0)
                continue;
            ++transfer_.read_;
            if (!broken || !line.endsWith('\r'))
                return line;
            line.chop(1);
        }
        return {};
    }

    // A console of Windows breaks lines, moves the cursor in between, and may
    // write the character before that once more.
    std::optional<QByteArray> readConsoleLine()
    {
        constexpr auto isLetter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
        constexpr auto isDigit = [](char c) { return c >= '0' && c <= '9'; };
        QByteArray line;
        char last = 0;
        bool sequence = false;
        bool newLine = false;
        bool moved = false;
        bool home = false;
        bool wasHome = false;
        while (more()) {
            const qsizetype end = findInput('!');
            for (const char c : take(end)) {
                if (c == '\x03') {
                    endedThere_ = canceledThere_ = true;
                    return {};
                }
                newLine |= c == '\n';
                if (sequence) {
                    sequence = !isLetter(c);
                    moved |= c == 'H' && isDigit(last);
                    home |= c == 'H' && last == '[';
                    last = c;
                } else if (c == '\x1b') {
                    sequence = true;
                    last = c;
                } else if (isLetter(c) || isDigit(c) || QByteArrayView("#:+/=").contains(c)) {
                    if (std::exchange(moved, false) && newLine && !line.isEmpty() && (c == line.back() || wasHome)) {
                        line.back() = c;
                        continue;
                    }
                    line += c;
                    wasHome = std::exchange(home, false);
                    newLine = false;
                }
            }
            if (line.size() > longestLine())
                return {};
            if (end < 0)
                continue;
            ++transfer_.read_;
            if (!line.isEmpty() && !sequence)
                return line;
        }
        return {};
    }

    [[nodiscard]] qsizetype longestLine() const { return 2 * std::max<qint64>(longestChunk_, longestText); }

    // What a line of this type says. `first`: other output may come before it.
    std::optional<QByteArray> receiveLine(QByteArrayView type, bool first = false)
    {
        const QByteArray start = '#' + type.toByteArray() + ':';
        const bool mixed = first || tmux_ || throughConsole_;
        for (;;) {
            auto line = throughConsole_ ? readConsoleLine() : readLine(mixed);
            if (!line)
                return {};
            if (mixed) {
                qsizetype at = line->lastIndexOf(start);
                if (at < 0)
                    at = line->lastIndexOf('#');
                if (at < 0)
                    continue;
                *line = withoutTmuxStatus(line->sliced(at));
            }
            if (line->startsWith(start))
                return line->sliced(start.size());
            const QByteArray other = line->first(std::max<qsizetype>(0, line->indexOf(':')));
            if (other == "#fail" || other == "#FAIL" || other == "#EXIT") {
                endedThere_ = true;
                const QByteArray why = uncompressed(line->sliced(other.size() + 1), longestText).value_or(QByteArray());
                canceledThere_ = why.startsWith("Stopped") || why.startsWith("Interrupted");
                if (!canceledThere_)
                    transfer_.tell(QString::fromUtf8(why), true);
            }
            return {};
        }
    }

    std::optional<qint64> receiveNumber(QByteArrayView type)
    {
        bool ok = false;
        const qint64 number = receiveLine(type).value_or(QByteArray()).toLongLong(&ok);
        return ok && number >= 0 ? std::optional(number) : std::nullopt;
    }
    bool isAnswered(qint64 number) { return receiveNumber("SUCC") == number; }

    std::optional<QByteArray> receiveText(QByteArrayView type, bool first = false)
    {
        const auto line = receiveLine(type, first);
        return line ? uncompressed(*line, longestText) : std::nullopt;
    }

    bool receiveSettings()
    {
        const auto text = receiveText("CFG", true);
        const QJsonObject settings = QJsonDocument::fromJson(text.value_or(QByteArray())).object();
        if (settings.isEmpty())
            return false;
        binary_ = settings[u"binary"].toBool();
        directory_ = settings[u"directory"].toBool();
        overwrite_ = settings[u"overwrite"].toBool();
        tmux_ = settings[u"tmux_output_junk"].toBool();
        longestChunk_ = std::clamp<qint64>(settings[u"bufsize"].toInteger(longestChunk_), firstChunk, 1024 * 1024 * 1024);
        if (const int seconds = settings[u"timeout"].toInt(int(timeout_)))
            timeout_ = unsigned(std::clamp(seconds, 1, 3600));
        else
            timeout_ = 3600; // It waits for ever.
        if (settings[u"newline"].toString() == "!\n"_L1)
            newline_ = "!\n";
        for (const auto pair : settings[u"escape_chars"].toArray()) {
            const QByteArray byte = pair[0].toString().toLatin1();
            const QByteArray code = pair[1].toString().toLatin1();
            if (byte.size() != 1 || code.size() != 2 || code[0] != escapeByte)
                return false;
            escaped_[uchar(byte[0])] = code[1];
            unescaped_[uchar(code[1])] = byte[0];
        }
        return true;
    }

    std::optional<Entry> receiveName()
    {
        const auto text = receiveText("NAME");
        if (!text)
            return {};
        Entry entry;
        if (directory_) {
            const QJsonObject object = QJsonDocument::fromJson(*text).object();
            entry.id = object[u"path_id"].toInt();
            entry.directory = object[u"is_dir"].toBool();
            for (const auto name : object[u"path_name"].toArray())
                entry.names.append(name.toString().toUtf8());
        } else {
            entry.names = {*text};
        }
        const auto leadsElsewhere = [](const QByteArray& name) {
            return name.isEmpty() || name == "." || name == ".." || name.contains('/') || name.contains('\0');
        };
        if (entry.names.isEmpty() || std::ranges::any_of(entry.names, leadsElsewhere)) {
            fail(entry.names.join('/'), QCoreApplication::translate("Muxora", "The name is not valid."));
            return {};
        }
        return entry;
    }

    // Where it goes, with the folders on the way there. What is there already
    // stays as it is.
    std::optional<FilePath> place(const Entry& entry)
    {
        FileError error;
        if (!entry.directory && entry.names.size() == 1) {
            const FilePath wanted = folder_.child(files_.nameFor(entry.names.constFirst()));
            const auto path = files_.stat(wanted, false, &error) ? freeName(files_, wanted, &error) : wanted;
            if (!path)
                fail(entry.names.constFirst(), error.text);
            return path;
        }
        const auto failed = [&] {
            fail(entry.names.join('/'), error.text);
            return std::nullopt;
        };
        const qsizetype folders = entry.names.size() - (entry.directory ? 0 : 1);
        FilePath parent = folder_;
        QByteArray remote;
        for (qsizetype i = 0; i < folders; ++i) {
            if (i > 0)
                remote += '/';
            remote += entry.names[i];
            const std::pair key{entry.id, remote};
            if (const auto existing = directories_.constFind(key); existing != directories_.cend()) {
                parent = *existing;
                continue;
            }
            const FilePath wanted = parent.child(files_.nameFor(entry.names[i]));
            std::optional<FilePath> path = wanted;
            while (!files_.makeDirectory(*path, &error)) {
                if (error.kind != FileError::Kind::Exists || !(path = freeName(files_, wanted, &error)))
                    return failed();
            }
            directories_.insert(key, *path);
            parent = *path;
        }
        return entry.directory ? parent : parent.child(files_.nameFor(entry.names.constLast()));
    }

    bool receiveFile(const FilePath& path, const QByteArray& name)
    {
        QByteArray digest;
        return transfer_.saveReceivedFile(path, name, [&](std::FILE* file) -> ReceivedFile {
            const auto size = receiveNumber("SIZE");
            if (!size || !sendNumber("SUCC", *size))
                return {};
            transfer_.beginProgress(name, *size, false);
            Content content{.file = file, .left = *size};
            while (content.left > 0) {
                const qint64 before = content.left;
                if (!(binary_ ? receiveBytes(content) : receiveCompressed(content)) || !sendNumber("SUCC", before - content.left))
                    return {};
                transfer_.reportProgress(*size - content.left);
            }
            digest = content.hash.result();
            const auto expected = receiveText("MD5");
            if (expected && *expected != digest)
                fail(name, QCoreApplication::translate("Muxora", "It has not arrived as it is there."));
            return {.complete = expected == digest, .size = *size};
        }) && sendText("SUCC", digest);
    }

    bool receiveCompressed(Content& content)
    {
        const auto line = receiveLine("DATA");
        const auto bytes = line ? uncompressed(*line, content.left) : std::nullopt;
        return bytes && content.add(*bytes);
    }

    bool receiveBytes(Content& content)
    {
        auto left = receiveNumber("DATA");
        bool escaped = false;
        while (left && *left > 0) {
            if (!more())
                return false;
            const auto input = take(std::min<qint64>(*left, transfer_.input_.size() - transfer_.read_));
            *left -= input.size();
            QByteArray bytes;
            bytes.reserve(input.size());
            for (const char c : input) {
                if (std::exchange(escaped, false)) {
                    const auto original = unescaped_[uchar(c)];
                    if (!original)
                        return false;
                    bytes += *original;
                } else if (c == escapeByte && escaped_[uchar(escapeByte)]) {
                    escaped = true;
                } else {
                    bytes += c;
                }
            }
            if (!content.add(bytes))
                return false;
        }
        return left && !escaped;
    }

    // With all that is in a folder. `within`: the folders it is in, for a link
    // that leads back to one of them.
    bool collect(Entry entry, QSet<FilePath>& within, QList<Entry>& entries)
    {
        if (transfer_.canceled() || transfer_.gone())
            return false;
        FileError error;
        const auto failed = [&] { return fail(entry.names.join('/'), error.text); };
        const auto info = files_.stat(entry.path, true, &error);
        if (!info)
            return failed();
        entry.permissions = info->permissions;
        entry.directory = info->kind == FileInfo::Kind::Directory;
        entries.append(entry);
        if (!entry.directory)
            return info->kind == FileInfo::Kind::File || fail(entry.names.join('/'), QCoreApplication::translate("Muxora", "It is not a file."));
        const auto real = files_.resolve(entry.path, &error);
        if (!real)
            return failed();
        if (within.contains(*real))
            return fail(entry.names.join('/'), QCoreApplication::translate("Muxora", "The link leads to a folder that it is in."));
        QList<QByteArray> names;
        const auto take = [&](const QList<FileInfo>& some) {
            for (const FileInfo& file : some)
                names.append(file.name);
            return true;
        };
        if (!files_.list(entry.path, take, &error))
            return failed();
        within.insert(*real);
        for (const QByteArray& name : std::as_const(names)) {
            if (!collect({.id = entry.id, .names = entry.names + QList{name}, .path = entry.path.child(name)}, within, entries))
                return false;
        }
        within.remove(*real);
        return true;
    }

    bool sendName(const Entry& entry)
    {
        if (!directory_)
            return sendText("NAME", entry.names.constLast());
        QJsonArray names;
        for (const QByteArray& name : entry.names)
            names.append(QString::fromUtf8(name));
        QJsonObject object{{u"path_id"_s, entry.id}, {u"path_name"_s, names}, {u"is_dir"_s, entry.directory}};
        if (entry.permissions)
            object.insert(u"perm"_s, qint64(*entry.permissions & 0777));
        return sendJson("NAME", object);
    }

    bool sendEntry(const Entry& entry)
    {
        const auto root = sendName(entry) ? receiveText("SUCC") : std::nullopt;
        if (!root)
            return false;
        keepName(*root);
        if (entry.directory)
            return true;

        const QByteArray name = entry.names.join('/');
        FileError error;
        const auto file = files_.read(entry.path, 0, &error);
        const auto info = file ? file->info(&error) : std::nullopt;
        if (!info)
            return fail(name, error.text);
        const auto size = qint64(info->size);
        transfer_.beginProgress(name, size, true);
        if (!sendNumber("SIZE", size) || !isAnswered(size))
            return false;

        QCryptographicHash hash(QCryptographicHash::Md5);
        QByteArray buffer;
        qint64 chunk = firstChunk;
        for (qint64 sent = 0; sent < size;) {
            buffer.resizeForOverwrite(std::min(chunk, size - sent));
            const qint64 count = file->read({buffer.data(), size_t(buffer.size())}, &error);
            if (count <= 0)
                return fail(name, count < 0 ? error.text : QCoreApplication::translate("Muxora", "It has become shorter."));
            const QByteArrayView bytes(buffer.constData(), count);
            hash.addData(bytes);
            QElapsedTimer time;
            time.start();
            if (!sendChunk(bytes) || !isAnswered(count))
                return false;
            sent += count;
            transfer_.reportProgress(sent);
            // As long as it can be canceled and seen to go on.
            if (time.elapsed() < 500)
                chunk = std::min(chunk * 2, longestChunk_);
            else if (time.elapsed() >= 2000)
                chunk = firstChunk;
        }
        const QByteArray digest = hash.result();
        if (!sendText("MD5", digest) || receiveText("SUCC") != digest)
            return false;
        transfer_.tell(QCoreApplication::translate("Muxora", "Sent %1 (%2)").arg(QString::fromUtf8(name), sizeText(size)), true);
        return true;
    }

    bool sendChunk(QByteArrayView bytes)
    {
        if (!binary_)
            return sendText("DATA", bytes);
        QByteArray escaped;
        escaped.reserve(bytes.size());
        for (const char c : bytes) {
            const auto code = escaped_[uchar(c)];
            if (code)
                escaped += escapeByte;
            escaped += code.value_or(c);
        }
        return transfer_.put("#DATA:" + QByteArray::number(escaped.size()) + '\n') && transfer_.put(escaped);
    }

    FileTransfer& transfer_;
    const bool throughConsole_;
    LocalFiles files_;
    FilePath folder_; // For what is received.
    QHash<std::pair<int, QByteArray>, FilePath> directories_; // Made in it, by remote folder (id and path).
    QStringList names_; // Of what was transferred, as it is called where it is now.
    QString failure_;
    bool answered_ = false;
    bool endedThere_ = false;
    bool canceledThere_ = false;
    // What the program says.
    QByteArray newline_;
    bool binary_ = false;
    bool directory_ = false;
    bool overwrite_ = false;
    bool tmux_ = false;
    unsigned timeout_ = 20;
    qint64 longestChunk_ = 10 * 1024 * 1024;
    std::array<std::optional<char>, 256> escaped_;
    std::array<std::optional<char>, 256> unescaped_;
};

void FileTransfer::startTrzsz(const std::function<bool(TrzszEngine&)>& work)
{
    const auto engine = std::make_shared<TrzszEngine>(*this, *trzsz_);
    start([engine, work](bool* canceledThere) {
        const bool ok = work(*engine);
        *canceledThere = engine->canceledThere();
        return ok;
    }, [engine] { engine->stop(); });
}

void FileTransfer::receiveTrzsz(const QString& folder)
{
    startTrzsz([folder](TrzszEngine& engine) { return engine.receive(folder); });
}

void FileTransfer::sendTrzsz(const QStringList& files)
{
    startTrzsz([files](TrzszEngine& engine) { return engine.send(files); });
}

} // namespace muxora
