/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef OPERATIONSLOG_H
#define OPERATIONSLOG_H

#include "dolphin_export.h"

#include <QDateTime>
#include <QList>
#include <QObject>
#include <QSet>
#include <QUrl>

#include <functional>

class KJob;
class QWidget;

/** One thing which was done to files, with what is needed to take it back. */
struct DOLPHIN_EXPORT Operation {
    enum Type {
        Copy,
        Move,
        Rename,
        Trash,
        Link,
        CreateFolders,
        CreateFile,
        Delete
    };
    struct Item {
        QUrl from;
        QUrl to;
        bool folder = false;
        /** A folder which was moved in one piece */
        bool whole = false;
        /** What @c to looked like afterwards, to tell whether it has changed since */
        qint64 size = -1;
        qint64 modified = -1;
    };

    QString id;
    QDateTime time;
    Type type = Copy;
    QList<Item> items;
    /** The things which were picked for it */
    QList<QUrl> sources;
    /** How many files; kept apart because a very long list of items is not */
    int files = 0;
    bool complete = true;
    bool undone = false;

    QString title() const;
    QString where() const;
    /** True for the kinds and places which can be taken back at all. */
    bool undoable() const;
};

/**
 * The record of the file operations made through Orca, which all its windows share, and the
 * taking back of one of them.
 */
class DOLPHIN_EXPORT OperationsLog : public QObject
{
    Q_OBJECT

public:
    static constexpr int MaximumEntries = 100;

    static OperationsLog &instance();

    /** Notes what @p job does, if it is a kind which goes into the log. */
    void watch(KJob *job);
    void addCreated(Operation::Type type, const QList<QUrl> &urls);
    /**
     * Removes the file holding an icon or color from @p folder, if that is all
     * the folder holds, not counting the folders in @p emptied.
     */
    static bool removeLookFile(const QString &folder,
                               const QSet<QString> &emptied = {});
    // @p now: where each is found, when a folder above it was renamed afterwards
    void addRenamed(const QList<QUrl> &from, const QList<QUrl> &to, const QList<QUrl> &now = {});
    void addDeleted(const QList<QUrl> &urls);

    /** Newest first. */
    QList<Operation> entries() const;
    int limit() const;
    void setLimit(int limit);
    void clear();

    /**
     * Empty if the operation can be taken back now, otherwise the reason why not. Looks at the
     * files, so it is not for the thread of the window when they are on a share.
     */
    static QString whyNot(const Operation &operation);

    /** Takes @p operation back. @p done gets an empty text, or what went wrong. */
    void undo(const Operation &operation, QWidget *window, const std::function<void(const QString &)> &done);

    /**
     * For Ctrl+Z and Ctrl+Shift+Z. @p run starts KDE's own undo or redo, which does not say which
     * operation it is about, so what it did is read off the files: an entry which was in place
     * before and is taken back afterwards gets marked, and the other way round for a redo.
     */
    void followKeyUndo(bool redo, const std::function<void()> &run);

Q_SIGNALS:
    void changed();

private:
    OperationsLog();
    /** Notes size and time of what was made, on another thread, then writes it down. */
    void add(Operation operation, const QList<QUrl> &now = {});
    void write(const Operation &operation);
    void noteKeyUndo(bool redo, const QStringList &candidates);
    void restore(const Operation &operation, QWidget *window, const std::function<void(const QString &)> &finish);
    void moveBack(const Operation &operation, QWidget *window, const QStringList &folders, const std::function<void(const QString &)> &finish);
};

#endif
