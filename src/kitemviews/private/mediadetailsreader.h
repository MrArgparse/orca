/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include "dolphin_export.h"

#include <KFileMetaData/Properties>

#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>

#include <deque>

class QProcess;

/**
 * Media details read from the files themselves, for folders the file index has none of. The
 * reading is done by the orca-files-metadata program, one file after the other. What it finds is
 * kept on disk, so that a file is read again only once its size or time changes.
 */
class DOLPHIN_EXPORT MediaDetailsReader : public QObject
{
    Q_OBJECT

public:
    static MediaDetailsReader &instance();

    /** Fills @p properties and returns true if @p path, as it is now, has been read. */
    bool lookup(const QString &path, qint64 modified, qint64 size, KFileMetaData::PropertyMultiMap &properties);
    /** Has the file read, after those already waiting. ready() follows. */
    void request(const QString &path, qint64 modified, qint64 size);
    /** Takes back a request(): a file nobody else waits for is not read. */
    void cancel(const QString &path);
    /** Reads those of @p paths which are waiting before the others, in this order. */
    void prioritize(const QStringList &paths);
    /** Writes what is new to disk. */
    void save();

Q_SIGNALS:
    /** Reading @p path has ended; lookup() answers for it now. */
    void ready(const QString &path);

private:
    struct Entry {
        qint64 modified = 0;
        qint64 size = 0;
        qint64 used = 0;
        KFileMetaData::PropertyMultiMap properties;
        bool failed = false; // not kept on disk, so it is tried again another time
    };

    MediaDetailsReader();
    static QHash<QString, Entry> readCache();
    void readNext();
    void readAnswers();
    void finish(bool failed, const KFileMetaData::PropertyMultiMap &properties);
    void stopHelper();

    QHash<QString, Entry> m_entries;
    std::deque<QString> m_queue;
    QHash<QString, int> m_waiting; // how many requests wait for each
    QHash<QString, Entry> m_wanted; // waiting or being read, with the size and time asked about
    QString m_current;
    QByteArray m_buffer;
    QProcess *m_helper = nullptr;
    QTimer m_patience; // for one file
    QTimer m_idle; // ends a helper with nothing to do
    QTimer m_saveLater;
    QSet<QString> m_unsaved;
};
