/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef FOLDERLABELS_H
#define FOLDERLABELS_H

#include "dolphin_export.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QStringList>
#include <QUrl>

class KFileItem;
class QFileSystemWatcher;

/**
 * A color and a status per folder. They are kept in one file in the user's data directory,
 * so they work the same on network mounts and don't change anything about each other.
 * The color is also written to the folder's .directory file for other programs to see.
 */
class DOLPHIN_EXPORT FolderLabels : public QObject
{
    Q_OBJECT

public:
    static FolderLabels *instance();

    static QStringList colors(); // ids, in sort order
    static QStringList statuses(); // ids, in sort order
    static QString displayName(const QString &id);
    /** Name of the theme icon shown next to a color or status name. */
    static QString decorationIcon(const QString &id);

    QString color(const KFileItem &item) const; // empty if none
    QString status(const QUrl &url) const; // empty if none
    bool hasPins() const;
    bool isPinned(const QUrl &url) const;
    /** KFileItem::iconName(), replaced by the folder's color if it has one. */
    QString iconName(const KFileItem &item) const;
    /** The same for a folder that is only known by its address. */
    QString iconNameForUrl(const QUrl &url) const;

    void setColor(const QList<QUrl> &folders, const QString &color); // empty removes it
    void setStatus(const QList<QUrl> &folders, const QString &status); // empty removes it

Q_SIGNALS:
    void changed(const QList<QUrl> &folders);

private:
    struct Label {
        QString color;
        QString status;
        bool operator==(const Label &other) const = default;
    };

    FolderLabels();
    static QString key(const QUrl &url);
    static QUrl urlForKey(const QString &key);
    void load();
    void save();
    void moved(const QUrl &from, const QUrl &to);
    void removed(const QStringList &urls);

    QString m_file;
    QHash<QString, Label> m_labels;
    int m_pins = 0;
    QFileSystemWatcher *m_watcher;
};

#endif
