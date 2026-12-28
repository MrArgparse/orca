/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "panelsizing.h"

#include "dolphin_generalsettings.h"
#include "dolphindockwidget.h"

#include <KLocalizedString>

#include <QMainWindow>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>

namespace {
constexpr int Grip = 6; // how far from a panel its line can be taken hold of
constexpr int Near = 8; // how close counts as lining up

bool isSide(Qt::DockWidgetArea area) {
  return area == Qt::LeftDockWidgetArea || area == Qt::RightDockWidgetArea;
}
} // namespace

/** Drawn over the window; lets the mouse through. */
class PanelSizing::Guides : public QWidget {
public:
  explicit Guides(QWidget *parent) : QWidget(parent) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
  }

  int level = -1;     // the height of a line across, if any
  QList<QRect> equal; // columns as wide as each other

protected:
  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    const QColor accent = palette().color(QPalette::Highlight);
    auto label = [&](const QPoint &centre, const QString &text) {
      QRect box =
          painter.fontMetrics().boundingRect(text).adjusted(-9, -4, 9, 4);
      box.moveCenter(centre);
      painter.setPen(Qt::NoPen);
      painter.setBrush(accent);
      painter.drawRoundedRect(box, 5, 5);
      painter.setPen(palette().color(QPalette::HighlightedText));
      painter.drawText(box, Qt::AlignCenter, text);
    };
    if (level >= 0) {
      painter.setPen(QPen(accent, 2, Qt::DashLine));
      painter.drawLine(0, level, width(), level);
      label(QPoint(width() / 2, level),
            i18nc("@info the edges of two panels are at the same height",
                  "Level"));
    }
    for (const QRect &column : std::as_const(equal)) {
      const int y = column.bottom() - 18;
      painter.setPen(QPen(accent, 2));
      painter.drawLine(column.left() + 4, y, column.right() - 4, y);
      painter.drawLine(column.left() + 4, y - 8, column.left() + 4, y + 8);
      painter.drawLine(column.right() - 4, y - 8, column.right() - 4, y + 8);
      label(QPoint(column.center().x(), y),
            i18nc("@info width in pixels", "%1 px", column.width()));
    }
  }
};

PanelSizing::PanelSizing(QMainWindow *window)
    : QObject(window), m_window(window) {}

PanelSizing::~PanelSizing() = default;

QList<DolphinDockWidget *> PanelSizing::docks() const {
  QList<DolphinDockWidget *> result =
      m_window->findChildren<DolphinDockWidget *>(QString(),
                                                  Qt::FindDirectChildrenOnly);
  result.removeIf([](DolphinDockWidget *dock) {
    // Those behind another in a set of tabs are moved out of sight
    return !dock->isVisible() || dock->isFloating() ||
           dock->geometry().right() < 0;
  });
  return result;
}

QList<DolphinDockWidget *> PanelSizing::column(Qt::DockWidgetArea area) const {
  QList<DolphinDockWidget *> result = docks();
  result.removeIf([this, area](DolphinDockWidget *dock) {
    return m_window->dockWidgetArea(dock) != area;
  });
  return result;
}

QList<DolphinDockWidget *> PanelSizing::beside(const QPoint &position,
                                               bool *sideways) const {
  QList<DolphinDockWidget *> result;
  *sideways = false;
  const QList<DolphinDockWidget *> all = docks();
  for (DolphinDockWidget *dock : all) {
    const QRect area = dock->geometry();
    if (!area.adjusted(-Grip, -Grip, Grip, Grip).contains(position) ||
        area.contains(position)) {
      continue;
    }
    if (position.x() < area.left() || position.x() > area.right()) {
      // Only a column has a width of its own to change
      if (isSide(m_window->dockWidgetArea(dock))) {
        *sideways = true;
        result.append(dock);
      }
    } else {
      result.append(dock);
    }
  }
  return result;
}

bool PanelSizing::isLineLocked(const QPoint &position) const {
  bool sideways = false;
  QList<DolphinDockWidget *> involved = beside(position, &sideways);
  if (sideways && !involved.isEmpty()) {
    // One width for the whole column
    involved = column(m_window->dockWidgetArea(involved.first()));
  }
  return std::any_of(involved.cbegin(), involved.cend(),
                     [](DolphinDockWidget *dock) { return dock->isLocked(); });
}

