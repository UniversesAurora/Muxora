#include "terminal_habits.hpp"

#include <terminal_core/terminal.hpp>
#include <terminal_view/terminal_view.hpp>

#include <QCoreApplication>
#include <QJsonObject>
#include <algorithm>
#include <chrono>
#include <iterator>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;

namespace {

TerminalBehavior::RightClick rightClick(const QString& name)
{
    using enum TerminalBehavior::RightClick;
    return name == u"menu" ? Menu
        : name == u"copyPaste"  ? CopyOrPaste
        : name == u"selectWord" ? SelectWordAndMenu
        : name == u"nothing"    ? Nothing
                                : Paste;
}

TerminalBehavior::MiddleClick middleClick(const QString& name)
{
    using enum TerminalBehavior::MiddleClick;
    return name == u"nothing" ? Nothing : Paste;
}

// Backslashes stand for what no one can write into a field.
QByteArray withEscapes(const QString& text)
{
    QByteArray bytes = text.toUtf8();
    for (qsizetype i = 0; (i = bytes.indexOf('\\', i)) >= 0 && i + 1 < bytes.size(); ++i) {
        constexpr std::pair<char, char> known[]{{'0', '\0'}, {'n', '\n'}, {'r', '\r'}, {'t', '\t'}, {'\\', '\\'}};
        if (const auto* escape = std::ranges::find(known, bytes[i + 1], &std::pair<char, char>::first); escape != std::end(known))
            bytes.replace(i, 2, &escape->second, 1);
    }
    return bytes;
}

} // namespace

