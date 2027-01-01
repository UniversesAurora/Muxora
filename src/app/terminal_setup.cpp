#include "terminal_setup.hpp"

#include "common/background_jobs.hpp"
#include "file_chooser.hpp"
#include "file_icon_provider.hpp"
#include "files/local_files.hpp"
#include "icon_picker.hpp"
#include "platform/windows/conpty_transport.hpp"
#include "platform/windows/system_probe.hpp"
#include "terminal/color_scheme.hpp"
#include "terminal/connection_icons.hpp"
#include "terminal/output_rules.hpp"
#include "terminal/profiles/shell_paths.hpp"
#include "terminal/shell_integration/shell_integration.hpp"
#include "terminal/terminal_pane.hpp"
#include "terminal_attention.hpp"
#include "terminal_autocomplete.hpp"
#include "terminal_backgrounds.hpp"
#include "terminal_commands.hpp"
#include "terminal_text.hpp"

#include <terminal_view/image.hpp>
#include <terminal_view/terminal_view.hpp>
#include <window_system/interface_appearance.hpp>
#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QMimeData>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QQuickWindow>
#include <QUrl>
#include <qt_windows.h>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;

namespace {

// The usual fonts stand in for what those of the user lack.
QFont adjusted(QFont font, const QString& wanted, double size, const QJsonObject& features)
{
    font.setFamilies(interfaceFontFamilies(wanted) + font.families());
    font.setPointSizeF(size);
    for (auto feature = features.begin(); feature != features.end(); ++feature) {
        if (const auto tag = QFont::Tag::fromString(feature.key()))
            font.setFeature(*tag, quint32(feature.value().toInt()));
    }
    return font;
}

terminal_view::Antialiasing antialiasing(const QString& name)
{
    using enum terminal_view::Antialiasing;
    return name == u"cleartype" ? ClearType : name == u"aliased" ? Aliased : Grayscale;
}

terminal_core::CursorShape cursorShape(const QString& name)
{
    using enum terminal_core::CursorShape;
    return name == u"bar" ? Bar : name == u"underline" ? Underline : Block;
}

QVector<SettingDefinition::Choice> schemeChoices(const QList<ColorScheme>& own)
{
    QVector<SettingDefinition::Choice> choices;
    for (const ColorScheme& scheme : own + ColorScheme::builtIn()) {
        if (std::ranges::none_of(choices, [&](const auto& choice) { return choice.value == scheme.name; }))
            choices.append({scheme.name, scheme.name});
    }
    return choices;
}

const auto contentType = u"terminal.local"_s;
const auto profileKey = u"profile"_s;
const auto targetKey = u"target"_s;
constexpr int maxScrollbackLines = 100000;

qsizetype historyBytesFor(int lines)
{
    if (lines <= 0)
        return 0;
    // Measured at ~1 KiB/line at 120 columns before idle compression; allow
    // 2 KiB/line (at least the 64 MiB default) so wide terminals reach the
    // line cap while keeping memory bounded.
    return std::max<qsizetype>(terminal_core::Options().historyBytes, qsizetype(lines) * 2048);
}

QString profileSymbol(const TerminalProfile& profile)
{
    return connection_icons::resolveSymbol(profile.effectiveIcon(), u"terminal"_s);
}

// Of the file itself, zero when there is none. Qt would follow a shortcut, which
// can lead to any server, and Windows would log in there.
DWORD attributesOf(const QString& path)
{
    const DWORD attributes = GetFileAttributesW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16()));
    return attributes == INVALID_FILE_ATTRIBUTES ? 0 : attributes;
}

LocalProgram programFor(const TerminalProfile& profile, const QString& directory, PaneId pane, bool integrated, const QString& transferKey)
{
    LocalProgram program{profile.commandLine, QDir::homePath()};
    const ShellPaths paths(profile.commandLine, SystemProbe());
    // Looking for the last one in WSL would wait until that has started.
    for (const QString& wanted : {profile.directory, paths.followsWorkingDirectory() ? directory : QString()}) {
        if (attributesOf(wanted) & FILE_ATTRIBUTE_DIRECTORY)
            program.workingDirectory = wanted;
    }
    program.environment.insert(u"TERM_PROGRAM"_s, u"Muxora"_s);
    program.environment.insert(u"COLORTERM"_s, u"truecolor"_s);
    // So that muxora-mcp can tell where an AI program runs.
    program.environment.insert(u"MUXORA_TERMINAL"_s, pane.toString(QUuid::WithoutBraces));
    for (const auto& [name, value] : profile.environment.asKeyValueRange()) {
        if (value.isEmpty())
            program.environment.remove(name);
        else
            program.environment.insert(name, value);
    }
    // The names of variables that WSL takes over.
    QStringList shared = program.environment.value(u"WSLENV"_s).split(u':', Qt::SkipEmptyParts);
    shared << u"TERM_PROGRAM"_s << u"COLORTERM"_s << u"MUXORA_TERMINAL"_s;
    program.environment.insert(u"WSLENV"_s, shared.join(u':'));
    prepareShell(program, directory, integrated, transferKey);
    return program;
}

// cmd reports nothing about its command line. PowerShell shows predictions of
// its own right behind the cursor, where they look like typed text.
bool withoutCompletion(const QString& commandLine)
{
    const QStringList parts = QProcess::splitCommand(commandLine);
    const QString base = QDir::fromNativeSeparators(parts.value(0)).section(u'/', -1).toLower();
    const QString name = base.endsWith(u".exe") ? base.chopped(4) : base;
    return name == u"cmd" || name == u"powershell" || name == u"pwsh";
}

QProcessEnvironment environmentFor(const TerminalProfile& profile, const QStringList& extra)
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    for (const auto& [name, value] : profile.environment.asKeyValueRange()) {
        if (value.isEmpty())
            env.remove(name);
        else
            env.insert(name, value);
    }
    for (const QString& variable : extra) {
        const QString key = variable.section(u'=', 0, 0);
        const QString value = variable.section(u'=', 1);
        if (!key.isEmpty())
            env.insert(key, value);
    }
    return env;
}

void showInExplorer(const QString& file)
{
    QProcess explorer;
    explorer.setProgram(u"explorer.exe"_s);
    // It reads its command line in its own way: quotes around the path only.
    explorer.setNativeArguments(u"/select,\"%1\""_s.arg(QDir::toNativeSeparators(file)));
    explorer.startDetached();
}

} // namespace

