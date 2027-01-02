#include "common/lan_addresses.hpp"

#include <QHostAddress>
#include <QObject>

#include <winsock2.h>
#include <ws2tcpip.h>

#include <iphlpapi.h>

#include <algorithm>
#include <tuple>
#include <vector>

namespace muxora {
namespace {

class AddressWatch final : public QObject {
public:
    AddressWatch(QObject* context, std::function<void()> changed) : QObject(context), changed_(std::move(changed))
    {
        NotifyUnicastIpAddressChange(AF_INET, [](void* watch, MIB_UNICASTIPADDRESS_ROW*, MIB_NOTIFICATION_TYPE) {
            auto* self = static_cast<AddressWatch*>(watch);
            QMetaObject::invokeMethod(self, self->changed_, Qt::QueuedConnection); // Called on a thread of the system.
        }, this, FALSE, &handle_);
    }
    ~AddressWatch() override
    {
        if (handle_)
            CancelMibChangeNotify2(handle_); // Waits for a call that runs.
    }

private:
    std::function<void()> changed_;
    HANDLE handle_ = nullptr;
};

} // namespace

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

void followLanAddresses(QObject* context, std::function<void()> changed)
{
    new AddressWatch(context, std::move(changed));
}

} // namespace muxora
