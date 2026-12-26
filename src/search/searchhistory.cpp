/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "searchhistory.h"

#include "dolphin_searchsettings.h"

#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QStandardPaths>

namespace
{
QString fileName()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/orca-files/search-history");
}

void write(const QStringList &entries)
{
    QDir().mkpath(QFileInfo(fileName()).absolutePath());
    QSaveFile file(fileName());
    if (!file.open(QIODevice::WriteOnly)) {
        return;
    }
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    for (const QString &entry : entries) {
        file.write(entry.toUtf8() + '\n');
    }
    file.commit();
}

QStringList read()
{
    QFile file(fileName());
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
}
} // namespace

QStringList Search::History::entries()
{
    return read().mid(0, SearchSettings::historySize());
}

void Search::History::add(const QString &term)
{
    SearchSettings::self()->load(); // may have been changed in another window, which is another program
    if (!SearchSettings::historyEnabled() || term.trimmed().isEmpty() || term.contains(QLatin1Char('\n'))) {
        return;
    }
    QStringList list = read();
    list.removeAll(term);
    list.prepend(term);
    write(list.mid(0, SearchSettings::historySize()));
}

void Search::History::remove(const QString &term)
{
    QStringList list = read();
    list.removeAll(term);
    write(list);
}

void Search::History::clear()
{
    QFile::remove(fileName());
}