void TerminalSetup::declareSettings(SettingsRegistry& settings)
{
    using Kind = SettingDefinition::Kind;
    const auto category = u"terminal"_s;
    const auto text = u"terminal/text"_s, colors = u"terminal/colors"_s, mouse = u"terminal/mouse"_s, notices = u"terminal/notices"_s,
               programs = u"terminal/programs"_s, logs = u"terminal/logs"_s;
    settings.addCategory({.id = category, .title = QCoreApplication::translate("Muxora", "Terminal"), .symbol = u"terminal"_s, .color = QColor(0x1c1c1e)});
    settings.addCategory({.id = text, .title = QCoreApplication::translate("Muxora", "Text")});
    settings.addCategory({.id = colors, .title = QCoreApplication::translate("Muxora", "Colors and cursor")});
    settings.addCategory({.id = mouse, .title = QCoreApplication::translate("Muxora", "Mouse and clipboard")});
    settings.addCategory({.id = notices, .title = QCoreApplication::translate("Muxora", "Notifications")});
    settings.addCategory({.id = programs, .title = QCoreApplication::translate("Muxora", "Shells and servers")});
    terminal_text::declareSettings(settings);
    settings.addCategory({.id = logs, .title = QCoreApplication::translate("Muxora", "Logs")});
    settings.addCategory({.id = u"terminal/restart"_s, .title = QCoreApplication::translate("Muxora", "After a restart")});
    settings.add({.category = category,
                  .id = u"terminal.defaultProfile"_s,
                  .title = QCoreApplication::translate("Muxora", "Default terminal"),
                  .description = QCoreApplication::translate("Muxora", "What a new terminal opens when nothing else is chosen."),
                  .kind = Kind::Choice,
                  .defaultValue = QString(),
                  .choices = {{QString(), QString()}},
                  .otherText = true});
    settings.add({.category = category,
                  .id = u"terminal.windowsTerminalProfiles.enabled"_s,
                  .title = QCoreApplication::translate("Muxora", "Offer the profiles of Windows Terminal"),
                  .description = QCoreApplication::translate("Muxora", "They are read from its settings, which are never changed."),
                  .defaultValue = false});
    settings.add({.category = programs,
                  .id = u"terminal.shellIntegration.enabled"_s,
                  .title = QCoreApplication::translate("Muxora", "Know the folder of the shell"),
                  .description = QCoreApplication::translate("Muxora", "Has shells tell which folder they are in, also on servers, so that a terminal split off starts there. For terminals opened from now on."),
                  .defaultValue = true,
                  .perContent = true});
    settings.add({.category = category,
                  .id = u"terminal.profileOrder"_s,
                  .title = QCoreApplication::translate("Muxora", "Order of the terminals"),
                  .description = QCoreApplication::translate("Muxora", "Their IDs, for example [\"cmd\", \"pwsh\"]. Those left out come after them, in the usual order. Menus and Ctrl+Shift+1 to 9 use it."),
                  .kind = Kind::Json,
                  .defaultValue = QJsonArray()});
    settings.add({.category = category,
                  .id = u"terminal.tabTitle"_s,
                  .title = QCoreApplication::translate("Muxora", "Title of terminal tabs"),
                  .description = QCoreApplication::translate("Muxora", "${profile}: the name of the terminal or server, ${title}: what the program in it says, ${host}: the server, ${cwd}: the folder. A tab that you rename keeps its name."),
                  .kind = Kind::Text,
                  .defaultValue = u"${profile}"_s,
                  .perContent = true});
    settings.add({.category = category,
                  .id = u"terminal.scrollbackLines"_s,
                  .title = QCoreApplication::translate("Muxora", "Scrollback lines"),
                  .description = QCoreApplication::translate("Muxora", "How many lines of earlier output each terminal keeps. 0 disables scrollback. Dropped in blocks of a few hundred lines."),
                  .kind = Kind::Integer,
                  .defaultValue = int(terminal_core::Options().historyLines),
                  .minimum = 0,
                  .maximum = maxScrollbackLines,
                  .perContent = true});
    settings.add({.category = mouse,
                  .id = u"terminal.copyOnSelect"_s,
                  .title = QCoreApplication::translate("Muxora", "Selecting copies"),
                  .description = QCoreApplication::translate("Muxora", "Text goes to the clipboard as soon as it is selected."),
                  .defaultValue = true});
    settings.add({.category = mouse,
                  .id = u"terminal.rightClickBehavior"_s,
                  .title = QCoreApplication::translate("Muxora", "Right mouse button"),
                  .kind = Kind::Choice,
                  .defaultValue = u"paste"_s,
                  .choices = {{QCoreApplication::translate("Muxora", "Pastes"), u"paste"_s},
                              {QCoreApplication::translate("Muxora", "Opens a menu"), u"menu"_s}}});
    settings.add({.category = mouse,
                  .id = u"terminal.confirmMultilinePaste"_s,
                  .title = QCoreApplication::translate("Muxora", "Ask before pasting several lines"),
                  .description = QCoreApplication::translate("Muxora", "Only where the program would run them at once."),
                  .defaultValue = true,
                  .perContent = true});
    settings.add({.category = category,
                  .id = u"terminal.closeOnExit"_s,
                  .title = QCoreApplication::translate("Muxora", "Close when the program ends"),
                  .kind = Kind::Choice,
                  .defaultValue = u"graceful"_s,
                  .choices = {{QCoreApplication::translate("Muxora", "Unless it failed"), u"graceful"_s},
                              {QCoreApplication::translate("Muxora", "Always"), u"always"_s},
                              {QCoreApplication::translate("Muxora", "Never"), u"never"_s}},
                  .perContent = true});
    settings.add({.category = category,
                  .id = u"terminal.confirmOnKill"_s,
                  .title = QCoreApplication::translate("Muxora", "Ask before closing running programs"),
                  .defaultValue = true});
    settings.add({.category = notices,
                  .id = u"terminal.longCommandSeconds"_s,
                  .title = QCoreApplication::translate("Muxora", "Tell when a long command ends"),
                  .description = QCoreApplication::translate("Muxora", "Commands that ran at least this long call you if you are elsewhere. 0: never. The shell has to tell when commands start and end, as for the folder of the shell."),
                  .kind = Kind::Integer,
                  .defaultValue = 0,
                  .minimum = 0,
                  .maximum = 86400,
                  .suffix = u" s"_s,
                  .perContent = true});
    settings.add({.category = notices,
                  .id = TerminalAttention::systemNotifications,
                  .title = QCoreApplication::translate("Muxora", "Show system notifications when terminals need you"),
                  .description = QCoreApplication::translate("Muxora", "Only when Muxora is in the background. The terminal bell has its own setting."),
                  .defaultValue = true});
    settings.add({.category = notices,
                  .id = u"terminal.bell"_s,
                  .title = QCoreApplication::translate("Muxora", "Bell of the terminal"),
                  .description = QCoreApplication::translate("Muxora", "In any case the terminal counts as one that needs you until you have been there."),
                  .kind = Kind::Choice,
                  .defaultValue = u"none"_s,
                  .choices = {{QCoreApplication::translate("Muxora", "Nothing"), u"none"_s},
                              {QCoreApplication::translate("Muxora", "Sound"), u"sound"_s},
                              {QCoreApplication::translate("Muxora", "Flash the taskbar"), u"taskbar"_s},
                              {QCoreApplication::translate("Muxora", "Both"), u"both"_s}},
                  .perContent = true});
    settings.add({.category = notices,
                  .id = u"terminal.allowProgramStatus"_s,
                  .title = QCoreApplication::translate("Muxora", "Programs may call you"),
                  .description = QCoreApplication::translate("Muxora", "Lets programs, also on servers, say that they wait, are done or have failed, and send notices."),
                  .defaultValue = true,
                  .perContent = true});
    const auto itself = [](const QString& name) { return SettingDefinition::Choice{name, name}; };
    settings.add({.category = programs,
                  .id = u"terminal.type"_s,
                  .title = QCoreApplication::translate("Muxora", "Terminal type on servers (TERM)"),
                  .description = QCoreApplication::translate("Muxora", "For old systems that do not know the usual one. For connections made from now on."),
                  .kind = Kind::Choice,
                  .defaultValue = QString(),
                  .choices = {{QCoreApplication::translate("Muxora", "As the SSH configuration says, else xterm-256color"), QString()},
                              itself(u"xterm-256color"_s), itself(u"xterm"_s), itself(u"vt100"_s), itself(u"vt220"_s), itself(u"linux"_s),
                              itself(u"screen-256color"_s), itself(u"tmux-256color"_s)},
                  .otherText = true,
                  .perContent = true});
    settings.add({.category = programs,
                  .id = u"terminal.loginScript"_s,
                  .title = QCoreApplication::translate("Muxora", "Login script"),
                  .description = QCoreApplication::translate("Muxora", "Answers what a server asks after the login, one after the other: [{\"expect\": \"Choose a host\", \"send\": \"2\\n\"}]. What to expect is a regular expression, \\n is Enter, and a step with \"optional\": true may be left out. Anyone who can read the settings can read passwords in it."),
                  .kind = Kind::Json,
                  .defaultValue = QJsonArray(),
                  .jsonError = LoginScript::problem,
                  .perContent = true});
    settings.add({.category = programs,
                  .id = u"terminal.triggers"_s,
                  .title = QCoreApplication::translate("Muxora", "Triggers"),
                  .description = QCoreApplication::translate("Muxora", "What to do when a line of output matches a regular expression: [{\"match\": \"error: (.*)\", \"foreground\": \"red\", \"notify\": \"$1\"}]. \"foreground\" and \"background\" color what matched, \"send\" types text and \"command\" runs a command by its ID; $0 to $9 are what matched."),
                  .kind = Kind::Json,
                  .defaultValue = QJsonArray(),
                  .jsonError = Trigger::problem,
                  .perContent = true});
    settings.add({.category = logs,
                  .id = u"terminal.log.enabled"_s,
                  .title = QCoreApplication::translate("Muxora", "Keep a log of each terminal"),
                  .description = QCoreApplication::translate("Muxora", "Writes what terminals show to files, for those opened from now on. A command does it for a single one."),
                  .defaultValue = false,
                  .perContent = true});
    settings.add({.category = logs,
                  .id = u"terminal.log.path"_s,
                  .title = QCoreApplication::translate("Muxora", "Log file"),
                  .description = QCoreApplication::translate("Muxora", "In your documents unless the path is complete. ${profile}: the name of the terminal or server, ${host}: the server, ${date} and ${time}: when the log starts. A file that exists is never written over."),
                  .kind = Kind::Text,
                  .defaultValue = u"Muxora/${profile} ${date} ${time}.log"_s,
                  .perContent = true});
    settings.add({.category = programs,
                  .id = u"terminal.receiveFolder"_s,
                  .title = QCoreApplication::translate("Muxora", "Folder for received files"),
                  .description = QCoreApplication::translate("Muxora", "For sz and YMODEM. The complete path. Muxora asks when it is empty or there is no such folder. A file that exists is never written over."),
                  .kind = Kind::Text,
                  .defaultValue = QString(),
                  .perContent = true});
    settings.add({.category = logs,
                  .id = u"terminal.log.format"_s,
                  .title = QCoreApplication::translate("Muxora", "Content of logs"),
                  .kind = Kind::Choice,
                  .defaultValue = u"text"_s,
                  .choices = {{QCoreApplication::translate("Muxora", "The lines that are shown"), u"text"_s},
                              {QCoreApplication::translate("Muxora", "Everything the program writes, with control codes"), u"raw"_s}},
                  .perContent = true});
    settings.add({.category = logs,
                  .id = u"terminal.log.timestamps"_s,
                  .title = QCoreApplication::translate("Muxora", "Time before each line of a log"),
                  .description = QCoreApplication::translate("Muxora", "Only for the lines that are shown."),
                  .defaultValue = false,
                  .perContent = true});
    settings.add({.category = colors,
                  .id = u"terminal.colorScheme"_s,
                  .title = QCoreApplication::translate("Muxora", "Colors of the terminal"),
                  .kind = Kind::Choice,
                  .defaultValue = ColorScheme::builtIn().first().name,
                  .choices = schemeChoices({}),
                  .otherText = true,
                  .perContent = true});
    settings.add({.category = colors,
                  .id = u"terminal.colorSchemes"_s,
                  .title = QCoreApplication::translate("Muxora", "Color schemes of your own"),
                  .description = QCoreApplication::translate("Muxora", "Written as in Windows Terminal, so that published schemes can be pasted: [{\"name\": \"Night\", \"background\": \"#101010\", \"foreground\": \"#d0d0d0\", \"red\": \"#ff6060\"}]."),
                  .kind = Kind::Json,
                  .defaultValue = QJsonArray(),
                  .jsonError = ColorScheme::problem});
    settings.add({.category = colors,
                  .id = u"terminal.cursorStyle"_s,
                  .title = QCoreApplication::translate("Muxora", "Cursor of the terminal"),
                  .description = QCoreApplication::translate("Muxora", "Until the program chooses one itself, as many shells do."),
                  .kind = Kind::Choice,
                  .defaultValue = u"block"_s,
                  .choices = {{QCoreApplication::translate("Muxora", "Block"), u"block"_s},
                              {QCoreApplication::translate("Muxora", "Bar"), u"bar"_s},
                              {QCoreApplication::translate("Muxora", "Underline"), u"underline"_s}},
                  .perContent = true});
    settings.add({.category = colors,
                  .id = u"terminal.cursorBlinking"_s,
                  .title = QCoreApplication::translate("Muxora", "Let the cursor of the terminal blink"),
                  .defaultValue = false,
                  .perContent = true});
    TerminalBackgrounds::declareSettings(settings, colors);
    settings.add({.category = text,
                  .id = u"terminal.fontFamily"_s,
                  .title = QCoreApplication::translate("Muxora", "Terminal font"),
                  .description = QCoreApplication::translate("Muxora", "Font names, separated by commas. Missing characters come from the next one. Leave empty for the usual font."),
                  .kind = Kind::Text,
                  .defaultValue = QString(),
                  .perContent = true});
    settings.add({.category = text,
                  .id = u"terminal.fontSize"_s,
                  .title = QCoreApplication::translate("Muxora", "Terminal font size"),
                  .kind = Kind::Real,
                  .defaultValue = TerminalPane::usualFontSize,
                  .minimum = 1,
                  .maximum = 128, // As Windows Terminal.
                  .decimals = 1,
                  .suffix = u" pt"_s,
                  .perContent = true});
    settings.add({.category = text,
                  .id = u"terminal.ligatures"_s,
                  .title = QCoreApplication::translate("Muxora", "Ligatures"),
                  .description = QCoreApplication::translate("Muxora", "Draws characters such as -> and != as one shape when the font has it."),
                  .defaultValue = false,
                  .perContent = true});
    settings.add({.category = text,
                  .id = u"terminal.fontFeatures"_s,
                  .title = QCoreApplication::translate("Muxora", "Font features"),
                  .description = QCoreApplication::translate("Muxora", "OpenType features with their values, for example {\"ss01\": 1, \"calt\": 0}."),
                  .kind = Kind::Json,
                  .defaultValue = QJsonObject(),
                  .perContent = true});
    settings.add({.category = text,
                  .id = u"terminal.antialiasingMode"_s,
                  .title = QCoreApplication::translate("Muxora", "Smoothing of terminal text"),
                  .kind = Kind::Choice,
                  .defaultValue = u"grayscale"_s,
                  .choices = {{QCoreApplication::translate("Muxora", "Grayscale"), u"grayscale"_s},
                              {u"ClearType"_s, u"cleartype"_s},
                              {QCoreApplication::translate("Muxora", "None"), u"aliased"_s}},
                  .perContent = true});
    settings.add({.category = text,
                  .id = u"terminal.builtinGlyphs"_s,
                  .title = QCoreApplication::translate("Muxora", "Draw lines and blocks to fit"),
                  .description = QCoreApplication::translate("Muxora", "Lines, blocks and Powerline symbols fill their cells and join without gaps. Turned off, they come from the font."),
                  .defaultValue = true,
                  .perContent = true});
}

