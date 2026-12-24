#include "terminal_histories.hpp"

#include "common/save_file.hpp"
#include "terminal/terminal_pane.hpp"

#include <window_system/settings_registry.hpp>
#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QLocale>
#include <chrono>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;

namespace {

// Rows full of colors take many times the bytes of plain ones.
constexpr qsizetype mostBytes = 512 * 1024;
const QString suffix = u".vt"_s;
const QString restoreHistory = u"terminal.restoreHistory"_s;
const QString restoreHistoryLines = u"terminal.restoreHistoryLines"_s;

} // namespace

void TerminalHistories::declareSettings(SettingsRegistry& settings)
{
    settings.add({.category = u"terminal/restart"_s,
                  .id = restoreHistory,
                  .title = QCoreApplication::translate("Muxora", "Show the text of terminals again after a restart"),
                  .description = QCoreApplication::translate("Muxora", "It is kept in files that are not encrypted. Turning this off deletes them."),
                  .defaultValue = true});
    settings.add({.category = u"terminal/restart"_s,
                  .id = restoreHistoryLines,
                  .title = QCoreApplication::translate("Muxora", "Lines to show again"),
                  .description = QCoreApplication::translate("Muxora", "Of each terminal, at most. Fewer when they are full of colors."),
                  .kind = SettingDefinition::Kind::Integer,
                  .defaultValue = 1000,
                  .minimum = 1,
                  .maximum = 100'000});
}

TerminalHistories::TerminalHistories(WindowManager& windows, QString directory, QObject* parent)
    : QObject(parent)
    , windows_(windows)
    , directory_(std::move(directory))
{
    thread_.setMaxThreadCount(1);
    connect(&timer_, &QTimer::timeout, this, [this] {
        due_ = terminals_.keys();
        saveDue();
        removeOthers();
    });
    timer_.start(std::chrono::minutes(1));
    connect(&windows_, &WindowManager::lastWindowAboutToClose, this, &TerminalHistories::saveForExit);
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, &TerminalHistories::saveForExit);
    connect(&windows_.settings(), &SettingsRegistry::changed, this, [this](const QStringList& changed) {
        if (changed.contains(restoreHistory) && !wanted())
            thread_.start([directory = directory_] { QDir(directory).removeRecursively(); });
    });
}

void TerminalHistories::follow(TerminalPane* terminal, PaneId pane)
{
    terminals_.insert(pane, terminal);
    connect(terminal, &QObject::destroyed, this, [this, pane] {
        terminals_.remove(pane);
        // Without windows the application is ending, and the pane comes back.
        if (!windows_.model().windows().isEmpty() && windows_.model().tabForPane(pane).isNull())
            thread_.start([file = fileOf(pane)] { QFile::remove(file); });
    });
    QFile file(fileOf(pane));
    if (!wanted() || !file.open(QIODevice::ReadOnly))
        return;
    terminal->session().showEarlier(file.readAll(), QCoreApplication::translate("Muxora", "Restored %1, new from here on")
                                                       .arg(QLocale().toString(QDateTime::currentDateTime(), QLocale::ShortFormat)));
}

void TerminalHistories::saveForExit()
{
    for (const PaneId pane : terminals_.keys())
        save(pane, true);
    thread_.waitForDone();
}

void TerminalHistories::saveDue()
{
    if (due_.isEmpty())
        return;
    save(due_.takeFirst(), false);
    // There may be hundreds, and the interface goes on meanwhile.
    QMetaObject::invokeMethod(this, &TerminalHistories::saveDue, Qt::QueuedConnection);
}

void TerminalHistories::save(PaneId pane, bool atEnd)
{
    TerminalPane* terminal = terminals_.value(pane);
    if (!terminal || !wanted())
        return;
    const auto content = terminal->session().contentToKeep(windows_.settings().value(restoreHistoryLines).toInt(), mostBytes, atEnd);
    if (!content)
        return;
    thread_.start([file = fileOf(pane), content = *content] {
        if (content.isEmpty())
            QFile::remove(file);
        else if (const QString error = saveFile(file, content); !error.isEmpty())
            qWarning().noquote() << file << error;
    });
}

void TerminalHistories::removeOthers()
{
    for (const QString& name : QDir(directory_).entryList({u'*' + suffix}, QDir::Files)) {
        const PaneId pane(name.chopped(suffix.size()));
        if (windows_.model().tabForPane(pane).isNull())
            thread_.start([file = fileOf(pane)] { QFile::remove(file); });
    }
}

bool TerminalHistories::wanted() const
{
    return windows_.settings().value(restoreHistory).toBool();
}

QString TerminalHistories::fileOf(PaneId pane) const
{
    return directory_ + u'/' + pane.toString(QUuid::WithoutBraces) + suffix;
}

} // namespace muxora
