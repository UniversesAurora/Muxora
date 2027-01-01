// What desktop_start_test.cpp starts. Without Qt, which is not in the PATH of
// the user. Says that it runs, and answers when it is asked, if it still can.
#include <windows.h>

#include <string>

int wmain(int, wchar_t** arguments)
{
    const std::wstring name = arguments[1];
    const auto event = [&](const wchar_t* what) { return CreateEventW(nullptr, TRUE, FALSE, (name + what).c_str()); };
    if (GetEnvironmentVariableW(L"MUXORA_TEST_OF_AI_PROGRAM", nullptr, 0) > 0)
        return 1;
    const HANDLE asked = event(L"-asked"), answered = event(L"-answered");
    SetEvent(event(L"-runs"));
    WaitForSingleObject(asked, 20'000);
    SetEvent(answered);
    return 0;
}
