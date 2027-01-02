// SPDX-License-Identifier: MIT
#include "terminal_snippets.hpp"

#include "common/json_file.hpp"
#include "snippet_bar.hpp"
#include "terminal/terminal_pane.hpp"
#include "terminal_commands.hpp"
#include "workspace_host/quick_placeholder.hpp"

#include <QClipboard>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QQuickItem>
#include <QUrl>
#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

const auto stripId = u"snippets"_s;
const auto sendCommand = u"terminal.sendSnippet"_s;
const auto sendPlaceCommand = u"terminal.snippetBar.send"_s;
const auto snippetArgument = u"snippet"_s;
const auto numberArgument = u"number"_s;
const auto fileItem = u"file"_s;
const auto newItem = u"new"_s;
constexpr int placesWithKeys = 12;

const auto nameField = u"SnippetName"_s;
const auto textField = u"SnippetText"_s;
const auto enterField = u"SnippetEnter"_s;
const auto folderField = u"SnippetFolder"_s;
const auto keysField = u"SnippetKeys"_s;
const auto hostsField = u"SnippetHosts"_s;
const auto descriptionField = u"SnippetDescription"_s;

const Snippet* find(const QList<Snippet>& snippets, const QString& text)
{
    auto found = std::ranges::find(snippets, text, &Snippet::path);
    if (found == snippets.end())
        found = std::ranges::find(snippets, text, &Snippet::name);
    return found == snippets.end() ? nullptr : &*found;
}

bool isMeant(const CommandBinding& binding, const Snippet& snippet, const QList<Snippet>& snippets)
{
    const Snippet* meant = find(snippets, binding.args.value(snippetArgument).toString());
    return meant && meant->path() == snippet.path();
}

QVector<PickRequest::Item> itemsOf(const QList<Snippet>& snippets)
{
    QVector<PickRequest::Item> items;
    for (const Snippet& snippet : snippets)
        items.append({QString::number(items.size()), snippet.path(), snippet.text.simplified(), u"code"_s});
    return items;
}

// Another command that already has these keys.
QString otherUseOf(const CommandRegistry& commands, const QKeySequence& keys)
{
    for (const Command& command : commands.commands()) {
        if (!keys.isEmpty() && command.id != sendCommand && std::ranges::find(command.bindings, keys, &CommandBinding::sequence) != command.bindings.end())
            return QCoreApplication::translate("Muxora", "These keys are also for: %1").arg(command.title);
    }
    return {};
}

Snippet entered(const QVariantMap& values)
{
    Snippet snippet{.name = values.value(nameField).toString().trimmed(), .text = values.value(textField).toString(),
                    .folder = values.value(folderField).toString().trimmed(),
                    .description = values.value(descriptionField).toString().trimmed(), .enter = values.value(enterField).toBool()};
    for (const QString& host : values.value(hostsField).toString().split(u',', Qt::SkipEmptyParts)) {
        if (!host.trimmed().isEmpty())
            snippet.hosts << host.trimmed();
    }
    return snippet;
}

QKeySequence enteredKeys(const QVariantMap& values)
{
    return QKeySequence::fromString(values.value(keysField).toString(), QKeySequence::PortableText);
}

} // namespace

void TerminalSnippets::declareSettings(SettingsRegistry& settings)
{
    settings.add({.category = u"terminal"_s,
                  .id = SnippetBar::groupSetting,
                  .title = QCoreApplication::translate("Muxora", "Group of the snippet bar"),
                  .description = QCoreApplication::translate("Muxora", "The snippets that the bar shows; all of them when empty."),
                  .kind = SettingDefinition::Kind::Text,
                  .defaultValue = QString()});
}

TerminalSnippets::TerminalSnippets(WindowManager& windows, QuickWorkspace& workspace, QQmlEngine& engine, const QString& userDirectory,
                                   PlaceOf placeOf, QObject* parent)
    : QObject(parent)
    , windows_(windows)
    , workspace_(workspace)
    , engine_(engine)
    , placeOf_(std::move(placeOf))
    , store_(userDirectory)
{
    workspace.addStrip({.id = stripId, .title = QCoreApplication::translate("Muxora", "Snippet bar"), .shown = false,
                        .create = [this](WindowId window) { return createBar(window); }});
    addCommands();
    connect(&store_, &SnippetStore::changed, this, &TerminalSnippets::changed);
    connect(&store_, &SnippetStore::changed, this, &TerminalSnippets::reportProblems);
    QMetaObject::invokeMethod(this, &TerminalSnippets::reportProblems, Qt::QueuedConnection); // There is no window yet.
}

