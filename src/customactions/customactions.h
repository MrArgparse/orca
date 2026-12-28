/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef CUSTOMACTIONS_H
#define CUSTOMACTIONS_H

#include <KConfigWatcher>
#include <KFileItem>

#include <QKeySequence>
#include <QObject>
#include <QPointer>

class DolphinMainWindow;
class QAction;
class QMenu;

/** An entry of the context menu or the toolbar which runs a bash script of the user's. */
struct CustomAction {
    enum Appears {
        Selection,
        Files,
        Folders,
        Videos,
        Music,
        Images,
        Documents,
        Archives,
        Programs,
        Extensions,
        Always,
        AppearsCount
    };
    enum Run {
        Background,
        TerminalPanel,
        NewTerminal,
        RunCount
    };

    QString id;
    QString name;
    QString icon;
    QString script;
    bool menu = true;
    bool toolbar = false;
    // Once ticked, the toolbar and context menu settings go on listing it, so that it can be put back there
    bool menuListed = false;
    bool toolbarListed = false;
    Appears appears = Selection;
    QString extensions;
    Run run = Background;
    QKeySequence shortcut;

    /** Its name among the window's actions, and in the lists of the toolbar and context menu settings */
    QString actionName() const
    {
        return QStringLiteral("custom_") + id;
    }

    bool operator==(const CustomAction &) const = default;

    /** True if the action is offered when these items are selected. */
    bool appliesTo(const KFileItemList &items) const;

    static QList<CustomAction> load();
    static void store(const QList<CustomAction> &actions);
    /** The ones there are before anything was changed. */
    static QList<CustomAction> samples();
};

/**
 * The custom actions of one window: puts them on the toolbar, gives them their shortcuts
 * and runs them.
 */
class CustomActions : public QObject
{
    Q_OBJECT

public:
    explicit CustomActions(DolphinMainWindow *window);

    /** Reads the actions again. Those for the toolbar are among the window's actions afterwards. */
    void reload();
    /** To be called after the window's menus were built anew. */
    void plug();
    /**
     * Puts newly ticked actions on the toolbar and takes unticked ones off.
     * Where the others are, or whether they are on it at all, is what Configure
     * Toolbars says. With @p order, the ones on it take that order among the
     * places they already have.
     */
    void placeOnToolbar(const QStringList &order = {});
    /** Ticks or unticks "Toolbar" by whether the action is on one, after the toolbar settings. */
    void followToolbars();
    /** Greys out the toolbar buttons and shortcuts which don't fit the selection. */
    void updateState();
    /** Adds the entries for @p items to a context menu. */
    void addToMenu(QMenu *menu, const KFileItemList &items);
    void showDialog();

    void run(const CustomAction &action, const KFileItemList &items);

private:
    KFileItemList selection() const;
    void showError(const QString &message);

    DolphinMainWindow *m_window;
    QList<CustomAction> m_actions;
    /** One for each of m_actions, for the toolbar and the shortcut */
    QList<QAction *> m_windowActions;
    QAction *m_configure;
    QStringList m_onToolbar; // as placeOnToolbar() last saw it
    KConfigWatcher::Ptr m_watcher;
};

#endif
