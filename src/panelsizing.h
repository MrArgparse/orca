/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef PANELSIZING_H
#define PANELSIZING_H

#include <QObject>
#include <QPointer>

class DolphinDockWidget;
class QEvent;
class QMainWindow;
class QPoint;

/**
 * Locking panels one at a time, giving them their first size again, and the
 * guides shown while one is resized to line up with another.
 */
class PanelSizing : public QObject {
  Q_OBJECT

public:
  explicit PanelSizing(QMainWindow *window);
  ~PanelSizing() override;

  /** True if the line at @p position, in the window, must not be dragged. */
  bool isLineLocked(const QPoint &position) const;

  /** To be given every event of the window; shows the guides while a line is
   * dragged. */
  void windowEvent(QEvent *event);

  void reset(DolphinDockWidget *dock);
  void resetAll();

private:
  class Guides;

  QList<DolphinDockWidget *> docks() const;
  QList<DolphinDockWidget *> column(Qt::DockWidgetArea area) const;
  /** The panels on either side of the line at @p position; @p sideways if the
   * line runs up and down. */
  QList<DolphinDockWidget *> beside(const QPoint &position,
                                    bool *sideways) const;
  void press(const QPoint &position);
  void follow();
  void release();
  void end();

  QMainWindow *m_window;
  Guides *m_guides = nullptr;
  QPointer<DolphinDockWidget>
      m_dragged; // for a line that runs across, the panel below it
  QPointer<DolphinDockWidget> m_above;
  bool m_sideways = false;
  int m_snapBy = 0; // what is missing to line up; 0 if nothing is near
  int m_snapWidth = 0;
};

#endif
