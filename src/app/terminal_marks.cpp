#include "terminal_marks.hpp"

#include "terminal/terminal_pane.hpp"
#include "terminal_find.hpp"
#include "workspace_host/quick_placeholder.hpp"

#include <terminal_view/terminal_view.hpp>

#include <QCoreApplication>
#include <QKeyEvent>
#include <algorithm>
#include <optional>
#include <utility>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

using terminal_core::MarkMotion;
using terminal_core::MarkSelection;
using terminal_view::TerminalView;

struct Motion {
    const char* name; // As key bindings give it.
    MarkMotion motion;
    QStringList keys;
    bool copies = true; // After the key that copies.
};

const QList<Motion>& motions()
{
    // Characters that need Shift on some keyboards only are there with and
    // without it.
    static const QList<Motion> all{
        {"left", MarkMotion::Left, {u"h"_s, u"left"_s, u"backspace"_s}},
        {"down", MarkMotion::Down, {u"j"_s, u"down"_s}},
        {"up", MarkMotion::Up, {u"k"_s, u"up"_s}},
        {"right", MarkMotion::Right, {u"l"_s, u"right"_s, u"space"_s}},
        {"wordStart", MarkMotion::WordStart, {u"w"_s}},
        {"wordBack", MarkMotion::WordBack, {u"b"_s}},
        {"wordEnd", MarkMotion::WordEnd, {u"e"_s}},
        {"bigWordStart", MarkMotion::BigWordStart, {u"shift+w"_s}},
        {"bigWordBack", MarkMotion::BigWordBack, {u"shift+b"_s}},
        {"bigWordEnd", MarkMotion::BigWordEnd, {u"shift+e"_s}},
        {"lineStart", MarkMotion::LineStart, {u"0"_s, u"home"_s}},
        {"lineText", MarkMotion::LineText, {u"shift+^"_s, u"^"_s}},
        {"lineEnd", MarkMotion::LineEnd, {u"shift+$"_s, u"$"_s, u"end"_s}},
        {"bracket", MarkMotion::Bracket, {u"shift+%"_s, u"%"_s}},
        {"paragraphBack", MarkMotion::ParagraphBack, {u"shift+{"_s, u"{"_s}},
        {"paragraphOn", MarkMotion::ParagraphOn, {u"shift+}"_s, u"}"_s}},
        {"promptBack", MarkMotion::PromptBack, {u"[,["_s}},
        {"promptOn", MarkMotion::PromptOn, {u"],]"_s}},
        {"screenTop", MarkMotion::ShownTop, {u"shift+h"_s}},
        {"screenMiddle", MarkMotion::ShownMiddle, {u"shift+m"_s}},
        {"screenBottom", MarkMotion::ShownBottom, {u"shift+l"_s}},
        {"bufferStart", MarkMotion::Top, {u"g,g"_s}},
        {"bufferEnd", MarkMotion::Bottom, {u"shift+g"_s}},
        {"halfPageUp", MarkMotion::HalfPageUp, {u"ctrl+u"_s}, false},
        {"halfPageDown", MarkMotion::HalfPageDown, {u"ctrl+d"_s}, false},
        {"pageUp", MarkMotion::PageUp, {u"ctrl+b"_s, u"pgup"_s}, false},
        {"pageDown", MarkMotion::PageDown, {u"ctrl+f"_s, u"pgdown"_s}, false},
        {"rowUp", MarkMotion::RowUp, {u"ctrl+y"_s}, false},
        {"rowDown", MarkMotion::RowDown, {u"ctrl+e"_s}, false},
        {"toTop", MarkMotion::ToTop, {u"z,t"_s}, false},
        {"toMiddle", MarkMotion::ToMiddle, {u"z,z"_s}, false},
        {"toBottom", MarkMotion::ToBottom, {u"z,b"_s}, false},
    };
    return all;
}

const Motion* motionOf(const QVariantMap& args)
{
    const QString name = args.value(u"motion"_s).toString();
    const auto found = std::ranges::find_if(motions(), [&](const Motion& motion) { return name == QLatin1StringView(motion.name); });
    return found == motions().end() ? nullptr : &*found;
}