void TerminalSnippets::addCommands()
{
    CommandRegistry& commands = windows_.commands();
    const QString menu = u"snippets"_s;
    commands.addMenu({{u"terminal"_s, menu}, QCoreApplication::translate("Muxora", "Snippets"), 46});
    const auto hasTerminal = [this](const CommandContext& context) { return terminalAt(workspace_, context.pane) != nullptr; };
    commands.add({.id = sendCommand, .title = QCoreApplication::translate("Muxora", "Send snippet…"), .category = u"terminal"_s,
                  .enabled = hasTerminal,
                  .execute = [this](const CommandContext& context) { return choose(context); },
                  .menuPath = {u"terminal"_s, menu}, .menuOrder = 10,
                  .contextMenus = {{ContextMenuTarget::Pane, {}, u"terminal.local"_s, 34}, {ContextMenuTarget::Pane, {}, u"terminal.ssh"_s, 35}},
                  .icon = u"code"_s, .label = QCoreApplication::translate("Muxora", "Snippets"),
                  .arguments = {{snippetArgument, CommandArgument::Type::Text,
                                 QCoreApplication::translate("Muxora", "Name of the snippet, or group/name; asks when omitted.")}}});
    commands.add({.id = u"terminal.addSnippet"_s, .title = QCoreApplication::translate("Muxora", "Add snippet…"), .category = u"terminal"_s,
                  .execute = [this](const CommandContext& context) {
                      const TerminalPane* terminal = terminalAt(workspace_, context.pane);
                      edit(context.window, {.text = !terminal ? QString() : terminal->session().terminal()->access([](terminal_core::Terminal& shown) {
                          return shown.selectedText();
                      })});
                      return true;
                  },
                  .menuPath = {u"terminal"_s, menu}, .menuOrder = 20});
    commands.add({.id = u"terminal.editSnippets"_s, .title = QCoreApplication::translate("Muxora", "Edit snippets…"), .category = u"terminal"_s,
                  .execute = [this](const CommandContext& context) { return chooseToEdit(context.window); },
                  .menuPath = {u"terminal"_s, menu}, .menuOrder = 30});
    commands.add({.id = u"terminal.snippetBar"_s, .title = QCoreApplication::translate("Muxora", "Show or hide the snippet bar"),
                  .category = u"terminal"_s,
                  .enabled = [this](const CommandContext& context) { return windows_.toolbarState(context.window, stripId).has_value(); },
                  .execute = [this](const CommandContext& context) {
                      const bool shows = !windows_.toolbarState(context.window, stripId)->visible;
                      if (shows)
                          windows_.setToolbarsVisible(context.window, true);
                      return windows_.setToolbarVisible(context.window, stripId, shows);
                  },
                  .menuPath = {u"terminal"_s, menu}, .menuOrder = 40});

    // A command of its own: what the user binds to the other one stands alone
    // in the file of shortcuts.
    QVector<CommandBinding> places;
    for (int number = 1; number <= placesWithKeys; ++number)
        places.append({QKeySequence(u"Ctrl+F%1"_s.arg(number)), {{numberArgument, number}}, u"terminalFocus"_s});
    const auto barWith = [this](const CommandContext& context) -> SnippetBar* {
        const int number = context.args.value(numberArgument).toInt();
        SnippetBar* bar = bars_.value(context.window);
        const auto* item = bar ? qobject_cast<QQuickItem*>(bar->parent()) : nullptr;
        return item && item->isVisible() && number >= 1 && number <= bar->count() ? bar : nullptr;
    };
    commands.add({.id = sendPlaceCommand, .title = QCoreApplication::translate("Muxora", "Send from the snippet bar"), .category = u"terminal"_s,
                  // Else the keys are for the program.
                  .enabled = [barWith](const CommandContext& context) { return barWith(context) != nullptr; },
                  .execute = [barWith](const CommandContext& context) {
                      return barWith(context)->sendPlace(context.args.value(numberArgument).toInt());
                  },
                  .bindings = places,
                  .arguments = {{numberArgument, CommandArgument::Type::Integer,
                                 QCoreApplication::translate("Muxora", "Which one in the bar, from 1."), {}, true}}});
    windows_.addCommandsToSkipContent({sendCommand, sendPlaceCommand});
}

