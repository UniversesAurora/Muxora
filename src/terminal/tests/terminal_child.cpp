// A program for terminals to run in tests: it does what the lines it reads
// say, and answers with one line each.
#include <windows.h>

#include <cstdlib>
#include <iostream>
#include <string>

int main(int argc, char** argv)
{
    if (argc > 1 && std::string(argv[1]) == "wait") {
        Sleep(60'000);
        return 0;
    }
    std::cout << "ready" << std::endl;
    std::string line;
    while (std::getline(std::cin, line)) {
        const auto space = line.find(' ');
        const std::string command = line.substr(0, space);
        const std::string argument = space == std::string::npos ? "" : line.substr(space + 1);
        if (command == "size") {
            CONSOLE_SCREEN_BUFFER_INFO info{};
            GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info);
            std::cout << "size=" << info.srWindow.Right - info.srWindow.Left + 1 << "x"
                      << info.srWindow.Bottom - info.srWindow.Top + 1 << std::endl;
        } else if (command == "row") {
            CONSOLE_SCREEN_BUFFER_INFO info{};
            GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info);
            std::cout << "row=" << info.dwCursorPosition.Y - info.srWindow.Top << std::endl;
        } else if (command == "variable") {
            const char* value = std::getenv(argument.c_str());
            std::cout << "value=" << (value ? value : "") << std::endl;
        } else if (command == "directory") {
            char path[MAX_PATH];
            GetCurrentDirectoryA(MAX_PATH, path);
            std::cout << "directory=" << path << std::endl;
        } else if (command == "width") {
            // Wide, combined, and joined characters; the test has the same.
            const std::wstring text = L"a\u4e2de\u0301\xd83d\xdc68\u200d\xd83d\xdc69\u2764\ufe0f";
            const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
            WriteConsoleW(output, text.data(), DWORD(text.size()), nullptr, nullptr);
            CONSOLE_SCREEN_BUFFER_INFO info{};
            GetConsoleScreenBufferInfo(output, &info);
            std::cout << "\nwidth=" << info.dwCursorPosition.X << std::endl;
        } else if (command == "print") {
            for (int i = 0; i < std::atoi(argument.c_str()); ++i)
                std::cout << "line " << i << "\n";
            std::cout << "printed" << std::endl;
        } else if (command == "child" || command == "suspended") {
            // argument: the program to start and leave running, or not yet running.
            STARTUPINFOA startup{sizeof(startup)};
            PROCESS_INFORMATION started{};
            std::string commandLine = argument;
            CreateProcessA(nullptr, commandLine.data(), nullptr, nullptr, FALSE, command == "child" ? 0 : CREATE_SUSPENDED, nullptr,
                           nullptr, &startup, &started);
            std::cout << "child=" << started.dwProcessId << ";" << std::endl;
        } else if (command == "image") {
            // One pixel over three rows.
            const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
            DWORD mode = 0;
            GetConsoleMode(output, &mode);
            SetConsoleMode(output, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
            std::cout << "\x1b_Ga=T,f=24,s=1,v=1,c=3,r=3;AAAA\x1b\\\ndrawn" << std::endl;
        } else if (command == "exit") {
            return std::atoi(argument.c_str());
        } else {
            std::cout << "heard=" << line << std::endl;
        }
    }
    return 0;
}