std::optional<MarkSelection> selectionOf(const QVariantMap& args)
{
    const QString name = args.value(u"mode"_s).toString();
    for (const auto selection : {MarkSelection::Characters, MarkSelection::Lines, MarkSelection::Block}) {
        if (name == TerminalPane::modeName(selection))
            return selection;
    }
    return std::nullopt;
}

bool countIsValid(const QVariantMap& args)
{
    const int count = args.value(u"count"_s, 1).toInt();
    return count >= 1 && count <= TerminalMarks::highestCount;
}

const auto whileMarking = u"terminalFocus && terminalMarkMode"_s;
const auto whileMoving = whileMarking + u" && !terminalVisualMode"_s;
const auto whileSelecting = whileMarking + u" && terminalVisualMode"_s;

} // namespace

void TerminalMarks::addCommands(WindowManager& windows, QuickWorkspace& workspace, QQmlEngine& engine)
{
    const auto paneAt = [&workspace](const CommandContext& context) {
        return qobject_cast<TerminalPane*>(workspace.content(context.pane));
    };
    const auto marksAt = [paneAt](const CommandContext& context) {
        TerminalPane* pane = paneAt(context);
        return pane ? pane->findChild<TerminalMarks*>(Qt::FindDirectChildrenOnly) : nullptr;
    };
    CommandRegistry& commands = windows.commands();
    using Enabled = std::function<bool(const TerminalMarks&, const QVariantMap&)>;
    const auto addPlain = [&commands, marksAt](const QString& id, const QString& title, const std::function<void(TerminalMarks&, const QVariantMap&)>& run,
                                               const Enabled& enabled = {}, QVector<CommandArgument> arguments = {}) {
        commands.add({.id = id, .title = title, .category = u"terminal"_s,
                      .enabled = [marksAt, enabled](const CommandContext& context) {
                          const TerminalMarks* marks = marksAt(context);
                          return marks && (!enabled || enabled(*marks, context.args));
                      },
                      .execute = [marksAt, run](const CommandContext& context) {
                          run(*marksAt(context), context.args);
                          return true;
                      },
                      .arguments = std::move(arguments)});
    };
    // These use up the count that was typed, whether they do with it or not.
    using Handler = std::function<bool(TerminalMarks&, const QVariantMap&, int count)>;
    const auto add = [&commands, marksAt](const QString& id, const QString& title, const Handler& run, const Enabled& enabled = {},
                                          QVector<CommandArgument> arguments = {}) {
        commands.add({.id = id, .title = title, .category = u"terminal"_s,
                      .enabled = [marksAt, enabled](const CommandContext& context) {
                          const TerminalMarks* marks = marksAt(context);
                          return marks && countIsValid(context.args) && (!enabled || enabled(*marks, context.args));
                      },
                      .execute = [marksAt, run](const CommandContext& context) {
                          TerminalMarks& marks = *marksAt(context);
                          const int typed = marks.takeCount();
                          return run(marks, context.args, context.args.value(u"count"_s, typed).toInt());
                      },
                      .arguments = std::move(arguments)});
    };
    using ArgType = CommandArgument::Type;
    const CommandArgument argCount{u"count"_s, ArgType::Integer,
                                   QCoreApplication::translate("Muxora", "Number of times to repeat the action.")};
    const CommandArgument argBackward{u"backward"_s, ArgType::Boolean,
                                      QCoreApplication::translate("Muxora", "Search backward instead of forward.")};
    const CommandArgument argReverse{u"reverse"_s, ArgType::Boolean,
                                     QCoreApplication::translate("Muxora", "Search in the opposite direction.")};
    QStringList motionNames, copyMotionNames;
    for (const Motion& motion : motions()) {
        const QString name = QString::fromLatin1(motion.name);
        motionNames.append(name);
        if (motion.copies)
            copyMotionNames.append(name);
    }
    const QStringList selectionModes{TerminalPane::modeName(MarkSelection::Characters),
                                     TerminalPane::modeName(MarkSelection::Lines),
                                     TerminalPane::modeName(MarkSelection::Block)};
    const QStringList copyUnits{u"line"_s, u"word"_s, u"bigWord"_s};
    const auto keys = [](const QStringList& names, const QString& when = whileMarking, const QVariantMap& args = {}) {
        QVector<CommandBinding> bindings;
        for (const QString& name : names)
            bindings << CommandBinding{QKeySequence(name), args, when};
        return bindings;
    };
    const auto isSelecting = [](const TerminalMarks& marks) {
        return marks.pane_.view().marking() != MarkSelection::None;
    };

    const auto enter = u"terminal.markMode.enter"_s;
    commands.add({.id = enter, .title = QCoreApplication::translate("Muxora", "Browse with keyboard"), .category = u"terminal"_s,
                  .enabled = [paneAt, marksAt](const CommandContext& context) { return paneAt(context) && !marksAt(context); },
                  .execute = [paneAt, &windows, &engine](const CommandContext& context) {
                      new TerminalMarks(*paneAt(context), windows, engine);
                      return true;
                  },
                  .menuPath = {u"terminal"_s, u"marks"_s}, .menuOrder = 30,
                  .contextMenus = {{ContextMenuTarget::Pane, {}, u"terminal.local"_s, 22},
                                   {ContextMenuTarget::Pane, {}, u"terminal.ssh"_s, 22}}});
    commands.setBindings(enter, keys({u"ctrl+shift+m"_s}, u"terminalFocus && !terminalMarkMode"_s));
    windows.addCommandsToSkipContent({enter});

    const auto exit = u"terminal.markMode.exit"_s;
    add(exit, QCoreApplication::translate("Muxora", "Browsing the terminal: type again"), [](TerminalMarks& marks, const QVariantMap&, int) {
        marks.pane_.view().stopMarking();
        return true;
    });
    // While selecting, I begins what to select.
    commands.setBindings(exit, keys({u"i"_s}, whileMoving) + keys({u"ctrl+shift+m"_s}));

    const auto cancel = u"terminal.markMode.cancel"_s;
    addPlain(cancel, QCoreApplication::translate("Muxora", "Browsing the terminal: one step back"),
             [](TerminalMarks& marks, const QVariantMap&) { marks.cancel(); });
    commands.setBindings(cancel, keys({u"esc"_s}));

    const auto appendCount = u"terminal.markMode.appendCount"_s;
    addPlain(appendCount, QCoreApplication::translate("Muxora", "Browsing the terminal: how often to do what comes next"),
        [](TerminalMarks& marks, const QVariantMap& args) { marks.appendDigit(args.value(u"digit"_s).toInt()); },
        [](const TerminalMarks& marks, const QVariantMap& args) {
            bool number = false;
            const int digit = args.value(u"digit"_s).toInt(&number);
            return number && digit <= 9 && digit >= (marks.hasCount() ? 0 : 1);
        },
        {{u"digit"_s, ArgType::Integer, QCoreApplication::translate("Muxora", "Digit from 0 to 9 to append to the repeat count."), {}, true}});
    QVector<CommandBinding> digits = keys({u"0"_s}, whileMarking + u" && terminalMarkCount"_s, {{u"digit"_s, 0}});
    for (int digit = 1; digit <= 9; ++digit)
        digits << keys({QString::number(digit)}, whileMarking, {{u"digit"_s, digit}});
    commands.setBindings(appendCount, digits);

    const auto move = u"terminal.markMode.move"_s;
    add(move, QCoreApplication::translate("Muxora", "Browsing the terminal: move"),
        [](TerminalMarks& marks, const QVariantMap& args, int count) {
            marks.pane_.view().moveMark(motionOf(args)->motion, count);
            return true;
        },
        [](const TerminalMarks&, const QVariantMap& args) { return motionOf(args) != nullptr; },
        {{u"motion"_s, ArgType::Text, QCoreApplication::translate("Muxora", "Motion to move the mark by."), motionNames, true},
         argCount});
    QVector<CommandBinding> moves, copies;
    for (const Motion& motion : motions()) {
        const QVariantMap args{{u"motion"_s, QString::fromLatin1(motion.name)}};
        for (const QString& key : motion.keys) {
            moves << keys({key}, key == u"0" ? whileMarking + u" && !terminalMarkCount"_s : whileMarking, args);
            if (motion.copies)
                copies << keys({u"y,"_s + key}, whileMoving, args);
        }
    }
    commands.setBindings(move, moves);

    const auto moveToCharacter = u"terminal.markMode.moveToCharacter"_s;
    add(moveToCharacter, QCoreApplication::translate("Muxora", "Browsing the terminal: go to the character typed next"),
        [](TerminalMarks& marks, const QVariantMap& args, int count) {
            marks.moveToNextKey(!args.value(u"backward"_s).toBool(), args.value(u"before"_s).toBool(), count);
            return true;
        },
        {},
        {argBackward,
         {u"before"_s, ArgType::Boolean, QCoreApplication::translate("Muxora", "Stop one cell before the character.")},
         argCount});
    commands.setBindings(moveToCharacter, keys({u"f"_s}) + keys({u"shift+f"_s}, whileMarking, {{u"backward"_s, true}})
                                              + keys({u"t"_s}, whileMarking, {{u"before"_s, true}})
                                              + keys({u"shift+t"_s}, whileMarking, {{u"backward"_s, true}, {u"before"_s, true}}));

    const auto characterAgain = u"terminal.markMode.moveToCharacterAgain"_s;
    add(characterAgain, QCoreApplication::translate("Muxora", "Browsing the terminal: go to that character again"),
        [](TerminalMarks& marks, const QVariantMap& args, int count) { return marks.moveToCharacterAgain(args.value(u"reverse"_s).toBool(), count); },
        {}, {argReverse, argCount});
    commands.setBindings(characterAgain, keys({u";"_s}) + keys({u","_s}, whileMarking, {{u"reverse"_s, true}}));

    const auto select = u"terminal.markMode.setSelection"_s;
    add(select, QCoreApplication::translate("Muxora", "Browsing the terminal: select characters, lines or a block"),
        [](TerminalMarks& marks, const QVariantMap& args, int) {
            marks.select(*selectionOf(args));
            return true;
        },
        [](const TerminalMarks&, const QVariantMap& args) { return selectionOf(args).has_value(); },
        {{u"mode"_s, ArgType::Text, QCoreApplication::translate("Muxora", "Selection mode to toggle."), selectionModes, true}});
    QVector<CommandBinding> selections;
    for (const auto& [key, selection] : {std::pair(u"v"_s, MarkSelection::Characters), std::pair(u"shift+v"_s, MarkSelection::Lines),
                                         std::pair(u"ctrl+v"_s, MarkSelection::Block)})
        selections << keys({key}, whileMarking, {{u"mode"_s, TerminalPane::modeName(selection)}});
    commands.setBindings(select, selections);

    const auto selectWord = u"terminal.markMode.selectWord"_s;
    add(selectWord, QCoreApplication::translate("Muxora", "Browsing the terminal: select the word"),
        [](TerminalMarks& marks, const QVariantMap& args, int) { return marks.pane_.view().selectWordAtMark(args.value(u"big"_s).toBool()); },
        {},
        {{u"big"_s, ArgType::Boolean, QCoreApplication::translate("Muxora", "Select a whitespace-delimited word instead of a regular word.")}});
    commands.setBindings(selectWord, keys({u"i,w"_s}, whileSelecting) + keys({u"i,shift+w"_s}, whileSelecting, {{u"big"_s, true}}));

    const auto swap = u"terminal.markMode.swapEndpoint"_s;
    add(swap, QCoreApplication::translate("Muxora", "Browsing the terminal: go to the other end of the selection"),
        [](TerminalMarks& marks, const QVariantMap&, int) {
            marks.pane_.view().swapMark();
            return true;
        },
        [isSelecting](const TerminalMarks& marks, const QVariantMap&) { return isSelecting(marks); });
    commands.setBindings(swap, keys({u"o"_s}));

    const auto copy = u"terminal.markMode.copy"_s;
    add(copy, QCoreApplication::translate("Muxora", "Browsing the terminal: copy the selection, or what a move goes over"),
        [](TerminalMarks& marks, const QVariantMap& args, int count) {
            TerminalView& view = marks.pane_.view();
            if (view.marking() != MarkSelection::None)
                return marks.copy();
            const QString what = args.value(u"what"_s).toString();
            if (what == u"line")
                view.selectOver(MarkMotion::Down, count - 1); // With the line itself.
            else if (!what.isEmpty() ? !view.selectWordAtMark(what == u"bigWord") : !view.selectOver(motionOf(args)->motion, count))
                return false;
            view.swapMark(); // Where it starts is where the user stays.
            return marks.copy();
        },
        [isSelecting, copyUnits](const TerminalMarks& marks, const QVariantMap& args) {
            const Motion* motion = motionOf(args);
            return isSelecting(marks) || (motion && motion->copies) || copyUnits.contains(args.value(u"what"_s).toString());
        },
        {{u"what"_s, ArgType::Text, QCoreApplication::translate("Muxora", "Text unit to copy when nothing is selected."), copyUnits},
         {u"motion"_s, ArgType::Text, QCoreApplication::translate("Muxora", "Motion whose covered range to copy when nothing is selected."), copyMotionNames},
         argCount});
    commands.setBindings(copy, keys({u"y"_s, u"return"_s, u"enter"_s}, whileSelecting) + copies
                                   + keys({u"y,y"_s, u"shift+y"_s}, whileMoving, {{u"what"_s, u"line"_s}})
                                   + keys({u"y,i,w"_s}, whileMoving, {{u"what"_s, u"word"_s}})
                                   + keys({u"y,i,shift+w"_s}, whileMoving, {{u"what"_s, u"bigWord"_s}}));

    const auto find = u"terminal.markMode.find"_s;
    add(find, QCoreApplication::translate("Muxora", "Browsing the terminal: find"), [&engine](TerminalMarks& marks, const QVariantMap& args, int) {
        TerminalFind::open(marks.pane_, engine).edit(!args.value(u"backward"_s).toBool());
        return true;
    }, {}, {argBackward});
    commands.setBindings(find, keys({u"/"_s, u"shift+/"_s}) + keys({u"shift+?"_s, u"?"_s}, whileMarking, {{u"backward"_s, true}}));

    const auto findWord = u"terminal.markMode.findWord"_s;
    add(findWord, QCoreApplication::translate("Muxora", "Browsing the terminal: find the word"), [&engine](TerminalMarks& marks, const QVariantMap& args, int) {
        const QString word = marks.pane_.session().terminal()->access([](terminal_core::Terminal& terminal) { return terminal.goToWordAtMark(); });
        if (word.isEmpty())
            return false;
        TerminalFind::open(marks.pane_, engine).findWord(word, !args.value(u"backward"_s).toBool());
        return true;
    }, {}, {argBackward});
    commands.setBindings(findWord, keys({u"shift+*"_s, u"*"_s}) + keys({u"shift+#"_s, u"#"_s}, whileMarking, {{u"backward"_s, true}}));

    const auto findNext = u"terminal.markMode.findNext"_s;
    add(findNext, QCoreApplication::translate("Muxora", "Browsing the terminal: go to the next place found"),
        [](TerminalMarks& marks, const QVariantMap& args, int count) {
            for (; count > 0; --count)
                TerminalFind::of(marks.pane_)->goOn(args.value(u"reverse"_s).toBool());
            return true;
        },
        [](const TerminalMarks& marks, const QVariantMap&) { return TerminalFind::of(marks.pane_) != nullptr; },
        {argReverse, argCount});
    commands.setBindings(findNext, keys({u"n"_s}) + keys({u"shift+n"_s}, whileMarking, {{u"reverse"_s, true}}));
}

