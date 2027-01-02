// SPDX-License-Identifier: MIT
#include "snippet_bar.hpp"

#include "terminal_snippets.hpp"

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {

SnippetBar::SnippetBar(WindowManager& windows, TerminalSnippets& snippets, WindowId window)
    : windows_(windows)
    , snippets_(snippets)
    , window_(window)
{
    connect(&snippets, &TerminalSnippets::changed, this, &SnippetBar::refresh);
    connect(&windows, &WindowManager::commandsChanged, this, &SnippetBar::refresh); // Keys, too.
    connect(&windows, &WindowManager::layoutChanged, this, &SnippetBar::refresh);
    // A new terminal is there only after the layout has changed.
    connect(&windows, &WindowManager::layoutChanged, this, &SnippetBar::refresh, Qt::QueuedConnection);
    connect(&windows.settings(), &SettingsRegistry::changed, this, [this](const QStringList& ids) {
        if (ids.contains(groupSetting))
            refresh();
    });
    refresh();
}

void SnippetBar::setGroup(const QString& group)
{
    windows_.settings().setValue(groupSetting, group);
}

const Snippet* SnippetBar::shown(const QString& path) const
{
    const auto found = std::ranges::find(shown_, path, &Snippet::path);
    return found == shown_.end() ? nullptr : &*found;
}

void SnippetBar::send(const QString& path, bool enter)
{
    if (const Snippet* snippet = shown(path))
        snippets_.send(windows_.context(window_).pane, Snippet(*snippet), enter);
}

bool SnippetBar::sendPlace(int number)
{
    return number > 0 && number <= shown_.size() && snippets_.send(windows_.context(window_).pane, Snippet(shown_.at(number - 1)), true);
}

void SnippetBar::edit(const QString& path)
{
    if (const Snippet* snippet = shown(path))
        snippets_.edit(window_, *snippet);
}

void SnippetBar::remove(const QString& path)
{
    if (const Snippet* snippet = shown(path))
        snippets_.askToRemove(window_, *snippet);
}

void SnippetBar::add()
{
    snippets_.edit(window_, {.folder = group_});
}

void SnippetBar::refresh()
{
    if (!windows_.model().window(window_))
        return;
    QList<Snippet> shown = snippets_.snippetsFor(window_);
    QStringList groups{QString()};
    for (const Snippet& snippet : std::as_const(shown)) {
        if (!groups.contains(snippet.folder))
            groups << snippet.folder;
    }
    // Here that group may have nothing for this terminal.
    const QString chosen = windows_.settings().value(groupSetting).toString();
    const QString group = groups.contains(chosen) ? chosen : QString();
    if (!group.isEmpty())
        shown.removeIf([&](const Snippet& snippet) { return snippet.folder != group; });
    QVariantList rows;
    for (const Snippet& snippet : std::as_const(shown)) {
        QKeySequence keys = snippets_.keysOf(snippet);
        if (keys.isEmpty())
            keys = snippets_.keysOfPlace(int(rows.size()) + 1);
        const QString keyText = keys.toString(QKeySequence::NativeText);
        const QString about = snippet.description.isEmpty() ? snippet.text : snippet.description + u"\n\n"_s + snippet.text;
        rows << QVariantMap{{u"path"_s, snippet.path()}, {u"name"_s, snippet.name}, {u"text"_s, snippet.text}, {u"keys"_s, keyText},
                            {u"tip"_s, keyText.isEmpty() ? about : about + u"\n\n"_s + keyText}};
    }
    const bool hasTerminal = snippets_.hasTerminal(window_);
    if (groups == groups_ && group == group_ && shown == shown_ && rows == rows_ && hasTerminal == hasTerminal_)
        return;
    groups_ = groups;
    group_ = group;
    shown_ = std::move(shown);
    rows_ = rows;
    hasTerminal_ = hasTerminal;
    emit changed();
}

} // namespace muxora