TerminalSetup::TerminalSetup(WindowManager& windows, QuickWorkspace& workspace, QList<TerminalProfile> detected,
                             QString userDirectory, ShowNotification notify, VisualStudioDetector detectVisualStudio)
    : QObject(&workspace)
    , windows_(windows)
    , workspace_(workspace)
    , attention_(new TerminalAttention(windows, workspace, std::move(notify), this))
    , backgrounds_(new TerminalBackgrounds(this))
    , profiles_({std::move(detected),
                 setting("windowsTerminalProfiles.enabled"_L1).toBool() ? ProfileCatalog::windowsTerminalFiles() : QStringList(),
                 std::move(userDirectory), setting("defaultProfile"_L1).toString(),
                 setting("profileOrder"_L1).toVariant().toStringList(),
                 detectVisualStudio ? QStringList{u"vs-"_s} : QStringList()})
{
    windows_.setContentSymbol(contentType, u"terminal"_s);
    windows_.setContentSymbol(contentSettingsType, u"settings"_s);
    FileIconProvider::addTo(QuickWorkspace::engine());
    connect(&windows_.settings(), &SettingsRegistry::changed, this, &TerminalSetup::useSettings);
    terminal_core::setImageDecoder(terminal_view::decodeImage);
    offerColorSchemes();
    registerCommands();
    new TerminalCommands(windows_, workspace_, this);
    offerProfiles();
    const auto report = [this] {
        if (!profiles_.problem().isEmpty())
            windows_.setStatus(windows_.context().window, profiles_.problem());
        for (const TerminalProfile& profile : profiles_.profiles())
            reportSettings(profile.name, profile.settings);
    };
    connect(&profiles_, &ProfileCatalog::changed, this, [this, report] {
        offerProfiles();
        report();
        emit viewSettingsChanged();
        if (autocomplete_)
            autocomplete_->refreshSettings();
    });
    connect(&profiles_, &ProfileCatalog::extraDetectionFinished, this, [this] {
        openPendingDefaults();
        emit extraDetectionFinished();
    });
    if (detectVisualStudio) {
        if (!detectVisualStudio(this, [this](VisualStudioDetection result) {
                if (!result.ok && !result.error.isEmpty()) {
                    windows_.setStatus(windows_.context().window,
                        QCoreApplication::translate("Muxora", "Visual Studio terminals could not be detected: %1").arg(result.error));
                }
                profiles_.setExtraDetected(std::move(result.profiles), result.ok);
            })) {
            profiles_.setExtraDetected({}, true);
        }
    }
    QMetaObject::invokeMethod(this, report, Qt::QueuedConnection); // Once there is a window.
    windows_.setCloseGuard([this](const QVector<TabId>&) { return mayClose(); });
    connect(backgrounds_, &TerminalBackgrounds::failed, this, [this](const QString& file, const QString& error) {
        windows_.setStatus(windows_.context().window, QCoreApplication::translate("Muxora", "The background picture %1 cannot be shown: %2").arg(QDir::toNativeSeparators(file), error));
    });
}

