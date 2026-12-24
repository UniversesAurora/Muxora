#include "file_system.hpp"

namespace muxora {

FilePath FilePath::child(const QByteArray& name) const
{
    return {bytes.endsWith('/') ? bytes + name : bytes + '/' + name};
}

FilePath FilePath::parent() const
{
    const qsizetype slash = bytes.lastIndexOf('/');
    return {bytes.first(slash == 0 ? 1 : std::max<qsizetype>(slash, 0))};
}

QByteArray FilePath::name() const
{
    return bytes.sliced(bytes.lastIndexOf('/') + 1);
}

} // namespace muxora
