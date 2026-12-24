#include "profile_catalog.hpp"

#include "common/json_file.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

const auto windowsTerminalPrefix = u"windows-terminal:"_s;

QString expanded(const QString& text)
{
    static const QRegularExpression variable(u"%([^%]+)%"_s);
    QString result;
    qsizetype at = 0;
    for (const auto& match : variable.globalMatch(text)) {
        const QString name = match.captured(1);
        result += QStringView(text).sliced(at, match.capturedStart() - at);
        result += qEnvironmentVariableIsSet(name.toLocal8Bit()) ? qEnvironmentVariable(name.toLocal8Bit()) : match.captured();
        at = match.capturedEnd();
    }
    return result + QStringView(text).sliced(at);
}

// Windows Terminal and Muxora mean the same by these.
void readCommon(const QJsonObject& from, TerminalProfile& profile)
{
    if (const auto directory = from.value("startingDirectory"_L1); directory.isString()) {
        profile.directory = expanded(directory.toString());
        if (profile.directory == u"~" || profile.directory.startsWith(u"~/"_s) || profile.directory.startsWith(u"~\\"_s))
            profile.directory.replace(0, 1, QDir::homePath());
    }
    const auto environment = from.value("environment"_L1).toObject();
    for (auto it = environment.begin(); it != environment.end(); ++it)
        profile.environment.insert(it.key(), it.value().isNull() ? QString() : expanded(it.value().toString(u""_s)));
}

QList<TerminalProfile> fromWindowsTerminal(const QJsonValue& settings)
{
    const auto section = settings["profiles"_L1];
    const auto defaults = section["defaults"_L1].toObject();
    QList<TerminalProfile> profiles;
    for (const auto& value : section.isArray() ? section.toArray() : section["list"_L1].toArray()) {
        const auto entry = value.toObject();
        const QString id = entry.value("guid"_L1).toString();
        const QString command = entry.value("commandline"_L1).toString();
        // Without a command it is one that Windows Terminal finds by itself,
        // such as WSL. Those that run as administrator cannot be shown here.
        if (id.isEmpty() || command.isEmpty() || entry.value("hidden"_L1).toBool()
            || entry.value("elevate"_L1).toBool(defaults.value("elevate"_L1).toBool()))
            continue;
        TerminalProfile profile{windowsTerminalPrefix + id, entry.value("name"_L1).toString(), expanded(command)};
        profile.source = TerminalProfile::Source::WindowsTerminal;
        readCommon(defaults, profile);
        readCommon(entry, profile);
        profiles << profile;
    }
    return profiles;
}

// Whether both do the same, however it is written.
bool sameProgram(const TerminalProfile& left, const TerminalProfile& right)
{
    const auto plain = [](const QString& command) {
        // The program with quotes, or a path that may have spaces, or a word.
        static const QRegularExpression program(uR"re(^\s*(?:"([^"]*)"|(.*?\.exe)(?=\s|$)|(\S*)))re"_s, QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression noLogo(uR"(\s-nologo(?=\s|$))"_s, QRegularExpression::CaseInsensitiveOption);
        const auto match = program.match(command);
        const QString path = match.captured(1) + match.captured(2) + match.captured(3);
        return std::pair(QString(path).replace(u'/', u'\\').toLower(), command.sliced(match.capturedEnd()).remove(noLogo).trimmed());
    };
    return left.directory == right.directory && left.environment == right.environment
        && plain(left.commandLine) == plain(right.commandLine);
}

} // namespace

QStringList ProfileCatalog::windowsTerminalFiles()
{
    const QString local = QDir::fromNativeSeparators(qEnvironmentVariable("LOCALAPPDATA"));
    return {local + u"/Packages/Microsoft.WindowsTerminal_8wekyb3d8bbwe/LocalState/settings.json"_s,
            local + u"/Packages/Microsoft.WindowsTerminalPreview_8wekyb3d8bbwe/LocalState/settings.json"_s,
            local + u"/Microsoft/Windows Terminal/settings.json"_s};
}

ProfileCatalog::ProfileCatalog(Sources sources, QObject* parent)
    : QObject(parent)
    , sources_(std::move(sources))
    , overrides_(sources_.userDirectory + u"/terminal-profile-overrides.json"_s)
{
    connect(&watched_, &WatchedFiles::changed, this, &ProfileCatalog::read);
    read();
}

void ProfileCatalog::useWindowsTerminal(bool use)
{
    if (use == !sources_.windowsTerminalFiles.isEmpty())
        return;
    sources_.windowsTerminalFiles = use ? windowsTerminalFiles() : QStringList();
    read();
}

void ProfileCatalog::setOrder(const QStringList& order)
{
    if (order == sources_.order)
        return;
    sources_.order = order;
    read();
}

const TerminalProfile* ProfileCatalog::preferred() const
{
    const TerminalProfile* chosen = find(sources_.preferred);
    return chosen || profiles_.isEmpty() ? chosen : &profiles_.first();
}

const TerminalProfile* ProfileCatalog::find(const QString& id) const
{
    const auto found = std::ranges::find(all_, id, &TerminalProfile::id);
    return found == all_.end() ? nullptr : &*found;
}

QString ProfileCatalog::ownDirectory() const
{
    return sources_.userDirectory + u"/terminals"_s;
}