void terminal_habits::declareSettings(SettingsRegistry& settings, const QString& category, const QString& programs)
{
    using Kind = SettingDefinition::Kind;
    settings.add({.category = category,
                  .id = u"terminal.copyOnSelect"_s,
                  .title = QCoreApplication::translate("Muxora", "Selecting copies"),
                  .description = QCoreApplication::translate("Muxora", "Text goes to the clipboard as soon as it is selected."),
                  .defaultValue = true});
    settings.add({.category = category,
                  .id = u"terminal.copyFormatting"_s,
                  .title = QCoreApplication::translate("Muxora", "Copy with formatting"),
                  .description = QCoreApplication::translate("Muxora", "Colors, bold text and the font are kept when the text is pasted into a document or a mail."),
                  .defaultValue = false});
    settings.add({.category = category,
                  .id = u"terminal.searchWebUrl"_s,
                  .title = QCoreApplication::translate("Muxora", "Web search address"),
                  .description = QCoreApplication::translate("Muxora", "Opened in the browser to search for the selected text, which takes the place of %s."),
                  .kind = Kind::Text,
                  .defaultValue = u"https://www.bing.com/search?q=%22%s%22"_s});
    settings.add({.category = category,
                  .id = u"terminal.trimPaste"_s,
                  .title = QCoreApplication::translate("Muxora", "Trim trailing blanks when pasting one line"),
                  .description = QCoreApplication::translate("Muxora", "Keeps a line break at the end from running the line at once. Several lines are pasted as they are."),
                  .defaultValue = true});
    settings.add({.category = category,
                  .id = u"terminal.confirmMultilinePaste"_s,
                  .title = QCoreApplication::translate("Muxora", "Ask before pasting several lines"),
                  .description = QCoreApplication::translate("Muxora", "Only where the program would run them at once."),
                  .defaultValue = true,
                  .perContent = true});
    settings.add({.category = category,
                  .id = u"terminal.confirmLargePaste"_s,
                  .title = QCoreApplication::translate("Muxora", "Ask before pasting more than 5 KiB"),
                  .defaultValue = true,
                  .perContent = true});
    settings.add({.category = category,
                  .id = u"terminal.allowClipboardWrite"_s,
                  .title = QCoreApplication::translate("Muxora", "Programs may write to the clipboard"),
                  .description = QCoreApplication::translate("Muxora", "Only while the terminal has the focus. Programs can never read the clipboard."),
                  .defaultValue = true});
    settings.add({.category = category,
                  .id = u"terminal.rightClickBehavior"_s,
                  .title = QCoreApplication::translate("Muxora", "Right mouse button"),
                  .kind = Kind::Choice,
                  .defaultValue = u"paste"_s,
                  .choices = {{QCoreApplication::translate("Muxora", "Pastes"), u"paste"_s},
                              {QCoreApplication::translate("Muxora", "Opens a menu"), u"menu"_s},
                              {QCoreApplication::translate("Muxora", "Copies a selection, else pastes"), u"copyPaste"_s},
                              {QCoreApplication::translate("Muxora", "Selects the word and opens a menu"), u"selectWord"_s},
                              {QCoreApplication::translate("Muxora", "Does nothing"), u"nothing"_s}}});
    settings.add({.category = category,
                  .id = u"terminal.middleClickBehavior"_s,
                  .title = QCoreApplication::translate("Muxora", "Middle mouse button"),
                  .kind = Kind::Choice,
                  .defaultValue = u"paste"_s,
                  .choices = {{QCoreApplication::translate("Muxora", "Pastes"), u"paste"_s},
                              {QCoreApplication::translate("Muxora", "Does nothing"), u"nothing"_s}}});
    settings.add({.category = category,
                  .id = u"terminal.wordSeparators"_s,
                  .title = QCoreApplication::translate("Muxora", "Characters that separate words"),
                  .description = QCoreApplication::translate("Muxora", "Where a double click ends a word. Blanks always do."),
                  .kind = Kind::Text,
                  .defaultValue = QString(terminal_core::defaultWordSeparators)});
    settings.add({.category = category,
                  .id = u"terminal.altClickMovesCursor"_s,
                  .title = QCoreApplication::translate("Muxora", "Alt and a click move the cursor"),
                  .description = QCoreApplication::translate("Muxora", "In a command that is being typed, by sending left or right arrow keys. Without shell integration, only in the row of the cursor."),
                  .defaultValue = true});
    settings.add({.category = category,
                  .id = u"terminal.wheelSpeed"_s,
                  .title = QCoreApplication::translate("Muxora", "Mouse wheel speed"),
                  .description = QCoreApplication::translate("Muxora", "Multiplies how far the wheel scrolls."),
                  .kind = Kind::Real,
                  .defaultValue = 1.0,
                  .minimum = 0.1,
                  .maximum = 20,
                  .decimals = 1});
    settings.add({.category = category,
                  .id = u"terminal.fastWheelSpeed"_s,
                  .title = QCoreApplication::translate("Muxora", "Faster wheel with Alt"),
                  .description = QCoreApplication::translate("Muxora", "Multiplies the wheel speed once more while Alt is held."),
                  .kind = Kind::Real,
                  .defaultValue = 5.0,
                  .minimum = 0.1,
                  .maximum = 50,
                  .decimals = 1});
    settings.add({.category = category,
                  .id = u"terminal.ctrlWheelZooms"_s,
                  .title = QCoreApplication::translate("Muxora", "Ctrl and the wheel change the font size"),
                  .description = QCoreApplication::translate("Muxora", "For that terminal alone, without changing the setting."),
                  .defaultValue = true});
    settings.add({.category = category,
                  .id = u"terminal.hidePointerWhileTyping"_s,
                  .title = QCoreApplication::translate("Muxora", "Hide the pointer while typing"),
                  .description = QCoreApplication::translate("Muxora", "Moving the mouse shows it again."),
                  .defaultValue = false});
    settings.add({.category = category,
                  .id = u"terminal.focusFollowsMouse"_s,
                  .title = QCoreApplication::translate("Muxora", "Focus follows the pointer"),
                  .description = QCoreApplication::translate("Muxora", "Moving the pointer into a pane gives it the focus while Muxora is active and no button or menu is held."),
                  .defaultValue = false});
    settings.add({.category = category,
                  .id = u"terminal.ctrlAltIsAltGr"_s,
                  .title = QCoreApplication::translate("Muxora", "Ctrl+Alt acts as AltGr"),
                  .description = QCoreApplication::translate("Muxora", "Types characters such as @ and { on layouts that have them there. Turned off, the program gets Ctrl+Alt."),
                  .defaultValue = true});
    settings.add({.category = category,
                  .id = u"terminal.scrollOnInput"_s,
                  .title = QCoreApplication::translate("Muxora", "Scroll to the bottom on input"),
                  .defaultValue = true});
    settings.add({.category = category,
                  .id = u"terminal.scrollOnOutput"_s,
                  .title = QCoreApplication::translate("Muxora", "Scroll to the bottom on output"),
                  .defaultValue = false});
    settings.add({.category = programs,
                  .id = u"terminal.keepAlive.seconds"_s,
                  .title = QCoreApplication::translate("Muxora", "Keep idle servers connected"),
                  .description = QCoreApplication::translate("Muxora", "After how many seconds without typing something is sent, for servers and bastion hosts that log idle users out; 0 for never. Nothing is sent in terminals of this computer, to full-screen programs and at password prompts."),
                  .kind = Kind::Integer,
                  .defaultValue = 0,
                  .minimum = 0,
                  .maximum = 86400,
                  .perContent = true});
    settings.add({.category = programs,
                  .id = u"terminal.keepAlive.text"_s,
                  .title = QCoreApplication::translate("Muxora", "What is sent to idle servers"),
                  .description = QCoreApplication::translate("Muxora", "\\0 is a null character, which bash ignores; cmd and PowerShell on a server take it for a key. \\n, \\r, \\t and \\\\ can be used as well."),
                  .kind = Kind::Text,
                  .defaultValue = u"\\0"_s,
                  .perContent = true});
}

