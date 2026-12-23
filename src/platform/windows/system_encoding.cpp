#include "common/system_encoding.hpp"

#include <windows.h>

namespace muxora {

QString fromSystemEncoding(QByteArrayView text)
{
    // Not CP_ACP: that is UTF-8 in this program, as its manifest says.
    DWORD encoding = CP_ACP;
    GetLocaleInfoEx(LOCALE_NAME_SYSTEM_DEFAULT, LOCALE_IDEFAULTANSICODEPAGE | LOCALE_RETURN_NUMBER,
                    reinterpret_cast<LPWSTR>(&encoding), sizeof encoding / sizeof(WCHAR));
    QString result(text.size(), Qt::Uninitialized); // At most one for each byte.
    result.resize(MultiByteToWideChar(encoding, 0, text.data(), int(text.size()),
                                      reinterpret_cast<LPWSTR>(result.data()), int(result.size())));
    return result;
}

} // namespace muxora