QJsonValue ProfileCatalog::readFile(const QString& path)
{
    JsonFile file;
    QString error;
    if (file.read(path, &error))
        return lastValid_[path] = file.value;
    addProblem(path, error);
    return lastValid_.value(path, QJsonValue::Undefined);
}

void ProfileCatalog::addProblem(const QString& path, const QString& error)
{
    problem_ += (problem_.isEmpty() ? QString() : u"\n"_s) + QDir::toNativeSeparators(path) + u": "_s + error;
}

void ProfileCatalog::read()
{
    const QString problemBefore = std::exchange(problem_, {});
    const auto profilesBefore = std::exchange(profiles_, {});
    const int orderedBefore = ordered_;
    all_ = sources_.detected;
    QStringList watched = sources_.windowsTerminalFiles;
    for (const QString& path : std::as_const(sources_.windowsTerminalFiles)) {
        // The preview usually has the same ones.
        for (const TerminalProfile& profile : fromWindowsTerminal(readFile(path))) {
            if (!find(profile.id))
                all_ << profile;
        }
    }
    if (!sources_.userDirectory.isEmpty()) {
        if (QString error; !overrides_.read(&error))
            addProblem(overrides_.path(), error);
        // Watches the directories too, for files that are yet to come.
        watched << overrides_.path() << ownDirectory() + u"/new.json"_s;
        const QDir directory(ownDirectory());
        for (const QString& name : directory.entryList({u"*.json"_s}, QDir::Files, QDir::Name)) {
            const QString path = directory.filePath(name);
            watched << path;
            const auto entry = readFile(path).toObject();
            const QString command = entry.value("commandLine"_L1).toString();
            if (command.isEmpty())
                continue;
            const QString id = QFileInfo(name).completeBaseName();
            TerminalProfile profile{u"own:"_s + id, entry.value("name"_L1).toString(id), expanded(command)};
            profile.source = TerminalProfile::Source::Own;
            readCommon(entry, profile);
            profile.settings = entry["settings"_L1].toObject();
            all_ << profile;
        }
    }
    for (TerminalProfile& profile : all_) {
        const QJsonObject change = overrides_.of(profile.id);
        profile.name = change["name"_L1].toString(profile.name);
        const QJsonObject settings = change["settings"_L1].toObject();
        for (auto it = settings.begin(); it != settings.end(); ++it)
            profile.settings.insert(it.key(), *it);
        if (change["hidden"_L1].toBool())
            continue;
        // The later source knows better, but in the place of the earlier one.
        const auto same = std::ranges::find_if(
            profiles_, [&](const TerminalProfile& other) { return sameProgram(other, profile); });
        if (same == profiles_.end()) {
            profiles_ << profile;
        } else {
            const auto source = same->source;
            *same = profile;
            same->source = source;
        }
    }
    const auto place = [this](const TerminalProfile& profile) {
        const auto index = sources_.order.indexOf(profile.id);
        return index < 0 ? std::pair(sources_.order.size(), int(profile.source)) : std::pair(index, 0);
    };
    std::ranges::stable_sort(profiles_, {}, place);
    ordered_ = int(std::ranges::count_if(profiles_, [this](const TerminalProfile& profile) { return sources_.order.contains(profile.id); }));
    forgetOverrides();
    watched_.watch(watched);
    if (profiles_ != profilesBefore || ordered_ != orderedBefore || problem_ != problemBefore)
        emit changed();
}

// Those of profiles that are gone, so that they do not come back with a new
// profile of the same id. Never on a guess: not while a file cannot be read,
// and not for a source that is turned off.
void ProfileCatalog::forgetOverrides()
{
    if (!problem_.isEmpty())
        return;
    QString error;
    const auto gone = [this](const QString& id) {
        return !find(id) && !(sources_.windowsTerminalFiles.isEmpty() && id.startsWith(windowsTerminalPrefix));
    };
    if (!overrides_.forget(gone, &error))
        addProblem(overrides_.path(), error);
}

bool ProfileCatalog::add(const TerminalProfile& profile, QString* error)
{
    static const QRegularExpression unusable(uR"([^\w-]+)"_s, QRegularExpression::UseUnicodePropertiesOption);
    const QString id = profile.name.toLower().replace(unusable, u"-"_s);
    QString path = ownDirectory() + u'/' + id + u".json"_s;
    for (int number = 2; QFileInfo::exists(path); ++number)
        path = ownDirectory() + u'/' + id + u'-' + QString::number(number) + u".json"_s;
    QJsonObject entry{{u"name"_s, profile.name}, {u"commandLine"_s, profile.commandLine}};
    if (!profile.directory.isEmpty())
        entry.insert(u"startingDirectory"_s, profile.directory);
    QJsonObject environment;
    for (const auto& [name, value] : profile.environment.asKeyValueRange())
        environment.insert(name, value.isEmpty() ? QJsonValue() : QJsonValue(value));
    if (!environment.isEmpty())
        entry.insert(u"environment"_s, environment);
    if (!profile.settings.isEmpty())
        entry.insert(u"settings"_s, profile.settings);
    if (!JsonFile::write(path, QJsonDocument(entry).toJson(), error))
        return false;
    read();
    return true;
}

} // namespace muxora
