#include "beep.hpp"

#include <QtGui/private/qguiapplication_p.h>
#include <QtGui/qpa/qplatformintegration.h>

namespace muxora {

// What QApplication::beep() does, without Qt Widgets.
void beep()
{
    QGuiApplicationPrivate::platformIntegration()->beep();
}

} // namespace muxora
