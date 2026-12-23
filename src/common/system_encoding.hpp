#pragma once

#include <QString>

namespace muxora {

// Text of programs that know no Unicode: in the encoding that the system has
// for those, whatever this program itself uses.
[[nodiscard]] QString fromSystemEncoding(QByteArrayView text);

} // namespace muxora
