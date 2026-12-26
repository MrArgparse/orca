/*
 * SPDX-FileCopyrightText: 2006 Peter Penz <peter.penz@gmx.at>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef DOLPHINNEWFILEMENU_H
#define DOLPHINNEWFILEMENU_H

#include "dolphin_export.h"

#include <KNewFileMenu>

class KJob;

/**
 * @brief Represents the 'Create New...' sub menu for the File menu
 *        and the context menu.
 *
 * The only difference to KNewFileMenu is the custom error handling.
 * All errors are shown in the status bar of Dolphin
 * instead as modal error dialog with an OK button.
 */
class DOLPHIN_EXPORT DolphinNewFileMenu : public KNewFileMenu
{
    Q_OBJECT

public:
    DolphinNewFileMenu(QAction *createDirAction, QAction *createFileAction, QObject *parent);
    ~DolphinNewFileMenu() override;

Q_SIGNALS:
    void errorMessage(const QString &error);
    /** "New Folder" was chosen in the menu. Orca asks for the name itself. */
    void folderRequested(const QUrl &parent);

protected Q_SLOTS:
    /** @see KNewFileMenu::slotResult() */
    void slotResult(KJob *job) override;

private:
    /** Makes the menu's folder entry emit folderRequested() instead of opening KDE's dialog. */
    void takeOverFolderEntry();
};

#endif
