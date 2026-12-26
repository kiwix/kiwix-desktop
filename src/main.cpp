#include <QtGlobal>
#include <QGuiApplication>

#include "kiwixapp.h"
#include "useragent.h"

#include <QCommandLineParser>
#include <QQuickWindow>
#include <iostream>
#include <sstream>
#ifdef Q_OS_WIN
    #include <cstdio>
    #include <kiwix/tools.h>
    #include <windows.h>
#endif
#ifdef Q_OS_LINUX
    constexpr int LINUX_FD_SOFTLIMIT = 1024;
    constexpr int LINUX_FD_HARDLIMIT = 4096;
    #include <sys/resource.h>
#endif
#include <QWebEngineUrlScheme>

#ifdef Q_OS_WIN
bool wasAppStartedFromARemoteDrive()
{
    const std::string exePath = kiwix::getExecutablePath();

    // Usual mounting point for Windows Network Drives
    if ( exePath.substr(0, 2) == "\\\\" )
        return true;

    // Support macOS Parallels shared folders.
    // See https://kb.parallels.com/130138
    if ( exePath.substr(0, 7) == "C:\\Mac\\" )
        return true;

    // Last chance to identify as remote drive
    return GetDriveTypeA(exePath.substr(0, 3).c_str()) == DRIVE_REMOTE;
}

bool isStdHandleRedirected(DWORD stdHandleId)
{
    const HANDLE handle = GetStdHandle(stdHandleId);
    if (!handle || handle == INVALID_HANDLE_VALUE)
        return false;
    // A Windows GUI-subsystem process starts with unbound standard handles
    // unless the caller redirected them (e.g. to a file, pipe, or device),
    // so any valid handle with a known file type is already redirected.
    return GetFileType(handle) != FILE_TYPE_UNKNOWN;
}

bool attachParentConsole(bool stdoutRedirected, bool stderrRedirected)
{
    if (!AttachConsole(ATTACH_PARENT_PROCESS))
        return false;

    if (!stdoutRedirected) {
        FILE* out = nullptr;
        if (freopen_s(&out, "CONOUT$", "w", stdout) == 0)
            std::cout.clear();
        else
            OutputDebugStringA("kiwix-desktop: failed to reopen stdout to CONOUT$\n");
    }
    if (!stderrRedirected) {
        FILE* err = nullptr;
        if (freopen_s(&err, "CONOUT$", "w", stderr) == 0)
            std::cerr.clear();
        else
            OutputDebugStringA("kiwix-desktop: failed to reopen stderr to CONOUT$\n");
    }
    return true;
}

void detachParentConsole(bool stdoutRedirected, bool stderrRedirected)
{
    // The streams reopened by attachParentConsole() hold handles to the console,
    // which would keep the terminal window open after the user closes it.
    if (!stdoutRedirected) {
        FILE* out = nullptr;
        freopen_s(&out, "NUL", "w", stdout);
    }
    if (!stderrRedirected) {
        FILE* err = nullptr;
        freopen_s(&err, "NUL", "w", stderr);
    }
    FreeConsole();
}
#endif