QQuickItem* TerminalSnippets::createBar(WindowId window)
{
    auto* bar = new SnippetBar(windows_, *this, window);
    auto* item = createPage(engine_, u"SnippetBar"_s, {{u"bar"_s, QVariant::fromValue<QObject*>(bar)}});
    bar->setParent(item);
    bars_.insert(window, bar);
    return item;
}

bool TerminalSnippets::hasTerminal(WindowId window) const
{
    return terminalAt(workspace_, windows_.context(window).pane) != nullptr;
}

QList<Snippet> TerminalSnippets::snippetsFor(WindowId window) const
{
    const TerminalPane* terminal = terminalAt(workspace_, windows_.context(window).pane);
    return terminal ? snippetsFor(*terminal) : store_.snippets();
}

QList<Snippet> TerminalSnippets::snippetsFor(const TerminalPane& terminal) const
{
    return store_.forHost(placeOf_(terminal).names);
}

bool TerminalSnippets::choose(const CommandContext& context)
{
    if (const QString meant = context.args.value(snippetArgument).toString(); !meant.isEmpty()) {
        if (const Snippet* snippet = find(store_.snippets(), meant))
            return send(context.pane, Snippet(*snippet), true);
        windows_.setStatus(context.window, QCoreApplication::translate("Muxora", "There is no snippet “%1”.").arg(meant));
        return false;
    }
    const QList<Snippet> snippets = store_.forHost(placeOf_(*terminalAt(workspace_, context.pane)).names);
    PickRequest request;
    request.name = u"SnippetPicker"_s;
    request.title = QCoreApplication::translate("Muxora", "Send snippet");
    request.placeholder = QCoreApplication::translate("Muxora", "Search for a snippet…");
    request.items = itemsOf(snippets);
    if (snippets.isEmpty())
        request.items.append({newItem, QCoreApplication::translate("Muxora", "Add snippet…"), {}, u"add"_s});
    request.picked = [guard = QPointer(this), snippets, window = context.window, pane = context.pane](const QString& id) {
        if (!guard)
            return;
        if (id == newItem)
            guard->edit(window, {});
        else
            guard->send(pane, snippets.at(id.toInt()), true);
    };
    return workspace_.pick(context.window, std::move(request));
}

bool TerminalSnippets::chooseToEdit(WindowId window)
{
    const QList<Snippet> snippets = store_.snippets();
    PickRequest request;
    request.name = u"SnippetPicker"_s;
    request.title = QCoreApplication::translate("Muxora", "Edit snippet");
    request.placeholder = QCoreApplication::translate("Muxora", "Search for a snippet…");
    request.items = itemsOf(snippets);
    request.items.append({newItem, QCoreApplication::translate("Muxora", "Add snippet…"), {}, u"add"_s});
    request.items.append({fileItem, QCoreApplication::translate("Muxora", "Open the file with all snippets"), QDir::toNativeSeparators(store_.path()), u"file"_s});
    request.picked = [guard = QPointer(this), snippets, window](const QString& id) {
        if (!guard)
            return;
        if (id == fileItem)
            guard->openFile(window);
        else
            guard->edit(window, id == newItem ? Snippet() : snippets.at(id.toInt()));
    };
    return workspace_.pick(window, std::move(request));
}

bool TerminalSnippets::openFile(WindowId window)
{
    QString error;
    if (!QFileInfo::exists(store_.path()) && !JsonFile::write(store_.path(), "[\n]\n", &error)) {
        windows_.setStatus(window, error);
        return false;
    }
    if (QDesktopServices::openUrl(QUrl::fromLocalFile(store_.path())))
        return true;
    windows_.setStatus(window, QCoreApplication::translate("Muxora", "Could not open %1.").arg(QDir::toNativeSeparators(store_.path())));
    return false;
}

