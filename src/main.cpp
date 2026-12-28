/*
 * SPDX-FileCopyrightText: 2006 Peter Penz <peter.penz19@gmail.com>
 * SPDX-FileCopyrightText: 2006 Stefan Monov <logixoul@gmail.com>
 * SPDX-FileCopyrightText: 2015 Mathieu Tarral <mathieu.tarral@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "admin/workerintegration.h"
#include "config-dolphin.h"
#include "dbusinterface.h"
#include "dolphin_generalsettings.h"
#include "dolphin_version.h"
#include "dolphindebug.h"
#include "dolphinmainwindow.h"
#include "dolphinmainwindowinterface.h"
#include "global.h"
#include "layouts/layouts.h"
#include "search/instant/instantsearch.h"
#include "transfers/transfermanager.h"
#include <KAboutData>
#include <KConfigGui>
#include <KDBusService>
#include <KIO/PreviewJob>
#include <KIconTheme>
#include <KLocalizedString>
#include <KWindowSystem>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QProcess>
#include <QStandardPaths>

#define HAVE_STYLE_MANAGER __has_include(<KStyleManager>)
#if HAVE_STYLE_MANAGER
#include <KStyleManager>
#endif

#include <QApplication>
#include <QCommandLineParser>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QSessionManager>
#include <QTimer>

#if HAVE_X11
#include <private/qtx11extras_p.h>
#endif

#ifndef Q_OS_WIN
#include <unistd.h>
#endif
#include <iostream>

#ifdef Q_OS_MACOS
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QPointer>

// macOS sends "open folder" and "reveal file" requests as Apple Events, which Qt delivers as QFileOpenEvent.
class FileOpenEventFilter : public QObject
{
public:
    explicit FileOpenEventFilter(DolphinMainWindow *window)
        : m_window(window)
    {
    }

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() != QEvent::FileOpen || !m_window) {
            return QObject::eventFilter(watched, event);
        }
        const QUrl url = static_cast<QFileOpenEvent *>(event)->url();
        if (QFileInfo(url.toLocalFile()).isDir()) {
            m_window->openDirectories({url}, false);
        } else {
            m_window->openFiles({url}, false);
        }
        m_window->show();
        m_window->raise();
        m_window->QWidget::activateWindow(); // DolphinMainWindow::activateWindow(token) hides this overload
        return true;
    }

private:
    QPointer<DolphinMainWindow> m_window;
};
#endif

constexpr auto dolphinTranslationDomain{"dolphin"};

/** Copies a file, or a folder and what is in it, unless there is one already. */
static void copyMissing(const QString &from, const QString &to)
{
    if (QFileInfo(from).isDir()) {
        const auto names = QDir(from).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
        for (const QString &name : names) {
            copyMissing(from + QLatin1Char('/') + name, to + QLatin1Char('/') + name);
        }
    } else if (QFileInfo::exists(from) && !QFileInfo::exists(to)) {
        QDir().mkpath(QFileInfo(to).absolutePath());
        QFile::copy(from, to);
    }
}

