/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QDateTime>
#include <QStringList>

/**
 * The words searched for in the past, newest first, each with how often and when it was last
 * used. They are in a file of Orca's own which is read every time, as each window is a process of
 * its own.
 */
namespace Search::History
{
struct Entry {
    QString term;
    int count = 1;
    QDateTime lastUsed;
};
/** The past searches, no more than the chosen number and none older than the chosen age;
 * also while remembering is switched off. */
QList<Entry> list();
/** Only the words of list(). */
QStringList entries();
/** Does nothing while remembering is switched off. */
void add(const QString &term);
/** Changes the words of an entry. One which already has the new words is merged into it. */
void rename(const QString &term, const QString &newTerm);
void remove(const QString &term);
void clear();
} // namespace Search::History