bool TerminalSnippets::send(PaneId pane, const Snippet& snippet, bool enter, qsizetype replaced)
{
    TerminalPane* terminal = terminalAt(workspace_, pane);
    if (!terminal)
        return false;
    const auto lineOf = [](const TerminalPane& each) {
        return each.session().terminal()->access([](const terminal_core::Terminal& shown) { return shown.commandLine(); });
    };
    struct Receiver {
        QPointer<TerminalPane> pane;
        int connection = 0;
        std::optional<terminal_core::CommandLine> line;
    };
    QList<Receiver> receivers;
    for (TerminalPane* each : QList{terminal} + terminal->companions())
        receivers.append({each, each->session().connection(), lineOf(*each)});
    QHash<QString, QString> known{
        {u"selection"_s, terminal->session().terminal()->access([](terminal_core::Terminal& shown) { return shown.selectedText(); })}};
    // Another program may have to make it first.
    if (snippet.text.contains(u"${clipboard"_s))
        known.insert(u"clipboard"_s, QGuiApplication::clipboard()->text());
    const auto deliver = [this, receivers, lineOf, snippet, enter, replaced](QHash<QString, QString> values) {
        bool sent = false;
        for (const auto& [each, connection, line] : receivers) {
            // While the user was asked, it may have been connected again,
            // perhaps to another computer, or the line to replace in may be
            // another one.
            if (!each || !each->takesText() || each->session().connection() != connection || (replaced > 0 && lineOf(*each) != line))
                continue;
            values.insert(u"host"_s, placeOf_(*each).host);
            values.insert(u"cwd"_s, each->session().reportedDirectory());
            each->submit(expandSnippet(snippet.text, values), enter && snippet.enter, replaced);
            sent = true;
        }
        if (!sent)
            windows_.setStatus(windows_.context().window, QCoreApplication::translate("Muxora", "Nothing was sent: no terminal there can receive it now"));
    };
    const QList<SnippetPlaceholder> missing = snippetPlaceholders(snippet.text);
    if (missing.isEmpty()) {
        deliver(known);
        return true;
    }
    DialogRequest question;
    question.name = u"SnippetValuesDialog"_s;
    question.title = snippet.name;
    question.text = snippet.text;
    for (const SnippetPlaceholder& each : missing)
        question.fields.append({each.name, each.name, DialogField::Kind::Text, each.defaultValue});
    question.acceptText = enter ? QCoreApplication::translate("Muxora", "Send") : QCoreApplication::translate("Muxora", "Insert");
    question.minimumSize = QSize(420, 0);
    question.applies = [this, pane] { return !windows_.model().tabForPane(pane).isNull(); };
    question.accepted = [guard = QPointer(this), known, deliver](const QVariantMap& values) {
        if (!guard)
            return;
        auto all = known;
        for (const auto& [name, value] : values.asKeyValueRange())
            all.insert(name, value.toString());
        deliver(all);
    };
    const auto* group = windows_.model().group(windows_.model().groupForTab(windows_.model().tabForPane(pane)));
    return group && windows_.openDialog(group->windowId, std::move(question)) != 0;
}

void TerminalSnippets::edit(WindowId window, const Snippet& snippet)
{
    const bool isNew = snippet.name.isEmpty();
    QVector<QPair<QString, QVariant>> folders, hosts;
    for (const Snippet& other : store_.snippets()) {
        if (!other.folder.isEmpty() && !folders.contains(QPair<QString, QVariant>(other.folder, other.folder)))
            folders.append({other.folder, other.folder});
    }
    if (const TerminalPane* terminal = terminalAt(workspace_, windows_.context(window).pane)) {
        for (const QString& name : placeOf_(*terminal).names)
            hosts.append({name, name});
    }
    using Kind = DialogField::Kind;
    DialogRequest request;
    request.name = u"SnippetDialog"_s;
    request.title = isNew ? QCoreApplication::translate("Muxora", "Add snippet") : QCoreApplication::translate("Muxora", "Edit snippet");
    request.fields = {
        {nameField, QCoreApplication::translate("Muxora", "Name"), Kind::Text, snippet.name},
        {.id = textField, .label = QCoreApplication::translate("Muxora", "Text to send"), .kind = Kind::Lines, .value = snippet.text,
         .detail = QCoreApplication::translate("Muxora", "${name} and ${name:default} are asked for before it is sent. ${clipboard}, ${selection}, ${host} and ${cwd} are filled in.")},
        {enterField, QCoreApplication::translate("Muxora", "Press Enter after it"), Kind::Check, snippet.enter},
        {.id = folderField, .label = QCoreApplication::translate("Muxora", "Snippet group"), .value = snippet.folder, .choices = folders},
        {keysField, QCoreApplication::translate("Muxora", "Shortcut"), Kind::Keys, keysOf(snippet).toString(QKeySequence::PortableText)},
        {.id = hostsField, .label = QCoreApplication::translate("Muxora", "Only for these sessions or hosts (separated by commas)"),
         .value = snippet.hosts.join(u", "_s), .choices = hosts},
        {descriptionField, QCoreApplication::translate("Muxora", "Description"), Kind::Text, snippet.description}};
    request.acceptText = isNew ? QCoreApplication::translate("Muxora", "Add") : QCoreApplication::translate("Muxora", "Save");
    request.minimumSize = QSize(480, 0);
    request.acceptable = [](const QVariantMap& values) {
        const Snippet now = entered(values);
        return !now.name.isEmpty() && !now.text.isEmpty();
    };
    request.problem = [this, before = isNew ? QString() : snippet.path()](const QVariantMap& values) {
        const Snippet now = entered(values);
        const bool taken = !now.name.isEmpty() && now.path() != before
            && std::ranges::any_of(store_.snippets(), [&](const Snippet& other) { return other.path() == now.path(); });
        return taken ? QCoreApplication::translate("Muxora", "This group already has a snippet with this name.") : QString();
    };
    request.note = [this](const QVariantMap& values) { return otherUseOf(windows_.commands(), enteredKeys(values)); };
    request.accepted = [guard = QPointer(this), window, snippet](const QVariantMap& values) {
        if (guard)
            guard->store(window, snippet, entered(values), enteredKeys(values));
    };
    windows_.openDialog(window, std::move(request));
}