TerminalBehavior terminal_habits::behavior(const SettingsRegistry& settings, const QJsonObject& own)
{
    const auto setting = [&](QLatin1StringView name) { return settings.value("terminal."_L1 + name, own); };
    return {.copyOnSelect = setting("copyOnSelect"_L1).toBool(),
            .copyFormatting = setting("copyFormatting"_L1).toBool(),
            .trimPaste = setting("trimPaste"_L1).toBool(),
            .confirmMultilinePaste = setting("confirmMultilinePaste"_L1).toBool(),
            .confirmLargePaste = setting("confirmLargePaste"_L1).toBool(),
            .allowClipboardWrite = setting("allowClipboardWrite"_L1).toBool(),
            .scrollOnInput = setting("scrollOnInput"_L1).toBool(),
            .rightClick = rightClick(setting("rightClickBehavior"_L1).toString()),
            .middleClick = middleClick(setting("middleClickBehavior"_L1).toString())};
}

void terminal_habits::apply(const SettingsRegistry& settings, const QJsonObject& own, TerminalPane& pane)
{
    const auto setting = [&](QLatin1StringView name) { return settings.value("terminal."_L1 + name); };
    pane.view().setInputOptions({.altClickMovesCursor = setting("altClickMovesCursor"_L1).toBool(),
                                 .wheelSpeed = setting("wheelSpeed"_L1).toDouble(),
                                 .fastWheelSpeed = setting("fastWheelSpeed"_L1).toDouble(),
                                 .ctrlWheelZooms = setting("ctrlWheelZooms"_L1).toBool(),
                                 .hidePointerWhileTyping = setting("hidePointerWhileTyping"_L1).toBool(),
                                 .focusFollowsMouse = setting("focusFollowsMouse"_L1).toBool(),
                                 .ctrlAltIsAltGr = setting("ctrlAltIsAltGr"_L1).toBool(),
                                 .scrollOnInput = setting("scrollOnInput"_L1).toBool()});
    const QString separators = setting("wordSeparators"_L1).toString();
    const bool scrollOnOutput = setting("scrollOnOutput"_L1).toBool();
    pane.session().terminal()->access([&](terminal_core::Terminal& terminal) {
        terminal.setWordSeparators(separators);
        terminal.setScrollOnOutput(scrollOnOutput);
    });
    pane.session().setKeepAlive(std::chrono::seconds(settings.value(u"terminal.keepAlive.seconds"_s, own).toInt()),
                                withEscapes(settings.value(u"terminal.keepAlive.text"_s, own).toString()));
}

} // namespace muxora
