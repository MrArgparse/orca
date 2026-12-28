/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef PANELSIZING_H
#define PANELSIZING_H

#include <QList>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <functional>

class DolphinDockWidget;
class QEvent;
class QMainWindow;
class QPoint;
class QSplitter;

/**
 * Locking panels one at a time, the sizes which "Reset" goes back to, and the
 * guides shown while a panel, a tab column or a pane divider is dragged.
 */
class PanelSizing : public QObject {
  Q_OBJECT

public:
  struct TabColumn {
    int side;
    QWidget *widget;
  };
  /** The parts of the window which are not panels. */
  struct Host {
    std::function<QList<TabColumn>()> tabColumns;
    std::function<void(int side, int width)> setTabWidth;
    std::function<void(int width)> setAllTabWidths;
    /** The splitter between the left and right panes; its two widgets are the
     * splitters of the columns. */
    std::function<QSplitter *()> panes;
  };
  /** Widths of side panels and tab columns, the height of the terminal, and
   * the share of the left and the top pane in percent. */
  struct Sizes {
    int places = 0;
    int folders = 0;
    int information = 0;
    int terminal = 0;
    int tabs = 200;
    int leftShare = 50;
    int topShare = 50;
  };

  void setHost(const Host &host);

  explicit PanelSizing(QMainWindow *window);
  ~PanelSizing() override;

  /** True if the line at @p position, in the window, must not be dragged. */
  bool isLineLocked(const QPoint &position) const;

  /** To be given every event of the window; shows the guides while a line is
   * dragged. */
  void windowEvent(QEvent *event);

  bool eventFilter(QObject *watched, QEvent *event) override;

  /** The sizes which come with Orca, those saved as default, and those the
   * window has now (the saved ones for what is not shown). */
  Sizes builtInSizes() const;
  Sizes savedSizes() const;
  Sizes currentSizes() const;
  void saveSizes(const Sizes &sizes);

  void reset(DolphinDockWidget *dock);
  void resetAll();
  void apply(const Sizes &sizes);

private:
  class Guides;

  QList<DolphinDockWidget *> docks() const;
  QList<DolphinDockWidget *> column(Qt::DockWidgetArea area) const;
  /** The panels on either side of the line at @p position; @p sideways if the
   * line runs up and down. */
  QList<DolphinDockWidget *> beside(const QPoint &position,
                                    bool *sideways) const;
  enum class Drag { None, Panel, TabColumn, PaneDivider };
  struct Mark {
    QRect area;             // in the window
    Qt::Orientation across; // the way it is measured
    bool matched;
  };

  DolphinDockWidget *dockNamed(const char *name) const;
  int wanted(DolphinDockWidget *dock, const Sizes &sizes, bool sideways) const;
  void resize(DolphinDockWidget *dock, const Sizes &sizes);
  QRect columnArea(Qt::DockWidgetArea area) const;
  QRect areaOf(const QWidget *widget) const;
  void press(const QPoint &position);
  void begin(Drag drag);
  void follow();
  void followPanel();
  void followTabColumn();
  void followPaneDivider();
  void release();
  void end();

  QMainWindow *m_window;
  Host m_host;
  Guides *m_guides = nullptr;
  Drag m_drag = Drag::None;
  QPointer<DolphinDockWidget>
      m_dragged; // for a line that runs across, the panel below it
  QPointer<DolphinDockWidget> m_above;
  QPointer<QSplitter> m_splitter;
  int m_side = 0;
  bool m_sideways = false;
  int m_snapBy = 0;    // what is missing to be level; 0 if nothing is near
  int m_snapWidth = 0; // the width to take; 0 if nothing is near
  bool m_snapHalves = false;
};

#endif