TerminalMarks::TerminalMarks(TerminalPane& pane, WindowManager& windows, QQmlEngine& engine)
    : QObject(&pane)
    , pane_(pane)
    , windows_(windows)
{
    TerminalView& view = pane.view();
    view.startMarking();
    connect(&view, &TerminalView::markingChanged, this, [this] {
        if (pane_.view().marking()) {
            emit changed();
            return;
        }
        setParent(nullptr); // No command finds it from here on.
        sign_->setVisible(false);
        setInput(0, false);
        deleteLater();
    });
    connect(&view, &TerminalView::markedTextGone, this, [this] {
        say(QCoreApplication::translate("Muxora", "What was selected is no longer there"));
    });
    connect(&view, &QQuickItem::activeFocusChanged, this, [this](bool focused) {
        if (!focused) // It comes back after a command from the palette.
            setInput(0, false);
    });
    connect(&windows, &WindowManager::shortcutAbandoned, this, [this] { setInput(0, false); });
    view.installEventFilter(this);
    sign_ = createPage(engine, u"TerminalMarkSign"_s, {{u"marks"_s, QVariant::fromValue<QObject*>(this)}, {u"terminal"_s, QVariant::fromValue<QQuickItem*>(&view)}});
    sign_->setParent(this);
    sign_->setParentItem(&pane);
}

