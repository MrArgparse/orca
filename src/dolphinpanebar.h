/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QIcon>
#include <QList>
#include <QStringList>
#include <QWidget>

class DolphinUrlNavigator;
class DolphinViewContainer;
class QAction;
class QHBoxLayout;
class QPushButton;
class QToolButton;

/**
 * @brief The toolbar at the top of a pane: its location bar, and buttons which act on this pane.
 *
 * Which buttons there are is the same for all panes. Most of them are actions of the main window,
 * which are triggered after making the pane the active one.
 */
class DolphinPaneBar : public QWidget
{
    Q_OBJECT

public:
    explicit DolphinPaneBar(DolphinViewContainer *container);

    /** Icons for the arrangements of panes and what can be done with them, which icon themes lack. */
    enum class Symbol {
        OnePane,
        SideBySide,
        Stacked,
        FourPanes,
        SwapLeftRight,
        SwapTopBottom,
        ClosePane,
    };
    static QIcon icon(Symbol symbol);

    DolphinUrlNavigator *urlNavigator() const
    {
        return m_navigator;
    }

    /** The names a pane bar can hold, in the order they are offered for configuring. */
    static QStringList availableItems();
    static QStringList defaultItems();
    static QStringList items();
    static void setItems(const QStringList &items);
    /** Lets the user choose and order the buttons. */
    static void configure(QWidget *parent);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    struct Item {
        QString name;
        QWidget *widget = nullptr;
        bool wanted = true; // false if it makes no sense at the moment
    };

    void build();
    void refresh();
    void updateOverflow();
    void trigger(const QString &name);
    QAction *windowAction(const QString &name) const;

    DolphinViewContainer *m_container;
    DolphinUrlNavigator *m_navigator;
    QHBoxLayout *m_layout;
    QList<Item> m_items;
    QToolButton *m_overflow = nullptr;
    QPushButton *m_emptyTrash = nullptr;
    QPushButton *m_addNetworkFolder = nullptr;
    QPushButton *m_kdeConnect = nullptr;
    QStringList m_built;
};
