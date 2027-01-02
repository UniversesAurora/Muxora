#pragma once

#include <QStringList>

namespace muxora {

// The IPv4 addresses at which other computers may reach this one. The one in
// the network of the router is the first.
[[nodiscard]] QStringList lanAddresses();

} // namespace muxora