void TerminalSnippets::store(WindowId window, const Snippet& before, const Snippet& after, const QKeySequence& keys)
{
    QString error;
    const QList<Snippet> snippets = store_.snippets();
    if (before.name.isEmpty() ? store_.add(after, &error) : store_.replace(before, after, &error))
        moveKeys(snippets, before, after, keys);
    else
        windows_.setStatus(window, error);
}

void TerminalSnippets::askToRemove(WindowId window, const Snippet& snippet)
{
    DialogRequest question;
    question.name = u"RemoveSnippetDialog"_s;
    question.title = QCoreApplication::translate("Muxora", "Delete the snippet “%1”?").arg(snippet.name);
    question.text = snippet.text;
    question.acceptText = QCoreApplication::translate("Muxora", "Delete");
    question.destructive = true;
    question.accepted = [guard = QPointer(this), window, snippet](const QVariantMap&) {
        if (!guard)
            return;
        QString error;
        const QList<Snippet> snippets = guard->store_.snippets();
        if (guard->store_.remove(snippet, &error))
            guard->moveKeys(snippets, snippet, std::nullopt, {});
        else
            guard->windows_.setStatus(window, error);
    };
    windows_.openDialog(window, std::move(question));
}

QKeySequence TerminalSnippets::keysOf(const Snippet& snippet) const
{
    for (const CommandBinding& binding : windows_.commands().bindings(sendCommand)) {
        if (!snippet.name.isEmpty() && isMeant(binding, snippet, store_.snippets()))
            return binding.sequence;
    }
    return {};
}

QKeySequence TerminalSnippets::keysOfPlace(int number) const
{
    for (const CommandBinding& binding : windows_.commands().bindings(sendPlaceCommand)) {
        if (binding.args.value(numberArgument).toInt() == number)
            return binding.sequence;
    }
    return {};
}

void TerminalSnippets::moveKeys(const QList<Snippet>& snippets, const Snippet& before, const std::optional<Snippet>& after, const QKeySequence& keys)
{
    const auto old = windows_.commands().bindings(sendCommand);
    QVector<CommandBinding> bindings;
    bool first = true; // The one that the window for it shows.
    for (CommandBinding binding : old) {
        if (!before.name.isEmpty() && isMeant(binding, before, snippets)) {
            if (std::exchange(first, false) && after)
                binding.sequence = keys;
            if (!after || binding.sequence.isEmpty())
                continue;
            binding.args.insert(snippetArgument, after->path());
        }
        bindings.append(binding);
    }
    if (first && after && !keys.isEmpty())
        bindings.append({keys, {{snippetArgument, after->path()}}, u"terminalFocus"_s, BindingSource::User});
    if (bindings != old)
        windows_.commands().setBindings(sendCommand, std::move(bindings));
}

void TerminalSnippets::reportProblems()
{
    if (!store_.problems().isEmpty())
        windows_.setStatus(windows_.context().window, QDir::toNativeSeparators(store_.path()) + u": "_s + store_.problems().join(u'\n'));
}

} // namespace muxora
