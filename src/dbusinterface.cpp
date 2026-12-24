/*
 * SPDX-FileCopyrightText: 2015 Ashish Bansal <bansal.ashish096@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "dbusinterface.h"
#include "dolphin_generalsettings.h"
#include "global.h"

#include <KConfig>
#include <KConfigGroup>
#include <KPropertiesDialog>
#include <KWindowSystem>

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QStandardPaths>

DBusInterface::DBusInterface()
    : QObject()
{
    QDBusConnection::sessionBus().registerObject(QStringLiteral("/org/freedesktop/FileManager1"),
                                                 this,
                                                 QDBusConnection::ExportScriptableContents | QDBusConnection::ExportAdaptors);
    // Orca only answers "Show in folder" when it is the file manager the user chose.
    if (isChosenFileManager()) {
        registerFileManager();
    }
}

void DBusInterface::registerFileManager()
{
    QDBusConnectionInterface *sessionInterface = QDBusConnection::sessionBus().interface();
    if (sessionInterface) {
        sessionInterface->registerService(QStringLiteral("org.freedesktop.FileManager1"), QDBusConnectionInterface::QueueService);
    }
}

bool DBusInterface::isChosenFileManager()
{
    for (const QString &name : {QStringLiteral("kde-mimeapps.list"), QStringLiteral("mimeapps.list")}) {
        const KConfig list(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QLatin1Char('/') + name, KConfig::SimpleConfig);
        const QStringList apps = list.group(QStringLiteral("Default Applications")).readXdgListEntry("inode/directory");
        if (!apps.isEmpty()) {
            return apps.first() == QLatin1String("io.github.mrargparse.orca.desktop");
        }
    }
    return false;
}

void DBusInterface::ShowFolders(const QStringList &uriList, const QString &startUpId)
{
    const QList<QUrl> urls = Dolphin::validateUris(uriList);
    if (urls.isEmpty()) {
        return;
    }
    const auto serviceName = isDaemon() ? QString() : QStringLiteral("io.github.mrargparse.orca-files-%1").arg(QCoreApplication::applicationPid());
    if (!Dolphin::attachToExistingInstance(urls, false, GeneralSettings::splitView(), serviceName, startUpId)) {
        Dolphin::openNewWindow(urls);
    }
}

void DBusInterface::ShowItems(const QStringList &uriList, const QString &startUpId)
{
    const QList<QUrl> urls = Dolphin::validateUris(uriList);
    if (urls.isEmpty()) {
        return;
    }
    const auto serviceName = isDaemon() ? QString() : QStringLiteral("io.github.mrargparse.orca-files-%1").arg(QCoreApplication::applicationPid());
    if (!Dolphin::attachToExistingInstance(urls, true, GeneralSettings::splitView(), serviceName, startUpId)) {
        Dolphin::openNewWindow(urls, nullptr, Dolphin::OpenNewWindowFlag::Select);
    };
}

void DBusInterface::ShowItemProperties(const QStringList &uriList, const QString &startUpId)
{
    const QList<QUrl> urls = Dolphin::validateUris(uriList);
    if (!urls.isEmpty()) {
        KWindowSystem::setCurrentXdgActivationToken(startUpId);
        KPropertiesDialog::showDialog(urls);
    }
}

void DBusInterface::SortOrderForUrl(const QString &url, QString &role, QString &order)
{
    QUrl qurl(url);
    auto sort = Dolphin::sortOrderForUrl(qurl);
    role = sort.first;
    if (sort.second == Qt::AscendingOrder) {
        order = QStringLiteral("ascending");
    } else {
        order = QStringLiteral("descending");
    }
}

void DBusInterface::setAsDaemon()
{
    m_isDaemon = true;
    registerFileManager(); // started for "Show in folder"
}

bool DBusInterface::isDaemon() const
{
    return m_isDaemon;
}

#include "moc_dbusinterface.cpp"
