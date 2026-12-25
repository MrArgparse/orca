/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "instantsearch.h"

#include "protocol.h"

#include <KConfigGroup>
#include <KSharedConfig>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QStandardPaths>

#include <memory>

namespace
{
std::unique_ptr<Search::IndexService> s_service;

KConfigGroup configGroup()
{
    return KSharedConfig::openConfig()->group(QStringLiteral("InstantSearch"));
}

std::vector<std::string> encode(const QStringList &list)
{
    std::vector<std::string> result;
    for (const QString &item : list) {
        result.push_back(QFile::encodeName(item).toStdString());
    }
    return result;
}

void apply()
{
    if (!s_service) {
        return;
    }
    const auto folders = Search::Instant::folders();
    s_service->configure({folders.begin(), folders.end()}, encode(Search::Instant::excludes()));
}
} // namespace

void Search::Instant::start()
{
    const QString cache = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/orca-files/index");
    QDir().mkpath(cache);
    QFile::setPermissions(cache, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);

    QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    const QString socket = runtime + QStringLiteral("/orca-files-search-%1").arg(QCoreApplication::applicationPid());

    s_service = std::make_unique<IndexService>(QFile::encodeName(cache).toStdString(), QFile::encodeName(QDir::homePath()).toStdString());
    if (s_service->listen(QFile::encodeName(socket).toStdString())) {
        qputenv(Search::Protocol::SocketVariable,
                QFile::encodeName(socket)); // Handed on to the search worker
    }
    apply();
}

void Search::Instant::stop()
{
    s_service.reset();
}

QList<Search::IndexService::Folder> Search::Instant::folders()
{
    const KConfigGroup group = configGroup();
    QList<IndexService::Folder> result;
    for (int i = 0; i < group.readEntry("FolderCount", 0); ++i) {
        const KConfigGroup entry = group.group(QStringLiteral("Folder%1").arg(i));
        IndexService::Folder folder;
        folder.path = QFile::encodeName(entry.readPathEntry("Path", QString())).toStdString();
        folder.active = entry.readEntry("Active", true);
        folder.monitor = entry.readEntry("Monitor", true);
        folder.scanOnStart = entry.readEntry("ScanOnStart", false);
        folder.oneFileSystem = entry.readEntry("OneFileSystem", false);
        folder.rescanMinutes = entry.readEntry("RescanMinutes", 0);
        if (!folder.path.empty()) {
            result.append(folder);
        }
    }
    return result;
}

QStringList Search::Instant::excludes()
{
    return configGroup().readEntry("Excludes", QStringList());
}

unsigned Search::Instant::matchOptions()
{
    return configGroup().readEntry("MatchOptions", 0u);
}

void Search::Instant::setMatchOptions(unsigned options)
{
    KConfigGroup group = configGroup();
    group.writeEntry("MatchOptions", options);
    group.sync();
}

void Search::Instant::save(const QList<IndexService::Folder> &folders, const QStringList &excludes)
{
    KConfigGroup group = configGroup();
    const unsigned options = matchOptions();
    group.deleteGroup();
    group.writeEntry("MatchOptions", options);
    group.writeEntry("FolderCount", folders.size());
    group.writeEntry("Excludes", excludes);
    for (int i = 0; i < folders.size(); ++i) {
        const IndexService::Folder &folder = folders[i];
        KConfigGroup entry = group.group(QStringLiteral("Folder%1").arg(i));
        entry.writePathEntry("Path", QFile::decodeName(folder.path.c_str()));
        entry.writeEntry("Active", folder.active);
        entry.writeEntry("Monitor", folder.monitor);
        entry.writeEntry("ScanOnStart", folder.scanOnStart);
        entry.writeEntry("OneFileSystem", folder.oneFileSystem);
        entry.writeEntry("RescanMinutes", folder.rescanMinutes);
    }
    group.sync();
    apply();
}

bool Search::Instant::covers(const QUrl &url)
{
    if (!url.isEmpty() && !url.isLocalFile()) {
        return false;
    }
    return s_service && s_service->covers(url.isEmpty() ? std::string() : QFile::encodeName(url.toLocalFile()).toStdString());
}

void Search::Instant::prepare(const QUrl &url)
{
    if (s_service && url.isLocalFile()) {
        s_service->prepare(QFile::encodeName(url.toLocalFile()).toStdString());
    }
}

void Search::Instant::rescan(const QString &path)
{
    if (s_service) {
        s_service->rescan(QFile::encodeName(path).toStdString());
    }
}

qlonglong Search::Instant::count(const QString &path)
{
    return s_service ? s_service->count(QFile::encodeName(path).toStdString()) : -1;
}

Search::IndexService::Status Search::Instant::status(const QString &path)
{
    return s_service ? s_service->status(QFile::encodeName(path).toStdString()) : IndexService::Status{};
}

void Search::Instant::cancelScan(const QString &path)
{
    if (s_service) {
        s_service->cancelScan(QFile::encodeName(path).toStdString());
    }
}
