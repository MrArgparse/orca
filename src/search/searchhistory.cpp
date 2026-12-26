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
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/orca-files/search-history.tsv");
}

/** The list of earlier versions: only the words, one to a line. */
QString oldFileName()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/orca-files/search-history");
}

QList<Search::History::Entry> read()
{
    QList<Search::History::Entry> result;
    QFile file(fileName());
    const bool old = !file.exists();
    if (old) {
        file.setFileName(oldFileName());
    }
    if (!file.open(QIODevice::ReadOnly)) {
        return result;
    }
    const QDateTime written = file.fileTime(QFileDevice::FileModificationTime);
    const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString &line : lines) {
        if (old) {
            result.append({line, 1, written});
            continue;
        }
        // count, time, words
        const qsizetype first = line.indexOf(QLatin1Char('\t'));
        const qsizetype second = line.indexOf(QLatin1Char('\t'), first + 1);
        if (first < 0 || second < 0) {
            continue;
        }
        result.append(
            {line.mid(second + 1), qMax(1, line.left(first).toInt()), QDateTime::fromSecsSinceEpoch(line.mid(first + 1, second - first - 1).toLongLong())});
    }
    return result;
}

void write(const QList<Search::History::Entry> &entries)
{
    QDir().mkpath(QFileInfo(fileName()).absolutePath());
    QSaveFile file(fileName());
    if (!file.open(QIODevice::WriteOnly)) {
        return;
    }
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    for (const Search::History::Entry &entry : entries) {
        file.write(QByteArray::number(entry.count) + '\t' + QByteArray::number(entry.lastUsed.toSecsSinceEpoch()) + '\t' + entry.term.toUtf8() + '\n');
    }
    if (file.commit()) {
        QFile::remove(oldFileName());
    }
}

/** Drops what is beyond the chosen number or age. */
QList<Search::History::Entry> limited(QList<Search::History::Entry> entries)
{
    if (const int days = SearchSettings::historyMaxDays(); days > 0) {
        const QDateTime oldest = QDateTime::currentDateTime().addDays(-days);
        entries.removeIf([&oldest](const Search::History::Entry &entry) {
            return entry.lastUsed < oldest;
        });
    }
    return entries.mid(0, SearchSettings::historySize());
}

qsizetype indexOf(const QList<Search::History::Entry> &entries, const QString &term)
{
    for (qsizetype i = 0; i < entries.size(); ++i) {
        if (entries[i].term == term) {
            return i;
        }
    }
    return -1;
}

bool isStorable(const QString &term)
{
    return !term.trimmed().isEmpty() && !term.contains(QLatin1Char('\n'));
}
} // namespace

QList<Search::History::Entry> Search::History::list()
{
    return limited(read());
}

QStringList Search::History::entries()
{
    QStringList result;
    const QList<Entry> all = list();
    for (const Entry &entry : all) {
        result.append(entry.term);
    }
    return result;
}

void Search::History::add(const QString &term)
{
    SearchSettings::self()->load(); // may have been changed in another window, which is another program
    if (!SearchSettings::historyEnabled() || !isStorable(term)) {
        return;
    }
    QList<Entry> all = read();
    Entry entry{term, 0, {}};
    if (const qsizetype i = indexOf(all, term); i >= 0) {
        entry = all.takeAt(i);
    }
    ++entry.count;
    entry.lastUsed = QDateTime::currentDateTime();
    all.prepend(entry);
    write(limited(all));
}

void Search::History::rename(const QString &term, const QString &newTerm)
{
    QList<Entry> all = read();
    const qsizetype i = indexOf(all, term);
    if (i < 0 || term == newTerm || !isStorable(newTerm)) {
        return;
    }
    if (const qsizetype other = indexOf(all, newTerm); other >= 0) {
        all[i].count += all[other].count;
        all[i].lastUsed = qMax(all[i].lastUsed, all[other].lastUsed);
        all[i].term = newTerm;
        all.removeAt(other);
    } else {
        all[i].term = newTerm;
    }
    write(all);
}

void Search::History::remove(const QString &term)
{
    QList<Entry> all = read();
    if (const qsizetype i = indexOf(all, term); i >= 0) {
        all.removeAt(i);
        write(all);
    }
}

void Search::History::clear()
{
    QFile::remove(fileName());
    QFile::remove(oldFileName());
}
