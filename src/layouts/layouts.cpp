/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "layouts.h"

#include <KConfigGroup>
#include <KSharedConfig>

namespace
{
/** Read afresh: another window, which is another process, may have saved one. */
KConfigGroup settingsGroup()
{
    KSharedConfig::openConfig()->reparseConfiguration();
    return KSharedConfig::openConfig()->group(QStringLiteral("Layouts"));
}
}

QList<Layout> Layout::load()
{
    KConfigGroup config = settingsGroup();
    QList<Layout> layouts;
    const QStringList order = config.readEntry("Order", QStringList());
    for (const QString &id : order) {
        const KConfigGroup group = config.group(id);
        layouts.append({id,
                        group.readEntry("Name", QString()),
                        group.readEntry("Panes", QByteArray()),
                        group.readEntry("Tabs", QByteArray()),
                        group.readEntry("Columns", QList<int>()),
                        group.readEntry("LeftRows", QList<int>()),
                        group.readEntry("RightRows", QList<int>())});
    }
    return layouts;
}

void Layout::store(const QList<Layout> &layouts)
{
    KConfigGroup config = settingsGroup();
    const QStringList old = config.groupList();
    for (const QString &id : old) {
        config.group(id).deleteGroup();
    }
    QStringList order;
    for (const Layout &layout : layouts) {
        order.append(layout.id);
        KConfigGroup group = config.group(layout.id);
        group.writeEntry("Name", layout.name);
        group.writeEntry("Panes", layout.panes);
        group.writeEntry("Tabs", layout.tabs);
        group.writeEntry("Columns", layout.columns);
        group.writeEntry("LeftRows", layout.leftRows);
        group.writeEntry("RightRows", layout.rightRows);
    }
    config.writeEntry("Order", order);
    config.sync();
}

Layout Layout::find(const QString &id)
{
    const QList<Layout> layouts = load();
    for (const Layout &layout : layouts) {
        if (layout.id == id) {
            return layout;
        }
    }
    return {};
}

QString Layout::defaultId()
{
    return settingsGroup().readEntry("Default", QString());
}

void Layout::setDefaultId(const QString &id)
{
    KConfigGroup group = settingsGroup();
    group.writeEntry("Default", id);
    group.sync();
}

bool Layout::openAtStartup()
{
    return settingsGroup().readEntry("OpenAtStartup", false);
}

void Layout::setOpenAtStartup(bool open)
{
    KConfigGroup group = settingsGroup();
    group.writeEntry("OpenAtStartup", open);
    group.sync();
}
