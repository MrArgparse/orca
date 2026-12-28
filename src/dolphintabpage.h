/*
 * SPDX-FileCopyrightText: 2014 Emmanuel Pescosta <emmanuelpescosta099@gmail.com>
 * SPDX-FileCopyrightText: 2020 Felix Ernst <felixernst@kde.org>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef DOLPHIN_TAB_PAGE_H
#define DOLPHIN_TAB_PAGE_H

#include "global.h"

#include <QPointer>
#include <QSplitter>
#include <QUrl>
#include <QWidget>

class DolphinViewContainer;
class KFileItemList;
class DolphinTabPageSplitter;

class DolphinTabPage : public QWidget
{
    Q_OBJECT

public:
    explicit DolphinTabPage(const QUrl &primaryUrl, const QUrl &secondaryUrl = QUrl(), QWidget *parent = nullptr);

    /** How panes are arranged. After closing one of four, three remain. */
    enum Layout {
        Single,
        SideBySide,
        Stacked,
        Four,
    };

    /** Panes have fixed places: 0 top left, 1 top right, 2 bottom left, 3 bottom right. */
    static constexpr int PaneCount = 4;

    /**
     * @return True if there is more than one pane.
     */
    /** Between the left and the right panes. */
    QSplitter *paneSplitter() const;

    bool splitViewEnabled() const;

    /**
     * Enables or disables the split view mode.
     *
     * @param enabled      If true, opens a second pane beside the only one.
     *                     Otherwise only one pane stays, as the "close split view" setting says.
     * @param secondaryUrl The folder of the new pane, by default that of the existing one.
     */
    void setSplitViewEnabled(bool enabled, Animated animated, const QUrl &secondaryUrl = QUrl());

    /** Arranges the panes, opening new ones at the folder of the active pane or closing some. */
    void setLayoutMode(Layout layout, const QUrl &newUrl = QUrl());
    Layout layoutMode() const;
    void closePane(DolphinViewContainer *container);
    /**
     * The active pane trades places with the one beside it, or with the one above or below it.
     * A tall pane changes sides, and the two stacked panes take its place.
     */
    void swapPanes(Qt::Orientation direction);
    /** @return whether @p pane can be swapped in @p direction. */
    bool canSwap(Qt::Orientation direction, const DolphinViewContainer *pane) const;

    /** @return all panes, in the order of their places. */
    QList<DolphinViewContainer *> viewContainers() const;
    DolphinViewContainer *paneAt(int position) const;
    int positionOf(const QWidget *container) const;

    /**
     * @return The first pane.
     */
    DolphinViewContainer *primaryViewContainer() const;

    /**
     * @return DolphinViewContainer of the active view
     */
    DolphinViewContainer *activeViewContainer() const;

    /**
     * @return the pane which was active before the current one, the target for copying
     * and moving to the other side, or nullptr if there is only one.
     */
    DolphinViewContainer *inactiveViewContainer() const;

    /**
     * Returns the selected items. The list is empty if no item has been
     * selected.
     */
    KFileItemList selectedItems() const;

    /**
     * Returns the number of selected items (this is faster than
     * invoking selectedItems().count()).
     */
    int selectedItemsCount() const;

    /**
     * Marks the items indicated by \p urls to get selected after the
     * directory DolphinView::url() has been loaded. Note that nothing
     * gets selected if no loading of a directory has been triggered
     * by DolphinView::setUrl() or DolphinView::reload().
     */
    void markUrlsAsSelected(const QList<QUrl> &urls);

    /**
     * Marks the item indicated by \p url to be scrolled to and as the
     * current item after directory DolphinView::url() has been loaded.
     */
    void markUrlAsCurrent(const QUrl &url);

    /**
     * Refreshes the views of the main window by recreating them according to
     * the given Dolphin settings.
     */
    void refreshViews();

    /**
     * Saves all tab related properties (urls, splitter layout, ...).
     *
     * @return A byte-array which contains all properties.
     */
    QByteArray saveState() const;

    /**
     * Restores all tab related properties (urls, splitter layout, ...) from
     * the given \a state.
     */
    void restoreState(const QByteArray &state);

    /** The sizes of the two columns, and of the panes in the left and the right one. */
    QList<QList<int>> paneSizes() const;
    void setPaneSizes(const QList<QList<int>> &sizes);

    /**
     * Set whether the tab page is active
     *
     */
    void setActive(bool active);

    void switchActiveView();

    /**
     * Overwrites the automatically generated label of this tab with @p label.
     * This @p label will be kept until it is overwritten by calling this method again.
     * Calling this with an empty string will restore the automatic labelling.
     */
    void setCustomLabel(const QString &label);

    /**
     * @see setCustomLabel.
     */
    QString customLabel() const;

Q_SIGNALS:
    void activeViewChanged(DolphinViewContainer *viewContainer);
    void activeViewUrlChanged(const QUrl &url);
    /** Panes were opened, closed or moved. */
    void panesChanged();

private Q_SLOTS:
    /**
     * Handles the view activated event.
     *
     * It sets the previous active view to inactive, updates the current
     * active view type and triggers the activeViewChanged event.
     */
    void slotViewActivated();

    /**
     * Handles the view url redirection event.
     *
     * It emits the activeViewUrlChanged signal with the url \a newUrl.
     */
    void slotViewUrlRedirection(const QUrl &oldUrl, const QUrl &newUrl);

private:
    /**
     * Creates a new view container and does the default initialization.
     */
    DolphinViewContainer *createViewContainer(const QUrl &url);

    /**
     * Connects the signals of @p container's view that this tab page reacts to.
     * Called again whenever the container replaces its view.
     */
    void connectToContainerView(DolphinViewContainer *container) const;

    /** Puts the panes into the splitters according to their places. */
    void arrange(bool resetSizes);
    void makeActive(int position);
    void removePane(int position);
    DolphinViewContainer *addPane(int position, const QUrl &url);
    /** @return the pane to stay when only one is wanted. */
    int positionToKeep() const;

private:
    DolphinTabPageSplitter *m_splitter; // the two columns, side by side
    DolphinTabPageSplitter *m_columns[2];
    QPointer<DolphinViewContainer> m_panes[PaneCount];

    int m_activePane = 0;
    int m_previousPane = 0;
    bool m_active;
    /** @see setCustomLabel(). */
    QString m_customLabel;
};

class DolphinTabPageSplitterHandle : public QSplitterHandle
{
    Q_OBJECT

public:
    explicit DolphinTabPageSplitterHandle(Qt::Orientation orientation, QSplitter *parent);

protected:
    bool event(QEvent *event) override;

private:
    // Sometimes QSplitterHandle doesn't receive MouseButtonDblClick event.
    // We can detect that MouseButtonDblClick event should have been
    // received if we receive two MouseButtonRelease events in a row.
    bool m_mouseReleaseWasReceived;
};

class DolphinTabPageSplitter : public QSplitter
{
    Q_OBJECT

public:
    explicit DolphinTabPageSplitter(Qt::Orientation orientation, QWidget *parent);

protected:
    QSplitterHandle *createHandle() override;
};

#endif // DOLPHIN_TAB_PAGE_H