int main(int argc, char *argv[])
{
#ifdef Q_OS_WIN
    // Must be checked before attaching, which sets the standard handles.
    const bool stdoutRedirected = isStdHandleRedirected(STD_OUTPUT_HANDLE);
    const bool stderrRedirected = isStdHandleRedirected(STD_ERROR_HANDLE);
    const bool parentConsoleAttached = attachParentConsole(stdoutRedirected, stderrRedirected);
#endif
    qputenv("QT_ACCESSIBILITY", QByteArray("1"));
#ifdef Q_OS_LINUX
    qputenv("QT_LINUX_ACCESSIBILITY_ALWAYS_ON", QByteArray("1"));
#endif

#ifdef Q_OS_WIN
    const bool appWasStartedFromARemoteDrive = wasAppStartedFromARemoteDrive();
    if ( appWasStartedFromARemoteDrive ) {
	// This has to be done early before the qtwebengine dll is loaded.
	// We notify the user about the implications and ask for confirmation
	// a little later (see closer to the bottom of this function).
	qputenv("QTWEBENGINE_CHROMIUM_FLAGS", QByteArray("--no-sandbox"));
    }
#endif
#ifdef Q_OS_LINUX
    rlimit limits;
    if(getrlimit(RLIMIT_NOFILE, &limits) != -1)
    {
        /* Check for one of the primary causes of 'Too many open files' */
        if(limits.rlim_cur < LINUX_FD_SOFTLIMIT)
            qWarning("WARNING: Kiwix expected a minimum file descriptor soft-limit of %d, you have %d, Kiwix might not work properly. Set another user limit with ulimit.", LINUX_FD_SOFTLIMIT, static_cast<int>(limits.rlim_cur));
        if(limits.rlim_max < LINUX_FD_HARDLIMIT)
            qWarning("WARNING: Kiwix expected a minimum file descriptor hard-limit of %d, you have %d, Kiwix might not work properly. Set another user limit with ulimit.", LINUX_FD_HARDLIMIT, static_cast<int>(limits.rlim_max));
    }
#endif

    QByteArray chromiumFlags = qgetenv("QTWEBENGINE_CHROMIUM_FLAGS");
    if (!chromiumFlags.contains("--force-renderer-accessibility")) {
        if (!chromiumFlags.isEmpty()) {
            chromiumFlags.append(' ');
        }
        chromiumFlags.append("--force-renderer-accessibility");
        qputenv("QTWEBENGINE_CHROMIUM_FLAGS", chromiumFlags);
    }

    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
    QWebEngineUrlScheme scheme("zim");
    scheme.setSyntax(QWebEngineUrlScheme::Syntax::Host);
    QWebEngineUrlScheme::Flags schemeFlags =
        QWebEngineUrlScheme::SecureScheme
      | QWebEngineUrlScheme::LocalAccessAllowed
      | QWebEngineUrlScheme::CorsEnabled;
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    // Needed so the Fetch API / XHR can load zim:// resources (issue #1476).
    // FetchApiAllowed was introduced in Qt 6.6.
    schemeFlags |= QWebEngineUrlScheme::FetchApiAllowed;
#endif
    scheme.setFlags(schemeFlags);
    QWebEngineUrlScheme::registerScheme(scheme);
    // Share the desktop User-Agent with libkiwix so that the requests it makes
    // on our behalf (e.g. book illustrations) are identified as Kiwix Desktop
    // too.
    shareUserAgentWithLibkiwix();

    QGuiApplication::setDesktopFileName(QStringLiteral("org.kiwix.desktop"));
    KiwixApp a(argc, argv);

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("The Kiwix Desktop is a viewer/manager of ZIM files for GNU/Linux and Microsoft Windows OSes."));
    parser.addHelpOption();
    parser.addPositionalArgument("zimfile", "The zim file");

    QCommandLineOption logLevelOption("log-level", "Enable logging up-to the given level <level>", "level");
    QCommandLineOption logFileOption("logfile", "Write logs to a file located at <path> as well as stdout", "path");
    parser.addOption(logLevelOption);
    parser.addOption(logFileOption);

    // Set version string
    std::ostringstream versions;
    a.printVersions(versions);
    a.setApplicationVersion(QString::fromStdString(versions.str()));
    parser.addVersionOption();

    parser.process(a);

    //  Configure application logger
    Log::Level log_level = Log::Level::ERROR;
    std::string logfile = "";

    if(parser.isSet(logLevelOption))
        log_level = static_cast<Log::Level>(parser.value(logLevelOption).toInt());

    if(parser.isSet(logFileOption))
        logfile = parser.value(logFileOption).toStdString();
    
    logger = new Log(log_level, logfile);

    auto positionalArguments = parser.positionalArguments();

#ifdef Q_OS_WIN
    if (parentConsoleAttached) {
        // The parent console was only needed for --help/--version/parse errors,
        // which exit inside process(). Detach so closing the terminal or pressing
        // Ctrl+C does not kill the GUI app and Qt logs do not pollute the prompt.
        // Note: Qt 6 decides its logging target once on first log, so subsequent
        // log lines may be discarded rather than routed to OutputDebugString.
        detachParentConsole(stdoutRedirected, stderrRedirected);
    }
#endif

    if (a.isRunning()) {
#ifdef Q_OS_WIN
        // Only the application just started by the user (i.e. this one) can
        // let the running instance bring its window to the foreground.
        AllowSetForegroundWindow(ASFW_ANY);
#endif
        a.openInRunningInstance(positionalArguments);
        return 0;
    }
    a.init();
#ifdef Q_OS_WIN
    if ( appWasStartedFromARemoteDrive ) {
        int result = QMessageBox::question(nullptr, gt("about-kiwix-desktop-title"), gt("disable-sandbox"), QMessageBox::Yes | QMessageBox::No);
        if (result == QMessageBox::No) return 0;
    }
#endif

    /* Restore Tabs before directory monitoring to ensure we know what tabs user had. */
    a.restoreTabs();
    a.setupDirectoryMonitoring();

    for (QString zimfile : positionalArguments) {
        a.openZimFile(zimfile);
    }
    return a.exec();
}