TerminalSetup::~TerminalSetup() = default;

void TerminalSetup::setAutocomplete(TerminalAutocomplete* autocomplete)
{
    if (autocomplete_)
        disconnect(autocomplete_, &TerminalAutocomplete::released, this, nullptr);
    autocomplete_ = autocomplete;
    if (!autocomplete_)
        return;
    connect(autocomplete_, &TerminalAutocomplete::released, this, [this] {
        completionFiles_.reset();
        completionJobs_.reset();
    });
    autocomplete_->registerProvider(contentType, [this](TerminalPane*, PaneId paneId) -> TerminalAutocomplete::PaneBinding {
        const QString id = windows_.paneOptions(paneId).state.value(profileKey).toString();
        const TerminalProfile* profile = profiles_.find(id);
        if (!profile)
            return {};
        if (withoutCompletion(profile->commandLine))
            return {.ownSettings = profile->settings};

        const QString host = u"local:"_s + id;
        if (!setting("autocomplete.enabled"_L1, profile->settings).toBool())
            return {.ownSettings = profile->settings, .host = host};

        const TerminalProfile snapshot = *profile;
        return {
            .ownSettings = snapshot.settings,
            .host = host,
            .makeSession = [this, host, snapshot]() -> CommandCompletion::Session {
                if (!completionFiles_)
                    completionFiles_ = std::make_shared<LocalFiles>();
                // Immutable value copies for background directory and dynamic-command jobs.
                const QStringList extraEnv = environment_ ? environment_() : QStringList();
                const ShellPaths paths(snapshot.commandLine, SystemProbe());
                const QProcessEnvironment env = environmentFor(snapshot, extraEnv);
                const bool unixShell = !paths.wslDistribution().isEmpty() || !paths.gitBashRoot().isEmpty();
                const QString gitBashHome = !paths.gitBashRoot().isEmpty()
                    ? env.value(u"HOME"_s, QDir::homePath())
                    : QString();

                std::function<QString(const QString&)> toLocal;
                if (unixShell) {
                    toLocal = [paths, gitBashHome](const QString& shellPath) -> QString {
                        if (shellPath == u"~" || shellPath.startsWith(u"~/"_s)) {
                            if (gitBashHome.isEmpty())
                                return {};
                            const QString rest = shellPath.size() > 2 ? shellPath.sliced(2) : QString();
                            return rest.isEmpty() ? gitBashHome : QDir(gitBashHome).filePath(rest);
                        }
                        return paths.toWindows(shellPath);
                    };
                }

                if (!completionJobs_)
                    completionJobs_ = std::make_shared<BackgroundJobs>();
                const std::shared_ptr<BackgroundJobs> jobs = completionJobs_;

                return {
                    .host = [host] { return host; },
                    .toLocalPath = std::move(toLocal),
                    .files = completionFiles_,
                    .runCommand = [jobs, paths, env](const QStringList& command,
                                                     const QString& workingDirectory,
                                                     const std::stop_token& stop,
                                                     std::function<void(CommandCompletion::CommandResult)> done) {
                        if (stop.stop_requested()) {
                            done({});
                            return;
                        }
                        const QDeadlineTimer deadline(CommandCompletion::defaultCommandTimeout);
                        jobs->add([paths, env, command, workingDirectory, stop, deadline,
                                   done = std::move(done)](const std::stop_token& poolStop) {
                            if (stop.stop_requested() || poolStop.stop_requested() || deadline.hasExpired()) {
                                done({});
                                return;
                            }
                            QStringList actualCommand = command;
                            QString actualDir = workingDirectory;
                            if (!paths.wslDistribution().isEmpty()) {
                                actualCommand = {u"wsl.exe"_s, u"-d"_s, paths.wslDistribution()};
                                if (!paths.wslUser().isEmpty())
                                    actualCommand << u"-u"_s << paths.wslUser();
                                // Positional parameters keep directory names and command args out of shell parsing.
                                actualCommand << u"--exec"_s << u"sh"_s << u"-c"_s
                                              << uR"(case "$1" in "") ;; "~") cd -- "$HOME" || exit 1 ;; "~/"*) cd -- "$HOME/${1#~/}" || exit 1 ;; *) cd -- "$1" || exit 1 ;; esac; shift; exec "$@")"_s
                                              << u"_"_s << workingDirectory;
                                actualCommand += command;
                                actualDir.clear();
                            } else if (!paths.gitBashRoot().isEmpty() && !workingDirectory.isEmpty()) {
                                actualDir = paths.toWindows(workingDirectory);
                            }

                            std::stop_source combined;
                            const std::stop_callback stopFromCaller(stop, [&] { combined.request_stop(); });
                            const std::stop_callback stopFromPool(poolStop, [&] { combined.request_stop(); });
                            done(CommandCompletion::runLocalCommand(actualCommand, actualDir, combined.get_token(), deadline, env));
                        });
                    },
                };
            },
        };
    });
}

QJsonValue TerminalSetup::setting(QLatin1StringView name, const QJsonObject& own) const
{
    return windows_.settings().value("terminal."_L1 + name, own);
}

QString TerminalSetup::terminalType(const QJsonObject& own) const
{
    return setting("type"_L1, own).toString().trimmed();
}

bool TerminalSetup::integratesShells(const QJsonObject& own, bool withAutocomplete) const
{
    return setting("shellIntegration.enabled"_L1, own).toBool()
        || (withAutocomplete && autocomplete_ && autocomplete_->injectsShellIntegration(own));
}

void TerminalSetup::reportSettings(const QString& name, const QJsonObject& own)
{
    if (const QStringList invalid = windows_.settings().invalid(own); !invalid.isEmpty())
        windows_.setStatus(windows_.context().window, QCoreApplication::translate("Muxora", "Settings of %1 that are not valid: %2").arg(name, invalid.join(u", "_s)));
}

void TerminalSetup::offerColorSchemes()
{
    windows_.settings().setChoices(u"terminal.colorScheme"_s, schemeChoices(ColorScheme::read(setting("colorSchemes"_L1))));
}

void TerminalSetup::useSettings(const QStringList& changed)
{
    if (changed.contains(u"terminal.colorSchemes"_s))
        offerColorSchemes();
    profiles_.setPreferred(setting("defaultProfile"_L1).toString());
    profiles_.setOrder(setting("profileOrder"_L1).toVariant().toStringList());
    profiles_.useWindowsTerminal(setting("windowsTerminalProfiles.enabled"_L1).toBool());
    windows_.commands().setIcon(u"terminal.new"_s, profiles_.preferred() ? profileSymbol(*profiles_.preferred()) : u"terminal"_s);
    if (std::ranges::any_of(changed, [](const QString& id) { return id.startsWith("terminal."_L1); }))
        emit viewSettingsChanged();
}

QString TerminalSetup::settingsTabTitle(const QString& name)
{
    return QCoreApplication::translate("Muxora", "Settings — %1").arg(name);
}

bool TerminalSetup::openContentSettingsTab(WindowManager& windows, WindowId window, GroupId group,
                                           const QString& title, const QString& target)
{
    const LayoutModel& model = windows.model();
    for (const TabId& tab : model.tabs().keys()) {
        for (const PaneId& pane : model.panes(tab)) {
            const TabOptions options = windows.paneOptions(pane);
            if (options.contentType == contentSettingsType && options.state.value(targetKey).toString() == target)
                return windows.goToPane(pane);
        }
    }
    return !windows.addTab(window, {title, contentSettingsType, {{targetKey, target}}}, group).isNull();
}

bool TerminalSetup::openProfileSettings(WindowId window, const QString& id, GroupId group)
{
    const TerminalProfile* profile = profiles_.find(id);
    if (!profile)
        return false;
    return openContentSettingsTab(windows_, window, group, settingsTabTitle(profile->name), localSettingsPrefix + id);
}

void TerminalSetup::duplicateProfile(const QString& id)
{
    if (const TerminalProfile* profile = profiles_.find(id))
        addProfile(*profile);
}

void TerminalSetup::chooseProfileIcon(WindowId window, const QString& id)
{
    if (const TerminalProfile* profile = profiles_.find(id))
        chooseProfileIcon(window, *profile);
}

void TerminalSetup::openProfileFolder(WindowId window, const QString& id)
{
    const TerminalProfile* profile = profiles_.find(id);
    if (!profile)
        return;
    const QString folder = profile->directory.isEmpty() ? QDir::homePath() : profile->directory;
    const DWORD attributes = attributesOf(folder);
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT))
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    else
        windows_.setStatus(window, QCoreApplication::translate("Muxora", "This folder does not exist: %1").arg(QDir::toNativeSeparators(folder)));
}

