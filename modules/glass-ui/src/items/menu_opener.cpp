// SPDX-License-Identifier: MIT
#include "menu_opener.hpp"

#include <QtQuickTemplates2/private/qquickmenu_p.h>

namespace glass_ui {

void MenuOpener::open(QObject* menu)
{
    auto* popup = qobject_cast<QQuickMenu*>(menu);
    Q_ASSERT(popup);
    if (popup->isVisible())
        popup->QQuickPopup::setVisible(true);
    else
        popup->open();
}

} // namespace glass_ui
