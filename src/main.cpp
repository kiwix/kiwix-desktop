#include <QtGlobal>
#include <QGuiApplication>

#include "kiwixapp.h"
#include "useragent.h"

#include <QCommandLineParser>
#include <QQuickWindow>
#include <iostream>
#include <sstream>
#ifdef Q_OS_WIN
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
#endif

int main(int argc, char *argv[])
{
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
    // on our behalf (book illustrations, downloads made through a Downloader)
    // are identified as Kiwix Desktop too. This has to happen before the first
    // Downloader is created, because aria2c receives the User-Agent when it is
    // launched (see kiwix/libkiwix#1364).
    shareUserAgentWithLibkiwix();

    QGuiApplication::setDesktopFileName(QStringLiteral("org.kiwix.desktop"));
    KiwixApp a(argc, argv);

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("The Kiwix Desktop is a viewer/manager of ZIM files for GNU/Linux and Microsoft Windows OSes."));
    const QCommandLineOption helpOption = parser.addHelpOption();
    parser.addPositionalArgument("zimfile", "The zim file");

    // Set version string
    std::ostringstream versions;
    a.printVersions(versions);
    a.setApplicationVersion(QString::fromStdString(versions.str()));
    const QCommandLineOption versionOption = parser.addVersionOption();

    if (!parser.parse(a.arguments())) {
        std::cerr << qPrintable(parser.errorText()) << "\n\n" << qPrintable(parser.helpText());
        return 1;
    }
    if (parser.isSet(versionOption)) {
        std::cout << qPrintable(a.applicationName()) << " " << qPrintable(a.applicationVersion()) << "\n";
        return 0;
    }
    if (parser.isSet(helpOption)) {
        std::cout << qPrintable(parser.helpText());
        return 0;
    }
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
    if (parser.isSet("help-all")) {
        parser.process(a);
    }
#endif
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
