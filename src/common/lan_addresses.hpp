#pragma once

#include <QStringList>
#include <functional>

class QObject;

namespace muxora {

// The IPv4 addresses at which other computers may reach this one. The one in
// the network of the router is the first.
[[nodiscard]] QStringList lanAddresses();

// Calls `changed` when they may be others, as long as `context` exists.
void followLanAddresses(QObject* context, std::function<void()> changed);

} // namespace muxora
