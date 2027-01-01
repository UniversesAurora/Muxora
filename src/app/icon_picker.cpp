// SPDX-License-Identifier: MIT
#include "icon_picker.hpp"

#include "file_chooser.hpp"
#include "terminal/connection_icons.hpp"

#include <QCoreApplication>
#include <QPointer>
#include <QQuickWindow>
#include <utility>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {

const QStringList& connectionIconIds()
{
    static const QStringList ids = [] {
        QStringList list{QString()};
        for (const connection_icons::Entry& entry : connection_icons::osEntries())
            list.append(entry.id);
        for (const connection_icons::Entry& entry : connection_icons::commonEntries())
            list.append(entry.id);
        return list;
    }();
    return ids;
}

void pickConnectionIcon(QuickWorkspace& workspace, WindowId window, QObject* context, const QString& automaticSymbol,
                        std::function<void(const QString& icon)> picked)
{
    PickRequest request;
    request.name = u"IconPicker"_s;
    request.title = QCoreApplication::translate("Muxora", "Choose an icon");
    request.placeholder = QCoreApplication::translate("Muxora", "Search for a system or an icon…");
    request.items.append({u"auto"_s, QCoreApplication::translate("Muxora", "Automatic"),
                          QCoreApplication::translate("Muxora", "Use the detected or usual icon"), automaticSymbol});
    const QString systemKind = QCoreApplication::translate("Muxora", "System");
    for (const connection_icons::Entry& entry : connection_icons::osEntries())
        request.items.append({entry.id, entry.label, systemKind, entry.id});
    const QString iconKind = QCoreApplication::translate("Muxora", "Icon");
    for (const connection_icons::Entry& entry : connection_icons::commonEntries())
        request.items.append({entry.id, entry.label, iconKind, entry.id});
    request.items.append({u"picture"_s, QCoreApplication::translate("Muxora", "Choose a picture…"),
                          QCoreApplication::translate("Muxora", "Use a picture file from this computer"), u"open"_s});
    request.picked = [ws = QPointer(&workspace), window, guard = QPointer(context), picked = std::move(picked)](const QString& id) mutable {
        if (!guard || !ws)
            return;
        if (id == "auto"_L1) {
            picked(QString());
        } else if (id == "picture"_L1) {
            chooseFile(QCoreApplication::translate("Muxora", "Choose an icon picture"), ws->window(window),
                       guard.data(), [picked = std::move(picked)](const QString& file) {
                           if (!file.isEmpty())
                               picked(file);
                       });
        } else {
            picked(id);
        }
    };
    workspace.pick(window, std::move(request));
}

} // namespace muxora