QQuickItem* TerminalSetup::create(const TabOptions& options, PaneId pane)
{
    if (options.contentType == contentSettingsType) {
        const QString target = options.state.value(targetKey).toString();
        if (!target.startsWith(localSettingsPrefix))
            return nullptr;
        const QString id = target.mid(localSettingsPrefix.size());
        ContentSettingsOptions settings;
        settings.read = [this, id] {
            const TerminalProfile* profile = profiles_.find(id);
            return profile ? profile->settings : QJsonObject{};
        };
        settings.write = [this, id, pane](const QString& key, const QJsonValue& value) {
            QString error;
            if (profiles_.setSetting(id, key, value, &error))
                return true;
            windows_.setStatus(windowOf(pane), error);
            return false;
        };
        settings.includes = [](const SettingDefinition& definition) {
            return definition.category != "ssh"_L1 && !definition.category.startsWith("ssh/"_L1)
                && definition.category != "terminal/remote"_L1 && definition.id != "terminal.type"_L1;
        };
        settings.exists = [this, id] { return profiles_.find(id) != nullptr; };
        const ContentSettingsPage page = workspace_.createContentSettingsPage(pane, std::move(settings));
        connect(&profiles_, &ProfileCatalog::changed, page.item, [this, pane, id, refresh = page.refresh] {
            refresh();
            if (const TerminalProfile* profile = profiles_.find(id))
                windows_.setPaneTitle(pane, settingsTabTitle(profile->name));
        });
        return page.item;
    }
    if (options.contentType != contentType)
        return nullptr;
    const QString id = options.state.value(profileKey).toString();
    // Of the shell that runs. Its profile, or what WSL starts by default, may be
    // another one by the time it names a path.
    const auto paths = std::make_shared<std::optional<ShellPaths>>();
    // Looked up when it starts, so that starting again takes what changed.
    const auto connectTo = [this, id, pane, paths](const terminal_core::Size& size,
                                                      TerminalTransport::Callbacks callbacks,
                                                      QString* error) -> std::unique_ptr<TerminalTransport> {
        const TerminalProfile* profile = profiles_.find(id);
        if (!profile) {
            *error = QCoreApplication::translate("Muxora", "This shell is not installed any more.");
            return nullptr;
        }
        const bool integrated = integratesShells(profile->settings, !withoutCompletion(profile->commandLine));
        LocalProgram program = programFor(*profile, windows_.paneOptions(pane).state.value(directoryKey).toString(), pane, integrated, transferKey_);
        for (const QString& variable : environment_ ? environment_() : QStringList())
            program.environment.insert(variable.section(u'=', 0, 0), variable.section(u'=', 1));
        paths->emplace(profile->commandLine, SystemProbe());
        auto transport = ConptyTransport::start(program, size, std::move(callbacks), error);
        if (!transport)
            *error = QCoreApplication::translate("Muxora", "The terminal could not be started: %1").arg(*error);
        return transport;
    };
    terminal_core::Options terminal;
    terminal.resizeRevealsHistory = false; // The pseudo console redraws its own screen.
    const bool deferStart = !profiles_.find(id) && profiles_.isPending(id);
    TerminalPane* item = createPane(terminal, connectTo, pane, [this, id, title = options.title]() -> Description {
        const TerminalProfile* profile = profiles_.find(id);
        return profile ? Description{.name = profile->name, .settings = profile->settings, .symbol = profileSymbol(*profile)}
                       : Description{.name = title};
    }, deferStart);
    if (deferStart) {
        connect(&profiles_, &ProfileCatalog::extraDetectionFinished, item, [item] {
            item->setStartDeferred(false);
        }, Qt::SingleShotConnection);
    }
    item->setDropFormatter([this, id, paths](const QMimeData& mime) -> TerminalPane::DropResult {
        QStringList local;
        for (const QUrl& url : mime.urls()) {
            if (url.isLocalFile())
                local.append(url.toLocalFile());
        }
        if (local.isEmpty())
            return {};
        const ShellPaths shellPaths = *paths
            ? **paths
            : ShellPaths(profiles_.find(id) ? profiles_.find(id)->commandLine : QString(), SystemProbe());
        return TerminalPane::formatDroppedPaths(local, [&](const QString& path) {
            return shellPaths.formatDroppedPath(path);
        });
    });
    connect(&item->session(), &TerminalSession::directoryReported, this, [this, pane, paths](const QString& location) {
        const QString directory = *paths ? (*paths)->toWindows(location) : QString();
        QVariantMap state = windows_.paneOptions(pane).state;
        if (directory.isEmpty())
            return;
        state.insert(directoryKey, directory);
        windows_.setPaneState(pane, state);
    });
    if (autocomplete_)
        autocomplete_->syncPane(item, pane);
    connect(&item->session(), &TerminalSession::unknownCommand, item, [this, id, pane, item, paths](const QString& command) {
        const auto transfer = ShellTransfer::parse(command, transferKey_);
        const TerminalProfile* profile = profiles_.find(id);
        if (!transfer || !profile || !*paths)
            return;
        QStringList there;
        for (const QString& path : transfer->paths) {
            there << (*paths)->toWindows(path);
            if (there.last().isEmpty()) {
                windows_.setStatus(windowOf(pane), QCoreApplication::translate("Muxora", "Windows cannot reach %1.").arg(path));
                return;
            }
        }
        if (transfer->toUser) {
            askForReceiveFolder(pane, item, profile->name, profile->settings, [this, there](const QString& folder) {
                if (!folder.isEmpty())
                    emit transferRequested(there, folder, true);
            });
        } else {
            chooseFiles(QCoreApplication::translate("Muxora", "Files to send to %1").arg(profile->name), workspace_.window(windowOf(pane)), item,
                        [this, folder = there.first()](const QStringList& chosen) {
                            if (!chosen.isEmpty())
                                emit transferRequested(chosen, folder, false);
                        });
        }
    });
    return item;
}