TerminalMarks::~TerminalMarks()
{
    delete sign_; // It still asks for the rest.
}

QString TerminalMarks::mode() const
{
    switch (pane_.view().marking().value_or(MarkSelection::None)) {
    case MarkSelection::None: return QCoreApplication::translate("Muxora", "Browsing");
    case MarkSelection::Characters: return QCoreApplication::translate("Muxora", "Selecting characters");
    case MarkSelection::Lines: return QCoreApplication::translate("Muxora", "Selecting lines");
    case MarkSelection::Block: return QCoreApplication::translate("Muxora", "Selecting a block");
    }
    Q_UNREACHABLE_RETURN({});
}

QString TerminalMarks::hint() const
{
    const bool selecting = pane_.view().marking().value_or(MarkSelection::None) != MarkSelection::None;
    const auto bindings = windows_.commands().bindings(selecting ? u"terminal.markMode.cancel"_s : u"terminal.markMode.exit"_s);
    if (bindings.isEmpty())
        return {};
    const QString key = bindings.first().sequence.toString(QKeySequence::NativeText);
    return selecting ? QCoreApplication::translate("Muxora", "%1: select nothing").arg(key)
                     : QCoreApplication::translate("Muxora", "%1: type again").arg(key);
}

QString TerminalMarks::note() const
{
    if (waiting_)
        return QCoreApplication::translate("Muxora", "Type the character to go to");
    return hasCount() ? QString::number(count_) : note_;
}