void PanelSizing::windowEvent(QEvent *event) {
  switch (event->type()) {
  case QEvent::MouseButtonPress:
    if (static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
      press(static_cast<QMouseEvent *>(event)->position().toPoint());
    }
    break;
  case QEvent::MouseMove:
    if (m_dragged) {
      // The window moves its lines a moment after the mouse
      QTimer::singleShot(10, this, &PanelSizing::follow);
    }
    break;
  case QEvent::MouseButtonRelease:
    if (m_dragged) {
      QTimer::singleShot(20, this, &PanelSizing::release);
    }
    break;
  default:
    break;
  }
}

void PanelSizing::press(const QPoint &position) {
  end();
  if (!GeneralSettings::panelSizeGuides()) {
    return;
  }
  const QList<DolphinDockWidget *> involved = beside(position, &m_sideways);
  for (DolphinDockWidget *dock : involved) {
    if (m_sideways || dock->geometry().top() > position.y()) {
      m_dragged = dock;
    } else {
      m_above = dock;
    }
  }
  if (m_dragged) {
    m_guides = new Guides(m_window);
    m_guides->setGeometry(m_window->rect());
    m_guides->show();
    m_guides->raise();
  }
}

void PanelSizing::follow() {
  if (!m_dragged || !m_guides) {
    return;
  }
  m_snapBy = 0;
  m_snapWidth = 0;
  m_guides->level = -1;
  m_guides->equal.clear();

  const Qt::DockWidgetArea area = m_window->dockWidgetArea(m_dragged);
  if (m_sideways) {
    const auto other =
        column(area == Qt::LeftDockWidgetArea ? Qt::RightDockWidgetArea
                                              : Qt::LeftDockWidgetArea);
    if (!other.isEmpty() &&
        qAbs(other.first()->width() - m_dragged->width()) <= Near) {
      m_snapWidth = other.first()->width();
      const auto own = column(area);
      for (const auto &side : {own, other}) {
        QRect whole;
        for (DolphinDockWidget *dock : side) {
          whole |= dock->geometry();
        }
        m_guides->equal.append(whole);
      }
    }
  } else {
    const int line = m_dragged->geometry().top();
    const auto all = docks();
    for (DolphinDockWidget *dock : all) {
      // Panels stacked with this one cannot be level with it
      if (dock == m_dragged || dock == m_above ||
          (isSide(area) && m_window->dockWidgetArea(dock) == area)) {
        continue;
      }
      const int difference = line - dock->geometry().top();
      if (qAbs(difference) <= Near) {
        m_snapBy = difference;
        m_guides->level = dock->geometry().top();
        break;
      }
    }
  }
  m_guides->update();
}

void PanelSizing::release() {
  if (m_dragged) {
    if (m_snapWidth > 0) {
      m_window->resizeDocks({m_dragged}, {m_snapWidth}, Qt::Horizontal);
    } else if (m_snapBy != 0) {
      if (m_above) {
        m_window->resizeDocks(
            {m_above, m_dragged},
            {m_above->height() - m_snapBy, m_dragged->height() + m_snapBy},
            Qt::Vertical);
      } else {
        m_window->resizeDocks({m_dragged}, {m_dragged->height() + m_snapBy},
                              Qt::Vertical);
      }
    }
  }
  end();
}

void PanelSizing::end() {
  delete m_guides;
  m_guides = nullptr;
  m_dragged = nullptr;
  m_above = nullptr;
  m_snapBy = 0;
  m_snapWidth = 0;
}

void PanelSizing::reset(DolphinDockWidget *dock) {
  if (!dock->isVisible() || dock->isFloating() || !dock->widget()) {
    return;
  }
  const Qt::DockWidgetArea area = m_window->dockWidgetArea(dock);
  const QSize first = dock->widget()->sizeHint();
  if (isSide(area)) {
    // Panels in a column share one width, which starts as that of the widest
    const auto stacked = column(area);
    int width = first.width();
    for (DolphinDockWidget *other : stacked) {
      width = qMax(width,
                   other->widget() ? other->widget()->sizeHint().width() : 0);
    }
    m_window->resizeDocks({dock}, {width}, Qt::Horizontal);
    // Stacked panels start out with equal shares of the height
    if (stacked.size() > 1) {
      int height = 0;
      for (DolphinDockWidget *other : stacked) {
        height += other->height();
      }
      m_window->resizeDocks(
          QList<QDockWidget *>(stacked.cbegin(), stacked.cend()),
          QList<int>(stacked.size(), height / stacked.size()), Qt::Vertical);
    }
  } else {
    m_window->resizeDocks(
        {dock}, {first.height() + dock->height() - dock->widget()->height()},
        Qt::Vertical);
  }
}

void PanelSizing::resetAll() {
  const auto all = docks();
  for (DolphinDockWidget *dock : all) {
    reset(dock);
  }
}

#include "moc_panelsizing.cpp"