TerminalPane* TerminalSetup::createPane(terminal_core::Options options, TerminalSession::Connect connectTo, PaneId pane,
                                        const std::function<Description()>& describe, bool deferStart)
{
    const auto description = std::make_shared<Description>(describe());
    const int initialScrollback = setting("scrollbackLines"_L1, description->settings).toInt();
    options.historyLines = initialScrollback;
    options.historyBytes = historyBytesFor(initialScrollback);
    options.imageBytes = 320'000'000; // As kitty and Ghostty.
    (void)prepareFont(TerminalPane::usualFont()); // The pane measures it before the settings apply.
    auto* item = new TerminalPane(std::make_unique<TerminalSession>(options, std::move(connectTo)));
    if (deferStart)
        item->setStartDeferred(true);
    emit terminalCreated(item, pane); // What it shows from earlier is no output for the log and triggers.
    const auto useTextOptions = [this, item, pane, description] {
        if (!description->remote)
            return;
        QJsonObject own = description->settings;
        if (const QVariant chosen = windows_.paneOptions(pane).state.value(terminal_text::encodingKey); chosen.isValid())
            own.insert(terminal_text::encoding, chosen.toString());
        item->session().setTextOptions(terminal_text::options(windows_.settings(), own));
    };
    const auto showWhatIsBehind = [item] {
        if (item->view().backgroundTransparency() > 0 && item->window())
            QuickWorkspace::letThrough(*item->window());
    };
    const auto useViewSettings = [this, item, description, useTextOptions, showWhatIsBehind] {
        const QJsonObject& own = description->settings;
        const QFont font = prepareFont(adjusted(TerminalPane::usualFont(), setting("fontFamily"_L1, own).toString(),
                                                setting("fontSize"_L1, own).toDouble(), setting("fontFeatures"_L1, own).toObject()));
        item->view().setFont(font);
        item->view().setGlyphOptions({.builtin = setting("builtinGlyphs"_L1, own).toBool(),
                                      .ligatures = setting("ligatures"_L1, own).toBool(),
                                      .antialiasing = antialiasing(setting("antialiasingMode"_L1, own).toString())});
        const QString close = setting("closeOnExit"_L1, own).toString();
        using Close = TerminalBehavior::Close;
        item->setBehavior({.copyOnSelect = setting("copyOnSelect"_L1, own).toBool(),
                           .rightButtonPastes = setting("rightClickBehavior"_L1, own).toString() == u"paste",
                           .confirmMultilinePaste = setting("confirmMultilinePaste"_L1, own).toBool(),
                           .closeOnExit = close == u"always" ? Close::Always : close == u"never" ? Close::Never : Close::AfterSuccess,
                           .log = {.path = setting("log.path"_L1, own).toString()
                                               .replace(u"${profile}"_s, fileNamePart(description->name))
                                               .replace(u"${host}"_s, fileNamePart(description->host)),
                                   .raw = setting("log.format"_L1, own).toString() == u"raw",
                                   .timestamps = setting("log.timestamps"_L1, own).toBool()}});
        const QList<Trigger> triggers = Trigger::read(setting("triggers"_L1, own));
        item->session().setTriggers(triggers);
        const ColorScheme scheme = ColorScheme::find(setting("colorScheme"_L1, own).toString(), ColorScheme::read(setting("colorSchemes"_L1)));
        item->view().setSelectionColors(scheme.selectionBackground, scheme.selectionForeground);
        item->view().setBackgroundPicture(backgrounds_->picture(windows_.settings(), own));
        item->view().setBackgroundTransparency(TerminalBackgrounds::transparency(windows_.settings(), own));
        showWhatIsBehind();
        const int scrollbackLines = setting("scrollbackLines"_L1, own).toInt();
        item->session().terminal()->access([&](terminal_core::Terminal& terminal) {
            terminal.setColors(scheme.colors);
            terminal.setHighlights(Trigger::highlights(triggers, scheme.colors));
            terminal.setUsualCursor(cursorShape(setting("cursorStyle"_L1, own).toString()), setting("cursorBlinking"_L1, own).toBool());
            terminal.setHistoryLimit(scrollbackLines, historyBytesFor(scrollbackLines));
        });
        item->session().terminal()->notifyChanged();
        const int seconds = setting("longCommandSeconds"_L1, own).toInt();
        item->session().setActivityOptions({.longCommand = seconds > 0 ? std::optional(std::chrono::seconds(seconds)) : std::nullopt,
                                            .programsReport = setting("allowProgramStatus"_L1, own).toBool()});
        useTextOptions();
        item->session().setLoginScript(LoginScript(setting("loginScript"_L1, own)));
    };
    useViewSettings();
    connect(item, &QQuickItem::windowChanged, item, showWhatIsBehind);
    connect(backgrounds_, &TerminalBackgrounds::loaded, item, [this, item, description](const QString& file) {
        if (TerminalBackgrounds::file(windows_.settings(), description->settings) == file)
            item->view().setBackgroundPicture(backgrounds_->picture(windows_.settings(), description->settings));
    });
    attention_->follow(item, pane, [this, description] {
        const QString bell = setting("bell"_L1, description->settings).toString();
        return TerminalAttention::Bell{.sounds = bell == u"sound" || bell == u"both", .flashes = bell == u"taskbar" || bell == u"both"};
    });
    const auto tell = [this, pane](const QString& text) { windows_.setStatus(windowOf(pane), text); };
    const auto logFailed = [tell](const QString& error) {
        tell(QCoreApplication::translate("Muxora", "The log of the terminal could not be written: %1").arg(error));
    };
    connect(&item->session(), &TerminalSession::logFailed, this, logFailed);
    if (QString error; setting("log.enabled"_L1, description->settings).toBool() && !item->startLog(&error))
        QMetaObject::invokeMethod(item, [logFailed, error] { logFailed(error); }, Qt::QueuedConnection); // It has no window yet.
    connect(&item->session(), &TerminalSession::triggered, this, [this, pane, tell](const Trigger& trigger, const QStringList& captured) {
        if (!trigger.notify.isEmpty())
            tell(filledIn(trigger.notify, captured));
        if (!trigger.command.isEmpty() && !windows_.execute(trigger.command, {{u"captured"_s, captured}}, windowOf(pane)))
            tell(QCoreApplication::translate("Muxora", "A trigger could not run the command %1.").arg(trigger.command));
    });
    connect(&item->session(), &TerminalSession::filesOffered, item, [this, item, pane, description](int transfer) {
        askForReceiveFolder(pane, item, description->name, description->settings,
                            [item, transfer](const QString& folder) { item->session().receiveFiles(transfer, folder); });
    });
    connect(item, &TerminalPane::receiveFolderNeeded, item, [this, item, pane, description](const TerminalPane::FolderChosen& done) {
        askForReceiveFolder(pane, item, description->name, description->settings, done);
    });
    connect(&item->session(), &TerminalSession::filesRequested, item, [this, item, pane, description](int transfer) {
        chooseFiles(QCoreApplication::translate("Muxora", "Files to send to %1").arg(description->name), workspace_.window(windowOf(pane)), item,
                    [item, transfer](const QStringList& chosen) { item->session().sendFiles(transfer, chosen); });
    });
    const auto reported = std::make_shared<QString>();
    const auto showTitle = [this, pane, description, reported] {
        windows_.setPaneTitle(pane, tabTitle(*description, *reported, windows_.paneOptions(pane).state.value(directoryKey).toString()));
    };
    const auto showSymbol = [this, pane, description] {
        windows_.setPaneSymbol(pane, description->symbol);
    };
    connect(&item->session(), &TerminalSession::titleReported, item, [reported, showTitle](const QString& title) {
        *reported = title;
        showTitle();
    });
    connect(&windows_, &WindowManager::paneStateChanged, item, [pane, showTitle, useTextOptions](PaneId changed) {
        if (changed != pane)
            return;
        showTitle();
        useTextOptions();
    });
    connect(this, &TerminalSetup::viewSettingsChanged, item, [description, describe, useViewSettings, showTitle, showSymbol] {
        *description = describe();
        useViewSettings();
        showTitle();
        showSymbol();
    });
    QMetaObject::invokeMethod(item, [showTitle, showSymbol] {
        showTitle();
        showSymbol();
    }, Qt::QueuedConnection); // The workspace is going through its tabs now.
    // Later: closing destroys the terminal that says so.
    connect(item, &TerminalPane::closeRequested, this,
            [this, pane] { windows_.closePane(windows_.model().tabForPane(pane), pane); }, Qt::QueuedConnection);
    connect(&item->session(), &TerminalSession::inputRefused, this, [this, pane] {
        windows_.setStatus(windowOf(pane), QCoreApplication::translate("Muxora", "Not sent: the program in the terminal has stopped reading its input."));
    });
    connect(item, &TerminalPane::pasteNeedsConfirmation, this,
            [this, pane](const QString& text) { askToPaste(pane, text); });
    connect(item, &TerminalPane::dropRejected, this, [this, pane](const QString& reason) {
        windows_.setStatus(windowOf(pane), reason);
    });
    connect(item, &TerminalPane::linkActivated, this, [this, pane](const QString& address) { openLink(pane, address); });
    return item;
}

