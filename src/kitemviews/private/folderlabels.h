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
class QIcon;
class QFileSystemWatcher;

/**
 * A color and a status per folder, and the list of colors for tabs. They are kept in one file in the user's data directory,
 * so they work the same on network mounts and don't change anything about each other.
 * The color is also written to the folder's .directory file for other programs to see.
 */
class DOLPHIN_EXPORT FolderLabels : public QObject
{
    Q_OBJECT

public:
    /** A color or a status the user can give to folders. */
    struct Style {
        QString id;
        QString name;
        /** Colors: "#rrggbb", or empty for the icon theme's own. Statuses: an icon name or an image file. */
        QString look;
        bool top = false; // statuses: keeps the folder above the others
        bool operator==(const Style &other) const = default;
    };

    static FolderLabels *instance();

    static QList<Style> defaultColors();
    static QList<Style> defaultStatuses();
    static QList<Style> defaultTabColors();
    QList<Style> colorStyles() const;
    QList<Style> statusStyles() const;
    /** Their ids are what a tab remembers; the ids of the built-in ones are their original "#rrggbb". */
    QList<Style> tabColorStyles() const;
    void setTabColorStyles(const QList<Style> &colors);
    /** The "#rrggbb" a tab with this color is drawn in, empty for none or a removed one. */
    QString tabColor(const QString &id) const;
    /** Replaces both lists. Folders that had a color or status that is gone lose it. */
    void setStyles(const QList<Style> &colors, const QList<Style> &statuses);
    int folderCount(const QString &id, bool isColor) const;

    static QStringList colors(); // ids, in sort order
    static QStringList statuses(); // ids, in sort order
    static QString displayName(const QString &id);
    static QString idForName(const QString &name, bool isColor);
    /** Icon name or file shown for a color or status. */
    static QString decorationIcon(const QString &id);
    /** QIcon::fromTheme() that also takes a file. */
    static QIcon icon(const QString &name);
    /** The icon of a color or status as it would be with this look, without saving anything. */
    static QIcon preview(const Style &style, bool isColor);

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
    bool loadStyles();
    void saveStyles() const;
    void countPins();
    QString iconFor(const Style &style, bool isColor) const;
    const Style *find(const QString &id, bool isColor) const;
    void save();
    void moved(const QUrl &from, const QUrl &to);
    void removed(const QStringList &urls);

    QString m_file;
    QString m_stylesFile;
    QString m_iconDir;
    QList<Style> m_colors;
    QList<Style> m_statuses;
    QList<Style> m_tabColors;
    QHash<QString, Label> m_labels;
    int m_pins = 0;
    QFileSystemWatcher *m_watcher;
};

#endif
