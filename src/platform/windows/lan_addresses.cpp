#include "common/lan_addresses.hpp"

#include <QHostAddress>

#include <winsock2.h>

#include <iphlpapi.h>

#include <algorithm>
#include <tuple>
#include <vector>

namespace muxora {

QStringList lanAddresses()
{
    ULONG size = 32 * 1024;
    std::vector<std::byte> memory;
    IP_ADAPTER_ADDRESSES* adapters = nullptr;
    ULONG result = ERROR_BUFFER_OVERFLOW;
    while (result == ERROR_BUFFER_OVERFLOW) { // There may be more by now.
        memory.resize(size);
        adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(memory.data());
        result = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_DNS_SERVER, nullptr, adapters, &size);
    }
    if (result != NO_ERROR)
        return {};

    // Virtual machines and VPNs add adapters. That of the router has a
    // gateway and is a card, and of two the system prefers the one that is
    // faster, as it says in the metric.
    std::vector<std::tuple<bool, ULONG, QString>> found;
    for (const auto* adapter = adapters; adapter; adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp || adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK)
            continue;
        const bool isCard = adapter->IfType == IF_TYPE_ETHERNET_CSMACD || adapter->IfType == IF_TYPE_IEEE80211;
        for (const auto* address = adapter->FirstUnicastAddress; address; address = address->Next) {
            const QHostAddress host(address->Address.lpSockaddr);
            if (!host.isLinkLocal())
                found.emplace_back(!isCard || !adapter->FirstGatewayAddress, adapter->Ipv4Metric, host.toString());
        }
    }
    std::ranges::sort(found);
    QStringList addresses;
    for (const auto& [unlikely, metric, address] : found)
        addresses << address;
    return addresses;
}

} // namespace muxora