void TerminalSetup::askForReceiveFolder(PaneId pane, TerminalPane* terminal, const QString& name, const QJsonObject& own,
                                        std::function<void(const QString& folder)> done)
{
    const QString folder = setting("receiveFolder"_L1, own).toString();
    if (QDir::isAbsolutePath(folder) && QDir(folder).exists())
        done(folder);
    else
        chooseFolder(QCoreApplication::translate("Muxora", "Folder for files from %1").arg(name), workspace_.window(windowOf(pane)), terminal, std::move(done));
}

QString TerminalSetup::tabTitle(const Description& description, const QString& title, const QString& directory) const
{
    QString text = setting("tabTitle"_L1, description.settings).toString();
    text.replace(u"${profile}"_s, description.name).replace(u"${host}"_s, description.host).replace(u"${cwd}"_s, directory);
    text = text.replace(u"${title}"_s, title).simplified(); // Last: the program writes it.
    return text.isEmpty() ? description.name : text;
}

bool TerminalSetup::open(const CommandContext& context, const QString& id)
{
    const TerminalProfile* profile = profiles_.find(id);
    QVariantMap state{{profileKey, id}};
    if (const QString directory = context.args.value(directoryKey).toString(); !directory.isEmpty())
        state.insert(directoryKey, directory);
    const TabId tab = profile ? windows_.addTab(context.window, {profile->name, contentType, state}, context.group) : TabId{};
    if (tab.isNull())
        return false;
    if (!profile->color.isEmpty() && windows_.tabColorPreset(profile->color))
        windows_.setTabColor(tab, profile->color);
    return true;
}

bool TerminalSetup::isPendingProfile(const QString& profile) const
{
    const QString target = profile.isEmpty() ? setting("defaultProfile"_L1).toString() : profile;
    return !profiles_.find(target) && profiles_.isPending(target);
}

bool TerminalSetup::openDefault(const CommandContext& context)
{
    if (isPendingProfile({})) {
        pendingDefaultOpens_.append({context.window, context.group, context.args.value(directoryKey).toString()});
        return true;
    }
    const TerminalProfile* preferred = profiles_.preferred();
    return preferred && open(context, preferred->id);
}

void TerminalSetup::openPendingDefaults()
{
    for (const auto& pending : std::exchange(pendingDefaultOpens_, {})) {
        if (!windows_.model().window(pending.window))
            continue;
        const TerminalProfile* preferred = profiles_.preferred();
        if (!preferred)
            continue;
        CommandContext context = windows_.context(pending.window);
        if (!pending.group.isNull() && windows_.model().group(pending.group))
            context.group = pending.group;
        if (!pending.directory.isEmpty())
            context.args.insert(directoryKey, pending.directory);
        open(context, preferred->id);
    }
}

bool TerminalSetup::open(WindowId window, const QString& wanted, const QString& directory)
{
    const TerminalProfile* profile = wanted.isEmpty() ? profiles_.preferred() : profiles_.find(wanted);
    if (!profile) {
        const auto named = std::ranges::find_if(profiles_.profiles(), [&](const TerminalProfile& each) {
            return each.name.compare(wanted, Qt::CaseInsensitive) == 0;
        });
        if (named == profiles_.profiles().end())
            return false;
        profile = &*named;
    }
    CommandContext context = windows_.context(window);
    context.args.insert(directoryKey, directory);
    return open(context, profile->id);
}

QStringList TerminalSetup::creationMenu() const
{
    const QList<TerminalProfile>& profiles = profiles_.profiles();
    QStringList menu;
    for (int i = 0; i < profiles.size(); ++i) {
        // Those that the user has put in order are one group.
        if (i && i >= profiles_.ordered() && (i == profiles_.ordered() || profiles.at(i).source != profiles.at(i - 1).source))
            menu << QString();
        menu << creationCommands_.at(i);
    }
    return menu;
}

void TerminalSetup::chooseProfile(const CommandContext& context)
{
    PickRequest request;
    request.name = u"ProfilePicker"_s;
    request.title = QCoreApplication::translate("Muxora", "New terminal");
    request.placeholder = QCoreApplication::translate("Muxora", "Search for a name or a command…");
    for (const TerminalProfile& profile : profiles_.profiles())
        request.items.append({profile.id, profile.name, profile.commandLine, profileSymbol(profile)});
    request.picked = [self = QPointer(this), context](const QString& id) {
        if (self)
            self->open(context, id);
    };
    workspace_.pick(context.window, std::move(request));
}

bool TerminalSetup::setProfileIcon(WindowId window, const QString& id, const QString& icon)
{
    QString error;
    if (!profiles_.setIcon(id, icon, &error)) {
        windows_.setStatus(window, error);
        return false;
    }
    return true;
}

void TerminalSetup::chooseProfileIcon(WindowId window, const TerminalProfile& profile)
{
    const QString automatic = connection_icons::resolveSymbol(profile.defaultIcon, u"terminal"_s);
    pickConnectionIcon(workspace_, window, this, automatic, [this, window, id = profile.id](const QString& icon) {
        setProfileIcon(window, id, icon);
    });
}

void TerminalSetup::offerProfiles()
{
    CommandRegistry& commands = windows_.commands();
    const QList<TerminalProfile>& profiles = profiles_.profiles();
    while (creationCommands_.size() > profiles.size())
        commands.remove(creationCommands_.takeLast());
    const CommandArgument argDirectory{directoryKey, CommandArgument::Type::Text,
                                       QCoreApplication::translate("Muxora", "Starting directory for the new terminal.")};
    for (int i = 0; i < profiles.size(); ++i) {
        const QString title = QCoreApplication::translate("Muxora", "New terminal: %1").arg(profiles.at(i).name);
        const QString icon = profileSymbol(profiles.at(i));
        if (i < creationCommands_.size()) {
            commands.setTitle(creationCommands_.at(i), title); // Keeps the keys that the user chose.
            commands.setIcon(creationCommands_.at(i), icon);
            continue;
        }
        const QString id = u"terminal.openProfile.%1"_s.arg(i + 1);
        // As in Windows Terminal, the first nine have keys.
        const auto keys = i < 9 ? QKeySequence(u"Ctrl+Shift+%1"_s.arg(i + 1)) : QKeySequence();
        commands.add({.id = id, .title = title, .category = u"file"_s, .shortcut = keys,
                      .execute = [this, i](const CommandContext& context) { return open(context, profiles_.profiles().at(i).id); },
                      .menuPath = {u"file"_s, u"newTab"_s}, .menuOrder = 10 + std::min(i, 39), .icon = icon,
                      .arguments = {argDirectory}});
        creationCommands_ << id;
    }
    commands.setIcon(u"terminal.new"_s, profiles_.preferred() ? profileSymbol(*profiles_.preferred()) : u"terminal"_s);
    windows_.addCommandsToSkipContent(creationCommands_);
    QVector<SettingDefinition::Choice> choices{{QCoreApplication::translate("Muxora", "The first one"), QString()}};
    for (const TerminalProfile& profile : profiles)
        choices.append({profile.name, profile.id});
    windows_.settings().setChoices(u"terminal.defaultProfile"_s, choices);
    emit creationCommandsChanged();
}

void TerminalSetup::addProfile(const TerminalProfile& original)
{
    DialogRequest request;
    request.name = u"AddProfileDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Add a terminal");
    request.fields = {
        {u"name"_s, QCoreApplication::translate("Muxora", "Name"), DialogField::Kind::Text, original.name},
        {u"command"_s, QCoreApplication::translate("Muxora", "Command line"), DialogField::Kind::Text,
         original.commandLine},
        {u"directory"_s, QCoreApplication::translate("Muxora", "Start in (your own folder when empty)"),
         DialogField::Kind::Text, original.directory}};
    request.acceptText = QCoreApplication::translate("Muxora", "Add");
    request.minimumSize = QSize(420, 0);
    const auto entered = [original](const QVariantMap& values) {
        const auto value = [&values](const QString& id) { return values.value(id).toString().trimmed(); };
        TerminalProfile profile = original;
        profile.name = value(u"name"_s);
        profile.commandLine = value(u"command"_s);
        profile.directory = value(u"directory"_s);
        return profile;
    };
    request.acceptable = [entered](const QVariantMap& values) {
        const TerminalProfile profile = entered(values);
        return !profile.name.isEmpty() && !profile.commandLine.isEmpty();
    };
    const WindowId window = windows_.context().window;
    request.accepted = [this, entered, window](const QVariantMap& values) {
        QString error;
        if (!profiles_.add(entered(values), &error))
            windows_.setStatus(window, error);
    };
    windows_.openDialog(window, std::move(request));
}

