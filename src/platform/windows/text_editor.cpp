#include "app/text_editor.hpp"

#include <windows.h>
#include <shlwapi.h>

#include <QDir>
#include <QFileInfo>

namespace muxora {

QString textEditor()
{
    wchar_t program[1024];
    DWORD size = DWORD(std::size(program));
    // Of Notepad from the store it is only the name.
    if (SUCCEEDED(AssocQueryStringW(ASSOCF_INIT_IGNOREUNKNOWN, ASSOCSTR_EXECUTABLE, L".txt", L"open", program, &size)))
        return QString::fromWCharArray(program);
    return QStringLiteral("notepad.exe");
}

bool isProgram(const QString& file)
{
    const QString extension = u'.' + QFileInfo(file).suffix();
    return AssocIsDangerous(reinterpret_cast<const wchar_t*>(extension.utf16()));
}

} // namespace muxora
