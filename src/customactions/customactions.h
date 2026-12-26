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
    Appears appears = Selection;
    QString extensions;
    Run run = Background;
    QKeySequence shortcut;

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

    /** Reads the actions again and puts them where they belong. */
    void reload();
    /** To be called after the toolbar was built anew. */
    void plug();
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
    QAction *m_toolbarSeparator = nullptr;
    KConfigWatcher::Ptr m_watcher;
};

#endif