/** Asked once, the first time Orca starts for a user who has used Dolphin. */
static void offerDolphinSettings()
{
    const QString config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    const QString data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    const QString state = QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation);
    const QString asked = data + QLatin1String("/orca-files/settings-import");
    if (QFileInfo::exists(asked) || QFileInfo::exists(config + QLatin1String("/orca-filesrc"))) {
        return;
    }

    const std::pair<QString, QString> files[] = {
        {config + QLatin1String("/dolphinrc"), config + QLatin1String("/orca-filesrc")},
        {state + QLatin1String("/dolphinstaterc"), state + QLatin1String("/orca-filesstaterc")},
        {data + QLatin1String("/dolphin/view_properties"), data + QLatin1String("/orca-files/view_properties")},
        {data + QLatin1String("/kxmlgui5/dolphin/dolphinui.rc"), data + QLatin1String("/kxmlgui5/orca-files/orca-filesui.rc")},
        // tabs and folder labels of the patched Dolphin that came before Orca
        {config + QLatin1String("/dolphin-patched/viewtabs.ini"), config + QLatin1String("/orca-files/viewtabs.ini")},
        {data + QLatin1String("/dolphin-patched/folder-labels.json"), data + QLatin1String("/orca-files/folder-labels.json")},
    };
    const bool any = std::any_of(std::begin(files), std::end(files), [](const auto &file) {
        return QFileInfo::exists(file.first);
    });

    if (any
        && QMessageBox::question(nullptr,
                                 QStringLiteral("Orca"),
                                 QStringLiteral("Copy your Dolphin settings to Orca?\n\n"
                                                "This includes view settings, tabs and folder labels. "
                                                "Dolphin's own settings stay as they are."),
                                 QMessageBox::Yes | QMessageBox::No,
                                 QMessageBox::Yes)
            == QMessageBox::Yes) {
        for (const auto &[from, to] : files) {
            copyMissing(from, to);
        }
        // The application's settings may have been looked at already.
        KSharedConfig::openConfig()->reparseConfiguration();
        KSharedConfig::openConfig(QStringLiteral("orca-filesrc"))->reparseConfiguration();
    }

    QDir().mkpath(data + QLatin1String("/orca-files"));
    QFile marker(asked);
    if (!marker.open(QIODevice::WriteOnly)) {
        qWarning("Orca: could not write %s", qPrintable(asked));
    }
}

int main(int argc, char **argv)
{
#ifndef Q_OS_WIN
    // Prohibit using sudo or kdesu (but allow using the root user directly)
    if (getuid() == 0 && (!qEnvironmentVariableIsEmpty("SUDO_USER") || !qEnvironmentVariableIsEmpty("KDESU_USER"))) {
        QCoreApplication app(argc, argv); // Needed for the xi18ndc() call below.
        std::cout << qPrintable(
            xi18ndc(dolphinTranslationDomain,
                    "@info:shell %1 is a terminal command",
                    "Running <application>Orca</application> with <command>sudo</command> is discouraged. Please run <icode>%1</icode> instead.",
                    QStringLiteral("orca-files --sudo")))
                  << '\n';
        // We could perform a privilege de-escalation here and continue as normal. It is a bit safer though to simply let the user restart without sudo.
        return EXIT_FAILURE;
    }
#endif

    /**
     * trigger initialisation of proper icon theme
     */
    KIconTheme::initTheme();

    QApplication app(argc, argv);
    // Orca's own plugins, among them some right-click menu entries. Ahead of the system's.
    QCoreApplication::addLibraryPath(QStringLiteral(ORCA_PLUGIN_DIR));
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral("io.github.mrargparse.orca"), app.windowIcon()));
    // Copies and moves get Orca's own window and queue
    TransferManager::install();

#if HAVE_STYLE_MANAGER
    /**
     * trigger initialisation of proper application style
     */
    KStyleManager::initStyle();
