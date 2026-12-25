/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include "indexservice.h"

#include <QList>
#include <QStringList>
#include <QUrl>

/** Orca's side of the name search: the settings and the running IndexService.
 */
namespace Search::Instant
{
/** Starts keeping the file lists. Must be called before the first search. */
void start();
void stop();

QList<IndexService::Folder> folders();
QStringList excludes();
void save(const QList<IndexService::Folder> &folders, const QStringList &excludes);
/** The FileIndex::MatchOption flags chosen in the filter menu. */
unsigned matchOptions();
void setMatchOptions(unsigned options);

/** @return whether searches in @p url are answered from the file lists; an empty
 * url stands for "everywhere". */
bool covers(const QUrl &url);
/** Call when a search is about to start in @p url, so that scanning can begin.
 */
void prepare(const QUrl &url);
void rescan(const QString &path);
/** @return the number of files known below the indexed folder @p path, or -1.
 */
qlonglong count(const QString &path);
/** For the folder @p path is in, or all indexed folders if empty. */
IndexService::Status status(const QString &path);
void cancelScan(const QString &path);
} // namespace Search::Instant
