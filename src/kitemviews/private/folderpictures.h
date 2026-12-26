/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef FOLDERPICTURES_H
#define FOLDERPICTURES_H

#include "dolphin_export.h"

#include <KConfigWatcher>

#include <QImage>
#include <QObject>
#include <QStringList>

#include <atomic>
#include <memory>

class QIcon;
class QThreadPool;

/**
 * Pictures found inside folders (folder.jpg and the like), to be shown as the thumbnail of
 * the folder. Folders are looked through on other threads, so that a slow or silent share
 * never holds up the window.
 */
class DOLPHIN_EXPORT FolderPictures : public QObject
{
    Q_OBJECT

public:
    struct Settings {
        bool enabled = false;
        QStringList names;
        bool onShares = true;
        bool pictureOnly = false;
    };

    static FolderPictures &instance();

    static QStringList defaultNames();
    const Settings &settings() const;
    void store(const Settings &settings);

    /**
     * Looks for a picture in @p folder; loaded() follows, with a null image if there is none.
     * Nothing happens once @p cancelled has been set.
     */
    void request(const QString &folder, const std::shared_ptr<std::atomic_bool> &cancelled);

    /** The first of @p names which is a readable picture in @p folder. */
    static QImage find(const QString &folder, const QStringList &names);
    /** @p picture drawn on the front of @p folderIcon. */
    static QImage onFolder(const QImage &picture, const QIcon &folderIcon);

Q_SIGNALS:
    void loaded(const QString &folder, const QImage &picture, const std::shared_ptr<std::atomic_bool> &cancelled);
    void changed();

private:
    FolderPictures();
    void read();

    Settings m_settings;
    QThreadPool *m_pool;
    KConfigWatcher::Ptr m_watcher;
};

#endif
