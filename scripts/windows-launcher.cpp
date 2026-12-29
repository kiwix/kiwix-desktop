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

#include <cwchar>
#include <string>
#include <vector>

namespace {

constexpr DWORD kMaxModulePathChars = 32768;
constexpr std::size_t kMaxCommandLineChars = 32767;

bool isRedirectedHandle(HANDLE handle)
{
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
        return false;
    }
    return GetFileType(handle) != FILE_TYPE_UNKNOWN;
}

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

std::wstring formatWindowsError(DWORD errorCode)
{
    wchar_t* buffer = nullptr;
    const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER
        | FORMAT_MESSAGE_FROM_SYSTEM
        | FORMAT_MESSAGE_IGNORE_INSERTS;
    const DWORD length = FormatMessageW(
        flags, nullptr, errorCode, 0,
        reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    std::wstring message;
    if (length > 0 && buffer != nullptr) {
        message.assign(buffer, length);
        while (!message.empty()
               && (message.back() == L'\r' || message.back() == L'\n')) {
            message.pop_back();
        }
    }
    if (buffer != nullptr) {
        LocalFree(buffer);
    }
    if (message.empty()) {
        message = L"Windows error";
    }
    message += L" (code " + std::to_wstring(errorCode) + L")";
    return message;
}

void reportError(const std::wstring& message,
                 HANDLE redirectedStderr,
                 bool consoleAttached)
{
    if (redirectedStderr != nullptr) {
        std::string utf8 = wideToUtf8(message + L"\n");
        if (!utf8.empty()) {
            DWORD written = 0;
            WriteFile(redirectedStderr, utf8.data(),
                      static_cast<DWORD>(utf8.size()), &written, nullptr);
        }
        return;
    }

    if (consoleAttached) {
        HANDLE consoleError = GetStdHandle(STD_ERROR_HANDLE);
        if (consoleError != nullptr && consoleError != INVALID_HANDLE_VALUE) {
            std::wstring line = message + L"\r\n";
            DWORD written = 0;
            if (WriteConsoleW(consoleError, line.c_str(),
                              static_cast<DWORD>(line.size()),
                              &written, nullptr)) {
                return;
            }
        }
    }

    MessageBoxW(nullptr, message.c_str(), L"Kiwix", MB_OK | MB_ICONERROR);
}

bool getModulePath(std::wstring& outPath, DWORD& outError)
{
    std::size_t capacity = MAX_PATH;
    while (capacity <= kMaxModulePathChars) {
        outPath.assign(capacity, L'\0');
        SetLastError(ERROR_SUCCESS);
        const DWORD length = GetModuleFileNameW(
            nullptr, &outPath[0], static_cast<DWORD>(capacity));
        const DWORD error = GetLastError();
        if (length == 0) {
            outError = error;
            outPath.clear();
            return false;
        }
        if (length < capacity) {
            outPath.resize(length);
            return true;
        }
        if (capacity == kMaxModulePathChars) {
            outError = ERROR_INSUFFICIENT_BUFFER;
            outPath.clear();
            return false;
        }
        capacity *= 2;
        if (capacity > kMaxModulePathChars) {
            capacity = kMaxModulePathChars;
        }
    }
    outError = ERROR_INSUFFICIENT_BUFFER;
    outPath.clear();
    return false;
}

const wchar_t* skipLauncherName(const wchar_t* commandLine)
{
    if (commandLine == nullptr || *commandLine == L'\0') {
        return commandLine;
    }

    bool inQuotes = false;
    while (*commandLine != L'\0') {
        if (*commandLine == L'"') {
            inQuotes = !inQuotes;
        } else if (!inQuotes && (*commandLine == L' ' || *commandLine == L'\t')) {
            break;
        }
        ++commandLine;
    }

    while (*commandLine == L' ' || *commandLine == L'\t') {
        ++commandLine;
    }
    return commandLine;
}

void closeIfValid(HANDLE handle)
{
    if (handle != nullptr && handle != INVALID_HANDLE_VALUE) {
        CloseHandle(handle);
    }
}

struct StdHandles {
    HANDLE input = nullptr;
    HANDLE output = nullptr;
    HANDLE error = nullptr;
    bool inputRedirected = false;
    bool outputRedirected = false;
    bool errorRedirected = false;

    bool anyRedirected() const
    {
        return inputRedirected || outputRedirected || errorRedirected;
    }
};

bool duplicateRequiredHandle(HANDLE source,
                             HANDLE& outDuplicated,
                             DWORD& outError)
{
    const HANDLE currentProcess = GetCurrentProcess();
    if (!DuplicateHandle(currentProcess, source, currentProcess, &outDuplicated,
                         0, TRUE, DUPLICATE_SAME_ACCESS)) {
        outError = GetLastError();
        outDuplicated = nullptr;
        return false;
    }
    return true;
}

bool launchWithRedirectedHandles(const std::wstring& applicationPath,
                                 std::wstring& commandLine,
                                 const StdHandles& handles,
                                 PROCESS_INFORMATION& processInfo,
                                 DWORD& outError,
                                 const wchar_t*& outFailedStep)
{
    HANDLE childStdin = nullptr;
    HANDLE childStdout = nullptr;
    HANDLE childStderr = nullptr;
    std::vector<unsigned char> attributeListBuffer;
    bool attributeListInitialized = false;

    auto cleanup = [&]() {
        if (attributeListInitialized) {
            DeleteProcThreadAttributeList(
                reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(
                    attributeListBuffer.data()));
        }
        closeIfValid(childStdin);
        closeIfValid(childStdout);
        closeIfValid(childStderr);
    };

    std::vector<HANDLE> inheritedHandles;
    if (handles.inputRedirected) {
        if (!duplicateRequiredHandle(handles.input, childStdin, outError)) {
            outFailedStep = L"duplicate redirected stdin handle";
            cleanup();
            return false;
        }
        inheritedHandles.push_back(childStdin);
    }
    if (handles.outputRedirected) {
        if (!duplicateRequiredHandle(handles.output, childStdout, outError)) {
            outFailedStep = L"duplicate redirected stdout handle";
            cleanup();
            return false;
        }
        inheritedHandles.push_back(childStdout);
    }
    if (handles.errorRedirected) {
        if (!duplicateRequiredHandle(handles.error, childStderr, outError)) {
            outFailedStep = L"duplicate redirected stderr handle";
            cleanup();
            return false;
        }
        inheritedHandles.push_back(childStderr);
    }

    SIZE_T attributeListSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeListSize);
    if (attributeListSize == 0) {
        outError = GetLastError();
        outFailedStep = L"size process thread attribute list";
        cleanup();
        return false;
    }

    attributeListBuffer.resize(attributeListSize);
    auto* attributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(
        attributeListBuffer.data());
    if (!InitializeProcThreadAttributeList(attributeList, 1, 0, &attributeListSize)) {
        outError = GetLastError();
        outFailedStep = L"initialize process thread attribute list";
        cleanup();
        return false;
    }
    attributeListInitialized = true;

    if (!UpdateProcThreadAttribute(
            attributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
            inheritedHandles.data(),
            inheritedHandles.size() * sizeof(HANDLE),
            nullptr, nullptr)) {
        outError = GetLastError();
        outFailedStep = L"configure inherited standard handle list";
        cleanup();
        return false;
    }

    STARTUPINFOEXW startupInfoEx = {};
    startupInfoEx.StartupInfo.cb = sizeof(startupInfoEx);
    startupInfoEx.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startupInfoEx.StartupInfo.hStdInput = childStdin;
    startupInfoEx.StartupInfo.hStdOutput = childStdout;
    startupInfoEx.StartupInfo.hStdError = childStderr;
    startupInfoEx.lpAttributeList = attributeList;

    const BOOL created = CreateProcessW(
        applicationPath.c_str(),
        &commandLine[0],
        nullptr,
        nullptr,
        TRUE,
        EXTENDED_STARTUPINFO_PRESENT,
        nullptr,
        nullptr,
        &startupInfoEx.StartupInfo,
        &processInfo);
    if (!created) {
        outError = GetLastError();
        outFailedStep = nullptr;
    }

    cleanup();
    return created != FALSE;
}

