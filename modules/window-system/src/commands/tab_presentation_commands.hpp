// SPDX-License-Identifier: MIT
#pragma once
#include <QString>
#include <QVariantMap>
#include <QVector>
namespace window_system {
class WindowManager;
void registerTabPresentationCommands(WindowManager* manager);
// The tab color presets as command choices, each setting the color
// argument; `reset` names the empty choice.
QVector<QPair<QStringList, QVariantMap>> tabColorChoices(const WindowManager* manager, const QString& reset);
// The symbols that tab folders can have, and what to call them. The first is
// the dot they have otherwise.
[[nodiscard]] QVector<QPair<QString, QString>> tabFolderIcons();
}
