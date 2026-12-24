#pragma once

#include <QStringList>
#include <functional>

class QObject;
class QWindow;

namespace muxora {

// The dialog of the system, over a window. Nothing is chosen when the user
// cancels it. `done` is called later, unless the context is gone by then.
void chooseFiles(const QString& title, QWindow* window, QObject* context, std::function<void(const QStringList& files)> done);
void chooseFolder(const QString& title, QWindow* window, QObject* context, std::function<void(const QString& folder)> done);

} // namespace muxora
