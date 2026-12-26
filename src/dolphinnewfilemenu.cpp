/*
 * SPDX-FileCopyrightText: 2006 Peter Penz <peter.penz@gmx.at>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "dolphinnewfilemenu.h"

#include "views/dolphinnewfilemenuobserver.h"

#include <KIO/Global>

#include <QAction>
#include <QMenu>

DolphinNewFileMenu::DolphinNewFileMenu(QAction *createDirAction, QAction *createFileAction, QObject *parent)
    : KNewFileMenu(parent)
{
    setNewFolderShortcutAction(createDirAction);
    setNewFileShortcutAction(createFileAction);
    DolphinNewFileMenuObserver::instance().attach(this);
    // The menu is filled when first needed, and again when the templates change
    connect(menu(), &QMenu::aboutToShow, this, &DolphinNewFileMenu::takeOverFolderEntry);
}

void DolphinNewFileMenu::takeOverFolderEntry()
{
    checkUpToDate();
    // The folder comes first, and unlike the templates it carries no number
    QAction *folder = menu()->actions().value(0);
    if (!folder || !folder->actionGroup() || folder->data().isValid()) {
        return;
    }
    folder->setActionGroup(nullptr); // KNewFileMenu listens to the group
    connect(folder, &QAction::triggered, this, [this] {
        Q_EMIT folderRequested(workingDirectory());
    });
}

DolphinNewFileMenu::~DolphinNewFileMenu()
{
    DolphinNewFileMenuObserver::instance().detach(this);
}

void DolphinNewFileMenu::slotResult(KJob *job)
{
    if (job->error() && job->error() != KIO::ERR_USER_CANCELED) {
        Q_EMIT errorMessage(job->errorString());
    } else {
        KNewFileMenu::slotResult(job);
    }
}

#include "moc_dolphinnewfilemenu.cpp"
