/*
 * SPDX-FileCopyrightText: 2010 Peter Penz <peter.penz19@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef DOLPHIN_DOCK_WIDGET_H
#define DOLPHIN_DOCK_WIDGET_H

#include <QDockWidget>

class PanelDrag;

/**
 * @brief Extends QDockWidget to be able to get locked.
 */
class DolphinDockWidget : public QDockWidget
{
    Q_OBJECT

public:
    explicit DolphinDockWidget(const QString &title = QString(), QWidget *parent = nullptr, Qt::WindowFlags flags = {});
    ~DolphinDockWidget() override;

    /**
     * @param lock If \a lock is true, the title bar loses its buttons and shows a padlock, so
     *             that it is not possible for the user anymore to move or undock the dock-widget.
     */
    void setLocked(bool lock);
    bool isLocked() const;

    /** The title bar, with its buttons and the padlock. Without it the panel starts at the top. */
    void setHeaderVisible(bool visible);

    /** Offered when the header is right-clicked. */
    void setHeaderActions(const QList<QAction *> &actions);

  Q_SIGNALS:
    /** The padlock in the header was clicked. */
    void unlockRequested();
    void lockChanged(bool locked);

  protected:
    /**
     * Make sure we do not emit QDockWidget::visibilityChanged() signals whenever Dolphin's window is minimized or restored.
     */
    bool event(QEvent *event) override;

    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

  private:
    /** An unlocked panel is moved by dragging its header or, without one, its empty space. */
    void updateDragging();
    QRect padlockRect() const;

    bool m_locked;
    PanelDrag *m_drag = nullptr;
    QList<QAction *> m_headerActions;
};

#endif