#else
    /**
     * For Windows and macOS: use Breeze if available
     * Of all tested styles that works the best for us
     */
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    QApplication::setStyle(QStringLiteral("breeze"));
#endif
#endif

    KLocalizedString::setApplicationDomain(dolphinTranslationDomain);
    // Orca's own copy of the translations sits next to it, not among the system's.
    KLocalizedString::addDomainLocaleDir(dolphinTranslationDomain, QCoreApplication::applicationDirPath() + QStringLiteral("/../share/locale"));

    KAboutData aboutData(
        QStringLiteral("orca-files"), QStringLiteral("Orca"),
        QStringLiteral(DOLPHIN_VERSION_STRING " beta"),
        i18nc("@info", "A Dolphin fork, re-imagined with an extended set of "
                       "features and higher levels of customization"),
        KAboutLicense::GPL,
        i18nc("@info:credit", "© 2006–%1 The Dolphin Developers",
              QStringLiteral(
                  "2026")), // years term not localized, pass as string, not int
        i18nc("@info", "Orca is a fork of Dolphin, KDE's file manager. It is "
                       "not affiliated with KDE. It is still in beta."));
    aboutData.setHomepage(QStringLiteral("https://github.com/MrArgparse/orca"));
    aboutData.setBugAddress("https://github.com/MrArgparse/orca"); // or the dialog points to KDE's
                                                                   // tracker
    aboutData.setOrganizationDomain("mrargparse.github.io");
    aboutData.setDesktopFileName(QStringLiteral("io.github.mrargparse.orca"));
    aboutData.addAuthor(QStringLiteral("Mr. Argparse"), i18nc("@info:credit", "Developer of Orca"));
    aboutData.addAuthor(i18nc("@info:credit", "Felix Ernst"), i18nc("@info:credit", "Maintainer (since 2021) and developer"));
    aboutData.addAuthor(i18nc("@info:credit", "Méven Car"), i18nc("@info:credit", "Maintainer (since 2021) and developer (since 2019)"));
    aboutData.addAuthor(i18nc("@info:credit", "Elvis Angelaccio"), i18nc("@info:credit", "Maintainer (2018–2021) and developer"));
    aboutData.addAuthor(i18nc("@info:credit", "Emmanuel Pescosta"), i18nc("@info:credit", "Maintainer (2014–2018) and developer"));
    aboutData.addAuthor(i18nc("@info:credit", "Frank Reininghaus"), i18nc("@info:credit", "Maintainer (2012–2014) and developer"));
    aboutData.addAuthor(i18nc("@info:credit", "Peter Penz"), i18nc("@info:credit", "Maintainer and developer (2006–2012)"));
    aboutData.addAuthor(i18nc("@info:credit", "Sebastian Trüg"), i18nc("@info:credit", "Developer"));
    aboutData.addAuthor(i18nc("@info:credit", "David Faure"), i18nc("@info:credit", "Developer"));
    aboutData.addAuthor(i18nc("@info:credit", "Aaron J. Seigo"), i18nc("@info:credit", "Developer"));
    aboutData.addAuthor(i18nc("@info:credit", "Rafael Fernández López"), i18nc("@info:credit", "Developer"));
    aboutData.addAuthor(i18nc("@info:credit", "Kevin Ottens"), i18nc("@info:credit", "Developer"));
    aboutData.addAuthor(i18nc("@info:credit", "Holger Freyther"), i18nc("@info:credit", "Developer"));
    aboutData.addAuthor(i18nc("@info:credit", "Max Blazejak"), i18nc("@info:credit", "Developer"));
    aboutData.addAuthor(i18nc("@info:credit", "Michael Austin"), i18nc("@info:credit", "Documentation"));
    aboutData.addAuthor(i18nc("@info:credit", "Yuma Kakei"), i18nc("@info:credit", "Documentation"));

    KAboutData::setApplicationData(aboutData);

    QCommandLineParser parser;
    aboutData.setupCommandLine(&parser);

    // command line options
    parser.addOption(QCommandLineOption(QStringList() << QStringLiteral("select"),
                                        i18nc("@info:shell",
                                              "The files and folders passed as arguments "
                                              "will be selected.")));
    parser.addOption(QCommandLineOption(QStringList() << QStringLiteral("split"), i18nc("@info:shell", "Orca will get started with a split view.")));
    parser.addOption(QCommandLineOption(QStringList() << QStringLiteral("new-window"), i18nc("@info:shell", "Orca will explicitly open in a new window.")));
    parser.addOption(
        QCommandLineOption(QStringList() << QStringLiteral("sudo") << QStringLiteral("admin"), i18nc("@info:shell", "Set up Orca for administrative tasks.")));
    parser.addOption(
        QCommandLineOption(QStringList() << QStringLiteral("daemon"), i18nc("@info:shell", "Start Orca Daemon (only required for DBus Interface).")));
