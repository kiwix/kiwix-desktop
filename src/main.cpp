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
#if QT_VERSION >= QT_VERSION_CHECK(5, 12, 0)
  #include <QWebEngineUrlScheme>
#endif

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
    return GetFileType(handle) != FILE_TYPE_UNKNOWN;
}

void attachParentConsole()
{
    const bool stdoutRedirected = isStdHandleRedirected(STD_OUTPUT_HANDLE);
    const bool stderrRedirected = isStdHandleRedirected(STD_ERROR_HANDLE);
    if (!AttachConsole(ATTACH_PARENT_PROCESS))
        return;

    FILE* fp = nullptr;
    if (!stdoutRedirected) {
        freopen_s(&fp, "CONOUT$", "w", stdout);
        std::cout.clear();
    }
    if (!stderrRedirected) {
        freopen_s(&fp, "CONOUT$", "w", stderr);
        std::cerr.clear();
    }
}
#endif

int main(int argc, char *argv[])
{
#ifdef Q_OS_WIN
    attachParentConsole();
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
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    // High DPI Scaling is enabled by default in Qt6. This attribute no longer exists in 6.0 and later
    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
#endif
#if QT_VERSION >= QT_VERSION_CHECK(5, 12, 0)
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
#endif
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

    // Set version string
    std::ostringstream versions;
    a.printVersions(versions);
    a.setApplicationVersion(QString::fromStdString(versions.str()));
    parser.addVersionOption();

    parser.process(a);
    auto positionalArguments = parser.positionalArguments();
    if (a.isRunning()) {
        for (QString zimfile : positionalArguments) {
            a.sendMessage(zimfile);
        }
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
