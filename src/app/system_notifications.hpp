#pragma once

#include <QString>
#include <QUuid>
#include <functional>

namespace muxora {

struct SystemNotification {
    QString title;
    QString text;
    QUuid window;
    QUuid pane; // Null: of the whole window.
};

using ShowNotification = std::function<bool(const SystemNotification&)>; // False: it failed.

// A newer one of a pane takes the place of the one before. By the system, which
// may keep it for later or, if the user wants that, not show it at all.
bool showSystemNotification(const SystemNotification& notification, std::function<void()> activated);
void removeSystemNotification(QUuid pane);

} // namespace muxora
