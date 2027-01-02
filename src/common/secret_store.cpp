#include "common/secret_store.hpp"

#include <QRandomGenerator>

namespace muxora {

QString newSecret()
{
    constexpr QLatin1StringView letters("ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789");
    constexpr int length = 24;
    QString secret;
    for (int i = 0; i < length; ++i)
        secret += letters[QRandomGenerator::system()->bounded(letters.size())];
    return secret;
}

} // namespace muxora
