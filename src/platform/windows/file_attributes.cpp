#include "file_attributes.hpp"

#include <qt_windows.h>

namespace muxora::windows {

std::unordered_set<std::wstring> hiddenNames(const std::filesystem::path& directory)
{
    std::unordered_set<std::wstring> names;
    WIN32_FIND_DATAW found;
    const HANDLE search = FindFirstFileExW((directory / L"*").c_str(), FindExInfoBasic, &found, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (search == INVALID_HANDLE_VALUE)
        return names;
    do {
        if (found.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN)
            names.insert(found.cFileName);
    } while (FindNextFileW(search, &found));
    FindClose(search);
    return names;
}

} // namespace muxora::windows