void TerminalMarks::appendDigit(int digit)
{
    const int count = 10 * count_ + digit;
    setInput(count > highestCount ? 0 : count, false);
    if (count > highestCount)
        say(QCoreApplication::translate("Muxora", "%1 times at most").arg(highestCount));
}

int TerminalMarks::takeCount()
{
    const int typed = std::max(count_, 1);
    setInput(0, false);
    return typed;
}

void TerminalMarks::select(MarkSelection selection)
{
    TerminalView& view = pane_.view();
    view.selectFromMark(view.marking() == selection ? MarkSelection::None : selection);
}

bool TerminalMarks::copy()
{
    if (!pane_.copy())
        return false;
    pane_.view().selectFromMark(MarkSelection::None);
    return true;
}

void TerminalMarks::moveToNextKey(bool forward, bool before, int count)
{
    wanted_ = {0, forward, before};
    wantedCount_ = count;
    setInput(0, true);
}

void TerminalMarks::useCharacter(const QString& text)
{
    setInput(0, false);
    const auto characters = text.toUcs4();
    if (characters.isEmpty() || !QChar::isPrint(characters.first()))
        return;
    wanted_.character = characters.first();
    pane_.view().moveMark(wanted_, wantedCount_);
}

bool TerminalMarks::moveToCharacterAgain(bool reverse, int count)
{
    terminal_core::MarkCharacter wanted = wanted_;
    wanted.forward = wanted.forward != reverse;
    return wanted.character != 0 && pane_.view().moveMark(wanted, count, true);
}

void TerminalMarks::cancel()
{
    TerminalView& view = pane_.view();
    if (hasCount())
        setInput(0, false);
    else if (view.marking() == MarkSelection::None)
        view.stopMarking();
    else
        view.selectFromMark(MarkSelection::None);
}

bool TerminalMarks::eventFilter(QObject* watched, QEvent* event)
{
    // A key that is no command. Shift and the like only belong to the next one.
    if (event->type() == QEvent::KeyPress) {
        const auto* press = static_cast<QKeyEvent*>(event);
        const int key = press->key();
        if (key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Alt || key == Qt::Key_AltGr || key == Qt::Key_Meta)
            return false;
        if (waiting_)
            useCharacter(press->text());
        else
            setInput(0, false);
    }
    return QObject::eventFilter(watched, event);
}

void TerminalMarks::setInput(int count, bool waiting)
{
    if (count == count_ && waiting == waiting_ && note_.isEmpty())
        return;
    count_ = count;
    waiting_ = waiting;
    note_.clear();
    pane_.setMarkInput(hasCount(), waiting);
    emit changed();
}

void TerminalMarks::say(const QString& note)
{
    note_ = note;
    emit changed();
}

} // namespace muxora
