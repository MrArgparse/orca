/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef PANELDRAG_H
#define PANELDRAG_H

#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QRect>

class QDockWidget;
class QMainWindow;
class QMouseEvent;
class QRubberBand;
class QWidget;

/**
 * Moves a panel which has no header, by dragging its empty space. Qt can only start such a
 * drag from a title bar. Exists while the panel can be moved this way.
 */
class PanelDrag : public QObject
{
    Q_OBJECT

public:
    explicit PanelDrag(QDockWidget *dock);
    ~PanelDrag() override;

    /** Where a panel would go, when let go at a point of the window. */
    struct Target {
        QRect shown; // in the window; empty: nowhere
        Qt::DockWidgetArea area = Qt::NoDockWidgetArea; // an edge of the window, or
        QDockWidget *beside = nullptr; // above or below another panel
        bool before = false;
    };
    Target targetAt(const QPoint &point) const;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    /** Nothing there which a drag would mean something else to */
    static bool isEmptySpace(QWidget *widget, const QPoint &position);
    QMainWindow *window() const;
    void move(const Target &target);
    void end();

    QDockWidget *m_dock;
    bool m_pressed = false;
    bool m_dragging = false;
    QPoint m_start;
    QPointer<QRubberBand> m_highlight;
};

#endif
