#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif

#include <windows.h>
#include <shellapi.h>

#include <string>

namespace {

std::string wideToUtf8(const std::wstring& text)
{
    if (text.empty()) {
        return {};
    }
    const int sizeNeeded = WideCharToMultiByte(
        CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
        nullptr, 0, nullptr, nullptr);
    if (sizeNeeded <= 0) {
        return {};
    }
    std::string result(static_cast<std::size_t>(sizeNeeded), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
        &result[0], sizeNeeded, nullptr, nullptr);
    return result;
}

bool getEnvVar(const wchar_t* name, std::wstring& outValue)
{
    const DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) {
        return false;
    }
    outValue.assign(needed, L'\0');
    const DWORD written = GetEnvironmentVariableW(name, &outValue[0], needed);
    if (written == 0 || written >= needed) {
        outValue.clear();
        return false;
    }
    outValue.resize(written);
    return true;
}

bool getCurrentDir(std::wstring& outDir)
{
    const DWORD needed = GetCurrentDirectoryW(0, nullptr);
    if (needed == 0) {
        return false;
    }
    outDir.assign(needed, L'\0');
    const DWORD written = GetCurrentDirectoryW(needed, &outDir[0]);
    if (written == 0 || written >= needed) {
        outDir.clear();
        return false;
    }
    outDir.resize(written);
    return true;
}

bool writeTextToHandle(HANDLE handle, const std::wstring& text)
{
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
        return false;
    }
    const std::string utf8 = wideToUtf8(text);
    DWORD bytesWritten = 0;
    return WriteFile(
        handle, utf8.data(), static_cast<DWORD>(utf8.size()),
        &bytesWritten, nullptr) != FALSE;
}

} // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
    std::wstring stdoutText;
    if (getEnvVar(L"KIWIX_LAUNCHER_TEST_STDOUT", stdoutText)) {
        if (!writeTextToHandle(GetStdHandle(STD_OUTPUT_HANDLE), stdoutText + L"\n")) {
            return 5;
        }
    }

    std::wstring stderrText;
    if (getEnvVar(L"KIWIX_LAUNCHER_TEST_STDERR", stderrText)) {
        if (!writeTextToHandle(GetStdHandle(STD_ERROR_HANDLE), stderrText + L"\n")) {
            return 6;
        }
    }

    std::wstring outputPath;
    if (!getEnvVar(L"KIWIX_LAUNCHER_TEST_OUTPUT", outputPath)) {
        // Allow stdout/stderr-only tests without an output file.
        if (!stdoutText.empty() || !stderrText.empty()) {
            return 0;
        }
        return 2;
    }

    std::wstring currentDir;
    if (!getCurrentDir(currentDir)) {
        return 4;
    }

    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv == nullptr) {
        return 7;
    }

    std::wstring report = L"CWD=" + currentDir + L"\n";
    report += L"ARGC=" + std::to_wstring(argc) + L"\n";
    for (int i = 0; i < argc; ++i) {
        report += L"ARG[" + std::to_wstring(i) + L"]=" + argv[i] + L"\n";
    }
    LocalFree(argv);

    HANDLE output = CreateFileW(
        outputPath.c_str(), GENERIC_WRITE, 0, nullptr,
        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (output == INVALID_HANDLE_VALUE) {
        return 3;
    }

    const bool ok = writeTextToHandle(output, report);
    CloseHandle(output);
    return ok ? 0 : 8;
}