#ifdef BUILD_TESTING
    {
        QCommandLineOption selfTestOption(QStringLiteral("self-test"));
        parser.addOption(selfTestOption);
    }
#endif
    parser.addOption(QCommandLineOption(QStringLiteral("layout"), i18nc("@info:shell", "Open a window with a saved layout."), QStringLiteral("id")));
    parser.addPositionalArgument(QStringLiteral("+[Url]"), i18nc("@info:shell", "Document to open"));

    parser.process(app);
    aboutData.processCommandLine(&parser);

    // Before anything reads the settings.
    if (!parser.isSet(QStringLiteral("daemon"))) {
        offerDolphinSettings();
    }
    // Catch up if the default file manager changed while nothing was watching.
    QProcess::startDetached(QStringLiteral("orca-default-sync"), {});

    const bool splitView = parser.isSet(QStringLiteral("split")) || GeneralSettings::splitView();
    const bool openFiles = parser.isSet(QStringLiteral("select"));
    const bool adminWorkerInfoWanted = parser.isSet(QStringLiteral("sudo")) || parser.isSet(QStringLiteral("admin"));
    const QStringList args = parser.positionalArguments();
    QList<QUrl> urls = Dolphin::validateUris(args);
    // We later mutate urls, so we need to store if it was empty originally
    const bool startedWithURLs = !urls.isEmpty();

    if (adminWorkerInfoWanted || std::any_of(urls.cbegin(), urls.cend(), [](const QUrl &url) {
            return url.scheme() == QStringLiteral("admin");
        })) {
        Admin::guideUserTowardsInstallingAdminWorker();
    }

    if (parser.isSet(QStringLiteral("daemon"))) {
        // Prevent KApplicationLauncherJob from cause the application to quit on job finish.
        QCoreApplication::setQuitLockEnabled(false);

        // Disable session management for the daemonized version
        // See https://bugs.kde.org/show_bug.cgi?id=417219
        auto disableSessionManagement = [](QSessionManager &sm) {
            sm.setRestartHint(QSessionManager::RestartNever);
        };
        QObject::connect(&app, &QGuiApplication::commitDataRequest, disableSessionManagement);
        QObject::connect(&app, &QGuiApplication::saveStateRequest, disableSessionManagement);

#ifdef FLATPAK
        KDBusService dolphinDBusService(KDBusService::NoExitOnFailure);
#else
        KDBusService dolphinDBusService;
#endif
        DBusInterface interface;
        interface.setAsDaemon();
        return app.exec();
    }

    if (!parser.isSet(QStringLiteral("new-window"))) {
        QString token;
        if (KWindowSystem::isPlatformWayland()) {
            token = qEnvironmentVariable("XDG_ACTIVATION_TOKEN");
        } else if (KWindowSystem::isPlatformX11()) {
#if HAVE_X11
            token = QX11Info::nextStartupId();
#endif
        }

        // Started with nothing to open while a window waits in the tray: bring that one back
        if (urls.isEmpty() && !app.isSessionRestored()) {
            const auto instances = Dolphin::dolphinGuiInstances(QString());
            for (const auto &instance : instances) {
                auto inTray = instance.first->isInTray();
                inTray.waitForFinished();
                if (!inTray.isError() && inTray.value()) {
                    instance.first->activateWindow(token).waitForFinished();
                    return 0;
                }
            }
        }

        if (Dolphin::attachToExistingInstance(urls, openFiles, splitView, QString(), token)) {
            // Successfully attached to existing instance of Dolphin
            return 0;
        }
    }

    if (!startedWithURLs) {
        // We need at least one URL to open Dolphin
        urls.append(Dolphin::homeUrl());
    }

    if (splitView && urls.size() < 2) {
        // Split view does only make sense if we have at least 2 URLs
        urls.append(urls.last());
    }

    DolphinMainWindow *mainWindow = new DolphinMainWindow();

    if (openFiles) {
        mainWindow->openFiles(urls, splitView);
    } else {
        mainWindow->openDirectories(urls, splitView);
    }

    mainWindow->show();

    // Allow starting Dolphin on a system that is not running DBus:
    KDBusService::StartupOptions serviceOptions = KDBusService::Multiple;
    if (!QDBusConnection::sessionBus().isConnected()) {
        serviceOptions |= KDBusService::NoExitOnFailure;
    }
    KDBusService dolphinDBusService(serviceOptions);

    // The file lists for the name search are kept while Orca runs
    Search::Instant::start();
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, &Search::Instant::stop);
    DBusInterface interface;

    if (!app.isSessionRestored()) {
        KConfigGui::setSessionConfig(QStringLiteral("orca-files"), QStringLiteral("orca-files"));
    }

    // Only restore session if:
    // 1. Not explicitly opening a new instance
    // 2. The "remember state" setting is enabled or session restoration after
    //    reboot is in use
    // 3. This is the first instance or restoring multiple instances with
    //    session restoration after reboot enabled
    // 4. There is a session available to restore
    if (app.isSessionRestored() || (!parser.isSet(QStringLiteral("new-window")) && GeneralSettings::rememberOpenedTabs())) {
        // Get saved state data for the last-closed Dolphin instance
        const QString serviceName = QStringLiteral("io.github.mrargparse.orca-files-%1").arg(QCoreApplication::applicationPid());
        const auto instancesCount = Dolphin::dolphinGuiInstances(serviceName).size();
        if (instancesCount == 1 || (app.isSessionRestored() && instancesCount > 0)) {
            const QString className = KXmlGuiWindow::classNameOfToplevel(1);
            if (className == QLatin1String("DolphinMainWindow")) {
                mainWindow->restore(1);
                // If the user passed any URLs to Dolphin, open those in the
                // window after session-restoring it
                if (startedWithURLs) {
                    if (openFiles) {
                        mainWindow->openFiles(urls, splitView);
                    } else {
                        mainWindow->openDirectories(urls, splitView);
                    }
                }
            } else {
                qCWarning(DolphinDebug) << "Unknown class " << className << " in session saved data!";
            }
        }
    } else if (splitView) {
        // if split mode is set by default and we do not restore last session view
        // we need to call it to properly activate dolphin view
        if (openFiles) {
            mainWindow->openFiles(urls, splitView);
        } else {
            mainWindow->openDirectories(urls, splitView);
        }
    }

    mainWindow->setSessionAutoSaveEnabled(GeneralSettings::rememberOpenedTabs());

    if (parser.isSet(QStringLiteral("layout"))) {
        const Layout layout = Layout::find(parser.value(QStringLiteral("layout")));
        if (!layout.id.isEmpty()) {
            mainWindow->applyLayout(layout);
        }
    } else if (!app.isSessionRestored() && !startedWithURLs && !parser.isSet(QStringLiteral("new-window")) && !GeneralSettings::rememberOpenedTabs()
               && Layout::openAtStartup()) {
        const QString serviceName = QStringLiteral("io.github.mrargparse.orca-files-%1").arg(QCoreApplication::applicationPid());
        const Layout layout = Layout::find(Layout::defaultId());
        if (!layout.id.isEmpty() && Dolphin::dolphinGuiInstances(serviceName).size() <= 1) {
            mainWindow->applyLayout(layout);
        }
    }

#ifdef Q_OS_MACOS
    app.installEventFilter(new FileOpenEventFilter(mainWindow));
#endif

    if (adminWorkerInfoWanted) {
        Admin::guideUserTowardsUsingAdminWorker();
    }

#ifdef BUILD_TESTING
    if (parser.isSet(QStringLiteral("self-test"))) {
        QTimer::singleShot(std::chrono::milliseconds(500), &app, &QCoreApplication::quit);
    }
#endif

    return app.exec(); // krazy:exclude=crash;
}
