/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef LAYOUTS_H
#define LAYOUTS_H

#include <QByteArray>
#include <QList>
#include <QString>

/** Arrangements of a window which were saved under a name. */
struct Layout {
    QString id;
    QString name;
    /** The panes, their folders and how they are shown */
    QByteArray panes;
    /** The tabs of each pane */
    QByteArray tabs;
    QList<int> columns;
    QList<int> leftRows;
    QList<int> rightRows;

    static QList<Layout> load();
    static void store(const QList<Layout> &layouts);
    /** The layout with this id, or one with an empty id. */
    static Layout find(const QString &id);

    static QString defaultId();
    static void setDefaultId(const QString &id);
    /** True if a new start of Orca is to show the default layout. */
    static bool openAtStartup();
    static void setOpenAtStartup(bool open);
};

#endif