bool launchWithoutRedirectedHandles(const std::wstring& applicationPath,
                                    std::wstring& commandLine,
                                    PROCESS_INFORMATION& processInfo,
                                    DWORD& outError)
{
    STARTUPINFOW startupInfo = {};
    startupInfo.cb = sizeof(startupInfo);
    const BOOL created = CreateProcessW(
        applicationPath.c_str(),
        &commandLine[0],
        nullptr,
        nullptr,
        FALSE,
        0,
        nullptr,
        nullptr,
        &startupInfo,
        &processInfo);
    if (!created) {
        outError = GetLastError();
    }
    return created != FALSE;
}

} // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
    // Capture caller-provided standard handles before attaching to a console
    // so redirected stdin/stdout/stderr handles are never clobbered.
    StdHandles handles;
    handles.input = GetStdHandle(STD_INPUT_HANDLE);
    handles.output = GetStdHandle(STD_OUTPUT_HANDLE);
    handles.error = GetStdHandle(STD_ERROR_HANDLE);
    handles.inputRedirected = isRedirectedHandle(handles.input);
    handles.outputRedirected = isRedirectedHandle(handles.output);
    handles.errorRedirected = isRedirectedHandle(handles.error);
    const HANDLE redirectedStderr = handles.errorRedirected ? handles.error : nullptr;

    // Attach to the invoking terminal when present so kiwix-desktop.exe can
    // attach to this launcher's console for --help, --version, and errors.
    const bool consoleAttached = AttachConsole(ATTACH_PARENT_PROCESS) != FALSE;

    std::wstring launcherPath;
    DWORD pathError = ERROR_SUCCESS;
    if (!getModulePath(launcherPath, pathError)) {
        reportError(
            L"Could not determine the location of kiwix.exe: "
                + formatWindowsError(pathError),
            redirectedStderr, consoleAttached);
        return 1;
    }

    const std::size_t separator = launcherPath.find_last_of(L"\\/");
    if (separator == std::wstring::npos) {
        reportError(
            L"Could not determine the Kiwix application directory from path: "
                + launcherPath,
            redirectedStderr, consoleAttached);
        return 1;
    }

    const std::wstring launcherDir = launcherPath.substr(0, separator);
    const std::wstring applicationPath = launcherDir + L"\\_internal\\kiwix-desktop.exe";

    // The Windows loader searches applicationPath's directory (_internal) first
    // for kiwix-desktop.exe's DLLs, and Qt resolves plugins relative to it, so
    // we do not change the child's current working directory.
    const wchar_t* arguments = skipLauncherName(GetCommandLineW());
    std::wstring commandLine;
    commandLine.reserve(applicationPath.size() + 3 + (arguments ? std::wcslen(arguments) : 0));
    commandLine.push_back(L'"');
    commandLine.append(applicationPath);
    commandLine.push_back(L'"');
    if (arguments != nullptr && *arguments != L'\0') {
        commandLine.push_back(L' ');
        commandLine.append(arguments);
    }

    if (commandLine.size() >= kMaxCommandLineChars) {
        reportError(
            L"Cannot start Kiwix because the command line exceeds the Windows "
            L"limit of 32,767 characters.",
            redirectedStderr, consoleAttached);
        return 1;
    }

    PROCESS_INFORMATION processInfo = {};
    DWORD launchError = ERROR_SUCCESS;
    const wchar_t* failedSetupStep = nullptr;
    const bool launched = handles.anyRedirected()
        ? launchWithRedirectedHandles(applicationPath, commandLine, handles,
                                      processInfo, launchError, failedSetupStep)
        : launchWithoutRedirectedHandles(applicationPath, commandLine,
                                         processInfo, launchError);

    if (!launched) {
        std::wstring message;
        if (failedSetupStep != nullptr) {
            message = L"Failed to " + std::wstring(failedSetupStep)
                + L" while starting Kiwix:\n"
                + formatWindowsError(launchError);
        } else {
            message = L"Failed to start Kiwix at:\n"
                + applicationPath + L"\n\n"
                + formatWindowsError(launchError);
            if (applicationPath.size() >= MAX_PATH
                && (launchError == ERROR_FILE_NOT_FOUND
                    || launchError == ERROR_PATH_NOT_FOUND
                    || launchError == ERROR_FILENAME_EXCED_RANGE)) {
                message += L"\n\nThe installation path is longer than the Windows "
                           L"MAX_PATH limit (260 characters). Try extracting Kiwix "
                           L"to a shorter directory path.";
            }
        }
        reportError(message, redirectedStderr, consoleAttached);
        return 1;
    }

    CloseHandle(processInfo.hThread);
    WaitForSingleObject(processInfo.hProcess, INFINITE);

    DWORD exitCode = 1;
    GetExitCodeProcess(processInfo.hProcess, &exitCode);
    CloseHandle(processInfo.hProcess);
    return static_cast<int>(exitCode);
}