void TerminalSetup::registerCommands()
{
    CommandRegistry& commands = windows_.commands();
    const CommandArgument argDirectory{directoryKey, CommandArgument::Type::Text,
                                       QCoreApplication::translate("Muxora", "Starting directory for the new terminal.")};
    commands.add({.id = u"terminal.new"_s, .title = QCoreApplication::translate("Muxora", "New terminal"), .category = u"file"_s,
                  .enabled = [this](const CommandContext&) { return profiles_.preferred() != nullptr || isPendingProfile({}); },
                  .execute = [this](const CommandContext& context) { return openDefault(context); },
                  .menuPath = {u"file"_s}, .menuOrder = 5,
                  .arguments = {argDirectory}});
    // A terminal needs Ctrl+T itself; Ctrl+Shift+T works everywhere.
    commands.setBindings(u"terminal.new"_s, {{QKeySequence(u"Ctrl+T"_s), {}, u"!contentCapturesKeys"_s},
                                             {QKeySequence(u"Ctrl+Shift+T"_s)}});
    commands.add({.id = u"terminal.newWithProfile"_s, .title = QCoreApplication::translate("Muxora", "Choose terminal…"),
                  .category = u"file"_s,
                  .enabled = [this](const CommandContext&) { return !profiles_.profiles().isEmpty(); },
                  .execute = [this](const CommandContext& context) {
                      if (context.args.contains(profileKey))
                          return open(context, context.args.value(profileKey).toString());
                      chooseProfile(context);
                      return true;
                  },
                  .menuPath = {u"file"_s, u"newTab"_s}, .menuOrder = 50,
                  .arguments = {{profileKey, CommandArgument::Type::Id,
                                 QCoreApplication::translate("Muxora", "Terminal profile ID to open; asks when omitted.")},
                                argDirectory}});
    commands.add({u"terminal.addProfile"_s, QCoreApplication::translate("Muxora", "Add terminal profile…"), u"terminal"_s, {}, {},
                  [this](const CommandContext&) {
                      addProfile({});
                      return true;
                  }});
    const auto profileAt = [this](const CommandContext& context) {
        return profiles_.find(windows_.paneOptions(context.pane).state.value(profileKey).toString());
    };
    commands.add({u"terminal.duplicateProfile"_s,
                  QCoreApplication::translate("Muxora", "Duplicate terminal profile…"), u"terminal"_s, {},
                  [profileAt](const CommandContext& context) { return profileAt(context) != nullptr; },
                  [this, profileAt](const CommandContext& context) {
                      addProfile(*profileAt(context));
                      return true;
                  }});
    commands.add({.id = u"terminal.profileIcon"_s,
                  .title = QCoreApplication::translate("Muxora", "Change icon…"),
                  .category = u"terminal"_s,
                  .enabled = [profileAt](const CommandContext& context) { return profileAt(context) != nullptr; },
                  .execute = [this, profileAt](const CommandContext& context) {
                      const TerminalProfile* profile = profileAt(context);
                      if (context.args.contains(u"icon"_s))
                          return setProfileIcon(context.window, profile->id, context.args.value(u"icon"_s).toString());
                      chooseProfileIcon(context.window, *profile);
                      return true;
                  },
                  .contextMenus = {{ContextMenuTarget::Tab, {}, contentType, 5}},
                  .arguments = {{u"icon"_s, CommandArgument::Type::Text,
                                 QCoreApplication::translate("Muxora", "Icon ID (empty for automatic); asks when omitted."),
                                 connectionIconIds()}}});
    commands.add({.id = u"terminal.profileSettings"_s,
                  .title = QCoreApplication::translate("Muxora", "Settings…"),
                  .category = u"terminal"_s,
                  .enabled = [profileAt](const CommandContext& context) { return profileAt(context) != nullptr; },
                  .execute = [this, profileAt](const CommandContext& context) {
                      return openProfileSettings(context.window, profileAt(context)->id, context.group);
                  },
                  .contextMenus = {{ContextMenuTarget::Tab, {}, contentType, 6}}});
    windows_.addCommandsToSkipContent({u"terminal.new"_s});
}

bool TerminalSetup::mayClose()
{
    QStringList programs;
    const auto pending = windows_.pendingClose();
    for (const PaneId pane : pending.panes) {
        if (closeApproved_.contains(pane))
            continue;
        if (const auto* terminal = qobject_cast<TerminalPane*>(workspace_.content(pane)))
            programs += terminal->session().runningPrograms();
    }
    return !askToEnd(windows_, programs, QCoreApplication::translate("Muxora", "Close terminals?"), QCoreApplication::translate("Muxora", "Close"),
                     [this, pending] {
                         closeApproved_ = pending.panes;
                         pending.repeat();
                         closeApproved_.clear();
                     });
}

void TerminalSetup::askToPaste(PaneId pane, const QString& text)
{
    constexpr int shownLines = 8;
    constexpr int shownColumns = 100;
    const QStringList lines = text.split(u'\n');
    QStringList shown;
    for (const QString& line : lines.first(std::min<qsizetype>(lines.size(), shownLines)))
        shown += line.size() > shownColumns ? line.left(shownColumns) + u'…' : line;
    if (lines.size() > shownLines)
        shown += u"…"_s;
    DialogRequest question;
    question.name = u"PasteDialog"_s;
    question.title = QCoreApplication::translate("Muxora", "Paste several lines?");
    question.text = QCoreApplication::translate("Muxora", "The program may run each line as soon as it is pasted.")
        + u"\n\n"_s + shown.join(u'\n');
    question.acceptText = QCoreApplication::translate("Muxora", "Paste");
    question.applies = [this, pane] { return !windows_.model().tabForPane(pane).isNull(); };
    question.accepted = [this, pane, text](const QVariantMap&) {
        if (auto* terminal = qobject_cast<TerminalPane*>(workspace_.content(pane)))
            terminal->pasteConfirmed(text);
    };
    windows_.openDialog(windowOf(pane), std::move(question));
}

// The address comes from whatever the program printed, so only what cannot do
// anything by itself opens at once.
void TerminalSetup::openLink(PaneId pane, const QString& address)
{
    const QUrl url(address, QUrl::StrictMode);
    const QString scheme = url.scheme();
    const auto tell = [this, pane](const QString& text) { windows_.setStatus(windowOf(pane), text); };
    if (!url.isValid() || scheme.isEmpty())
        return tell(QCoreApplication::translate("Muxora", "This is not an address that can be opened: %1").arg(address));
    if (scheme == u"http" || scheme == u"https" || scheme == u"mailto") {
        QDesktopServices::openUrl(url);
        return;
    }
    if (scheme == u"file") {
        const TerminalProfile* profile = profiles_.find(windows_.paneOptions(pane).state.value(profileKey).toString());
        const QString file = profile ? ShellPaths(profile->commandLine, SystemProbe()).toWindows(address) : QString();
        const DWORD attributes = attributesOf(file);
        if (attributes & FILE_ATTRIBUTE_DIRECTORY && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            QDesktopServices::openUrl(QUrl::fromLocalFile(file));
        else if (attributes)
            showInExplorer(file); // Opening it could run it, or lead to another computer.
        else
            tell(QCoreApplication::translate("Muxora", "This file is not on this computer: %1").arg(address));
        return;
    }
    DialogRequest question;
    question.name = u"OpenLinkDialog"_s;
    question.title = QCoreApplication::translate("Muxora", "Open this address?");
    question.text = QCoreApplication::translate("Muxora", "Another program opens it:") + u"\n\n"_s + address.left(500);
    question.acceptText = QCoreApplication::translate("Muxora", "Open");
    question.accepted = [url](const QVariantMap&) { QDesktopServices::openUrl(url); };
    windows_.openDialog(windowOf(pane), std::move(question));
}

WindowId TerminalSetup::windowOf(PaneId pane) const
{
    const auto* group = windows_.model().group(windows_.model().groupForTab(windows_.model().tabForPane(pane)));
    return group ? group->windowId : WindowId();
}

} // namespace muxora
