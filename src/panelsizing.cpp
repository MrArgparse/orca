/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "panelsizing.h"

#include "dolphin_generalsettings.h"
#include "dolphindockwidget.h"
#include "dolphintabpage.h"

#include <KLocalizedString>

#include <QApplication>
#include <QMainWindow>
#include <QMouseEvent>
#include <QPainter>
#include <QSplitter>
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

  QLine level; // where two dividers are level, if they are
  QList<Mark> marks;

protected:
  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor accent = palette().color(QPalette::Highlight);
    const QColor plain = palette().color(QPalette::PlaceholderText);
    auto label = [&](const QPoint &centre, const QString &text, bool matched) {
      QRect box =
          painter.fontMetrics().boundingRect(text).adjusted(-9, -4, 9, 4);
      box.moveCenter(centre);
      painter.setPen(QPen(matched ? accent : plain, 1));
      painter.setBrush(matched ? accent : palette().color(QPalette::Base));
      painter.drawRoundedRect(box, 5, 5);
      painter.setPen(palette().color(matched ? QPalette::HighlightedText
                                             : QPalette::Text));
      painter.drawText(box, Qt::AlignCenter, text);
    };
    for (const Mark &mark : std::as_const(marks)) {
      const QRect area = mark.area.adjusted(4, 4, -4, -4);
      const bool wide = mark.across == Qt::Horizontal;
      painter.setPen(QPen(mark.matched ? accent : plain, 2));
      QPoint centre;
      if (wide) {
        const int y = area.bottom() - 14;
        centre = QPoint(area.center().x(), y);
        painter.drawLine(area.left(), y, area.right(), y);
        painter.drawLine(area.left(), y - 8, area.left(), y + 8);
        painter.drawLine(area.right(), y - 8, area.right(), y + 8);
      } else {
        const int x = area.center().x();
        centre = area.center();
        painter.drawLine(x, area.top(), x, area.bottom());
        painter.drawLine(x - 8, area.top(), x + 8, area.top());
        painter.drawLine(x - 8, area.bottom(), x + 8, area.bottom());
      }
      label(centre,
            i18nc("@info width in pixels", "%1 px",
                  wide ? mark.area.width() : mark.area.height()),
            mark.matched);
    }
    if (!level.isNull()) {
      painter.setPen(QPen(accent, 2, Qt::DashLine));
      painter.drawLine(level);
      label(level.center(),
            i18nc("@info the edges of two panels are at the same height",
                  "Level"),
            true);
    }
  }
};

PanelSizing::PanelSizing(QMainWindow *window)
    : QObject(window), m_window(window) {
  // The tab columns and pane dividers have handles of their own
  qApp->installEventFilter(this);
}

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

void PanelSizing::setHost(const Host &host) { m_host = host; }

void PanelSizing::windowEvent(QEvent *event) {
  switch (event->type()) {
  case QEvent::MouseButtonPress:
    if (static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
      press(static_cast<QMouseEvent *>(event)->position().toPoint());
    }
    break;
  case QEvent::MouseMove:
    if (m_drag == Drag::Panel) {
      // The window moves its lines a moment after the mouse
      QTimer::singleShot(10, this, &PanelSizing::follow);
    }
    break;
  case QEvent::MouseButtonRelease:
    if (m_drag == Drag::Panel) {
      QTimer::singleShot(20, this, &PanelSizing::release);
    }
    break;
  default:
    break;
  }
}

bool PanelSizing::eventFilter(QObject *watched, QEvent *event) {
  const QEvent::Type type = event->type();
  if (type != QEvent::MouseButtonPress && type != QEvent::MouseMove &&
      type != QEvent::MouseButtonRelease) {
    return false;
  }
  auto widget = qobject_cast<QWidget *>(watched);
  if (!widget || widget->window() != m_window) {
    return false;
  }
  auto handle = qobject_cast<QSplitterHandle *>(widget);
  const bool pane =
      handle && qobject_cast<DolphinTabPageSplitter *>(handle->splitter());
  const bool tabs = widget->objectName() == QLatin1String("orca_tabs_width");
  if (!pane && !tabs) {
    return false;
  }
  if (type == QEvent::MouseButtonPress) {
    if (static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
      end();
      if (tabs) {
        m_side = widget->property("side").toInt();
        begin(Drag::TabColumn);
      } else {
        m_splitter = handle->splitter();
        begin(Drag::PaneDivider);
      }
      QTimer::singleShot(0, this, &PanelSizing::follow);
    }
  } else if (type == QEvent::MouseMove) {
    QTimer::singleShot(10, this, &PanelSizing::follow);
  } else {
    QTimer::singleShot(20, this, &PanelSizing::release);
  }
  return false;
}

void PanelSizing::press(const QPoint &position) {
  end();
  const QList<DolphinDockWidget *> involved = beside(position, &m_sideways);
  for (DolphinDockWidget *dock : involved) {
    if (m_sideways || dock->geometry().top() > position.y()) {
      m_dragged = dock;
    } else {
      m_above = dock;
    }
  }
  if (m_dragged) {
    begin(Drag::Panel);
    QTimer::singleShot(0, this, &PanelSizing::follow);
  }
}

void PanelSizing::begin(Drag drag) {
  if (!GeneralSettings::panelSizeGuides()) {
    return;
  }
  m_drag = drag;
  m_guides = new Guides(m_window);
  m_guides->setGeometry(m_window->rect());
  m_guides->show();
  m_guides->raise();
}

QRect PanelSizing::columnArea(Qt::DockWidgetArea area) const {
  QRect whole;
  const auto stacked = column(area);
  for (DolphinDockWidget *dock : stacked) {
    whole |= dock->geometry();
  }
  return whole;
}

QRect PanelSizing::areaOf(const QWidget *widget) const {
  return QRect(widget->mapTo(m_window, QPoint(0, 0)), widget->size());
}

void PanelSizing::follow() {
  if (m_drag == Drag::None || !m_guides) {
    return;
  }
  m_snapBy = 0;
  m_snapWidth = 0;
  m_snapHalves = false;
  m_guides->level = QLine();
  m_guides->marks.clear();
  switch (m_drag) {
  case Drag::Panel:
    followPanel();
    break;
  case Drag::TabColumn:
    followTabColumn();
    break;
  case Drag::PaneDivider:
    followPaneDivider();
    break;
  case Drag::None:
    break;
  }
  m_guides->raise();
  m_guides->update();
}

void PanelSizing::followPanel() {
  if (!m_dragged) {
    return;
  }
  const Qt::DockWidgetArea area = m_window->dockWidgetArea(m_dragged);
  if (m_sideways) {
    const int width = m_dragged->width();
    QList<QRect> others;
    const QRect opposite =
        columnArea(area == Qt::LeftDockWidgetArea ? Qt::RightDockWidgetArea
                                                  : Qt::LeftDockWidgetArea);
    if (!opposite.isNull()) {
      others.append(opposite);
    }
    const auto tabs = m_host.tabColumns();
    for (const TabColumn &tab : tabs) {
      others.append(areaOf(tab.widget));
    }
    for (const QRect &other : std::as_const(others)) {
      const bool near = qAbs(other.width() - width) <= Near;
      if (near && !m_snapWidth) {
        m_snapWidth = other.width();
      }
      m_guides->marks.append({other, Qt::Horizontal, near});
    }
    m_guides->marks.append({columnArea(area), Qt::Horizontal, m_snapWidth > 0});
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
        m_guides->level = QLine(0, dock->geometry().top(), m_window->width(),
                                dock->geometry().top());
        break;
      }
    }
    for (DolphinDockWidget *dock : {m_above.data(), m_dragged.data()}) {
      if (dock) {
        m_guides->marks.append({dock->geometry(), Qt::Vertical,
                                m_snapBy != 0 || !m_guides->level.isNull()});
      }
    }
  }
}

void PanelSizing::followTabColumn() {
  const auto tabs = m_host.tabColumns();
  QWidget *dragged = nullptr;
  for (const TabColumn &tab : tabs) {
    if (tab.side == m_side) {
      dragged = tab.widget;
    }
  }
  if (!dragged) {
    return;
  }
  const int width = dragged->width();
  QList<QRect> others;
  for (const TabColumn &tab : tabs) {
    if (tab.widget != dragged) {
      others.append(areaOf(tab.widget));
    }
  }
  for (const auto area : {Qt::LeftDockWidgetArea, Qt::RightDockWidgetArea}) {
    const QRect side = columnArea(area);
    if (!side.isNull()) {
      others.append(side);
    }
  }
  for (const QRect &other : std::as_const(others)) {
    const bool near = qAbs(other.width() - width) <= Near;
    if (near && !m_snapWidth) {
      m_snapWidth = other.width();
    }
    m_guides->marks.append({other, Qt::Horizontal, near});
  }
  m_guides->marks.append({areaOf(dragged), Qt::Horizontal, m_snapWidth > 0});
}

namespace {
QList<QWidget *> shownParts(const QSplitter *splitter) {
  QList<QWidget *> parts;
  for (int i = 0; i < splitter->count(); ++i) {
    QWidget *part = splitter->widget(i);
    auto column = qobject_cast<QSplitter *>(part);
    if (!part->isHidden() && (!column || !shownParts(column).isEmpty())) {
      parts.append(part);
    }
  }
  return parts;
}
} // namespace

void PanelSizing::followPaneDivider() {
  if (!m_splitter) {
    return;
  }
  const QList<QWidget *> parts = shownParts(m_splitter);
  if (parts.size() != 2) {
    return;
  }
  const QRect first = areaOf(parts[0]);
  const QRect second = areaOf(parts[1]);
  if (m_splitter->orientation() == Qt::Horizontal) {
    m_snapHalves = qAbs(first.width() - second.width()) <= 2 * Near;
    m_guides->marks.append({first, Qt::Horizontal, m_snapHalves});
    m_guides->marks.append({second, Qt::Horizontal, m_snapHalves});
    return;
  }

  // The divider of the other column, if that one is divided too
  QList<QWidget *> others;
  if (auto outer = qobject_cast<QSplitter *>(m_splitter->parentWidget())) {
    const auto columns = shownParts(outer);
    for (QWidget *part : columns) {
      auto column = qobject_cast<QSplitter *>(part);
      if (column && column != m_splitter && shownParts(column).size() == 2) {
        others = shownParts(column);
      }
    }
  }
  bool matched = false;
  if (others.isEmpty()) {
    m_snapHalves = qAbs(first.height() - second.height()) <= 2 * Near;
    matched = m_snapHalves;
  } else {
    const int line = second.top();
    const int other = areaOf(others[1]).top();
    matched = qAbs(line - other) <= Near;
    if (matched) {
      m_snapBy = line - other;
      const QRect both = first | second | areaOf(others[0]) | areaOf(others[1]);
      m_guides->level = QLine(both.left(), other, both.right(), other);
    }
    for (QWidget *part : std::as_const(others)) {
      m_guides->marks.append({areaOf(part), Qt::Vertical, matched});
    }
  }
  m_guides->marks.append({first, Qt::Vertical, matched});
  m_guides->marks.append({second, Qt::Vertical, matched});
}

void PanelSizing::release() {
  if (m_drag == Drag::Panel && m_dragged) {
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
  } else if (m_drag == Drag::TabColumn && m_snapWidth > 0) {
    m_host.setTabWidth(m_side, m_snapWidth);
  } else if (m_drag == Drag::PaneDivider && m_splitter) {
    if (m_snapHalves) {
      m_splitter->setSizes(QList<int>(m_splitter->count(), 100000));
    } else if (m_snapBy != 0 && m_splitter->count() == 2) {
      const QList<int> sizes = m_splitter->sizes();
      m_splitter->setSizes({sizes[0] - m_snapBy, sizes[1] + m_snapBy});
    }
  }
  end();
}

void PanelSizing::end() {
  delete m_guides;
  m_guides = nullptr;
  m_drag = Drag::None;
  m_dragged = nullptr;
  m_above = nullptr;
  m_splitter = nullptr;
  m_snapBy = 0;
  m_snapWidth = 0;
  m_snapHalves = false;
}

DolphinDockWidget *PanelSizing::dockNamed(const char *name) const {
  return m_window->findChild<DolphinDockWidget *>(QString::fromLatin1(name),
                                                  Qt::FindDirectChildrenOnly);
}

PanelSizing::Sizes PanelSizing::builtInSizes() const {
  Sizes sizes;
  auto hint = [this](const char *name) {
    DolphinDockWidget *dock = dockNamed(name);
    return dock && dock->widget() ? dock->widget()->sizeHint() : QSize();
  };
  sizes.places = qMax(0, hint("placesDock").width());
  sizes.folders = qMax(0, hint("foldersDock").width());
  sizes.information = qMax(0, hint("infoDock").width());
  DolphinDockWidget *terminal = dockNamed("terminalDock");
  const int header =
      terminal && terminal->widget() ? terminal->widget()->y() : 0;
  sizes.terminal = qMax(0, hint("terminalDock").height()) + header;
  return sizes;
}

PanelSizing::Sizes PanelSizing::savedSizes() const {
  Sizes sizes = builtInSizes();
  auto take = [](int saved, int &size) {
    if (saved > 0) {
      size = saved;
    }
  };
  take(GeneralSettings::defaultPlacesWidth(), sizes.places);
  take(GeneralSettings::defaultFoldersWidth(), sizes.folders);
  take(GeneralSettings::defaultInformationWidth(), sizes.information);
  take(GeneralSettings::defaultTerminalHeight(), sizes.terminal);
  take(GeneralSettings::defaultTabsWidth(), sizes.tabs);
  take(GeneralSettings::defaultLeftShare(), sizes.leftShare);
  take(GeneralSettings::defaultTopShare(), sizes.topShare);
  return sizes;
}

void PanelSizing::saveSizes(const Sizes &sizes) {
  // Nothing is kept for what is as it comes, so that it stays with the theme
  const Sizes builtIn = builtInSizes();
  auto keep = [](int size, int usual) { return size == usual ? 0 : size; };
  GeneralSettings::setDefaultPlacesWidth(keep(sizes.places, builtIn.places));
  GeneralSettings::setDefaultFoldersWidth(keep(sizes.folders, builtIn.folders));
  GeneralSettings::setDefaultInformationWidth(
      keep(sizes.information, builtIn.information));
  GeneralSettings::setDefaultTerminalHeight(
      keep(sizes.terminal, builtIn.terminal));
  GeneralSettings::setDefaultTabsWidth(sizes.tabs);
  GeneralSettings::setDefaultLeftShare(sizes.leftShare);
  GeneralSettings::setDefaultTopShare(sizes.topShare);
  GeneralSettings::self()->save();
}

PanelSizing::Sizes PanelSizing::currentSizes() const {
  Sizes sizes = savedSizes();
  const auto shown = docks();
  for (DolphinDockWidget *dock : shown) {
    const bool side = isSide(m_window->dockWidgetArea(dock));
    if (side && dock->objectName() == QLatin1String("placesDock")) {
      sizes.places = dock->width();
    } else if (side && dock->objectName() == QLatin1String("foldersDock")) {
      sizes.folders = dock->width();
    } else if (side && dock->objectName() == QLatin1String("infoDock")) {
      sizes.information = dock->width();
    } else if (!side && dock->objectName() == QLatin1String("terminalDock")) {
      sizes.terminal = dock->height();
    }
  }
  const auto tabs = m_host.tabColumns();
  if (!tabs.isEmpty()) {
    sizes.tabs = tabs.first().widget->width();
  }
  if (QSplitter *outer = m_host.panes()) {
    auto share = [](const QList<QWidget *> &parts, bool wide) {
      const int first = wide ? parts[0]->width() : parts[0]->height();
      const int second = wide ? parts[1]->width() : parts[1]->height();
      return qBound(10, qRound(100.0 * first / qMax(1, first + second)), 90);
    };
    const auto columns = shownParts(outer);
    if (columns.size() == 2) {
      sizes.leftShare = share(columns, true);
    }
    for (QWidget *part : columns) {
      auto column = qobject_cast<QSplitter *>(part);
      if (column && shownParts(column).size() == 2) {
        sizes.topShare = share(shownParts(column), false);
        break;
      }
    }
  }
  return sizes;
}

int PanelSizing::wanted(DolphinDockWidget *dock, const Sizes &sizes,
                        bool sideways) const {
  const QString name = dock->objectName();
  if (sideways) {
    if (name == QLatin1String("placesDock")) {
      return sizes.places;
    }
    if (name == QLatin1String("foldersDock")) {
      return sizes.folders;
    }
    if (name == QLatin1String("infoDock")) {
      return sizes.information;
    }
    return dock->widget() ? dock->widget()->sizeHint().width() : 0;
  }
  if (name == QLatin1String("terminalDock")) {
    return sizes.terminal;
  }
  return dock->widget() ? dock->widget()->sizeHint().height() + dock->height() -
                              dock->widget()->height()
                        : 0;
}

void PanelSizing::resize(DolphinDockWidget *dock, const Sizes &sizes) {
  if (!dock->isVisible() || dock->isFloating()) {
    return;
  }
  const Qt::DockWidgetArea area = m_window->dockWidgetArea(dock);
  if (isSide(area)) {
    // Panels in a column share one width, which is that of the widest
    const auto stacked = column(area);
    int width = 0;
    for (DolphinDockWidget *other : stacked) {
      width = qMax(width, wanted(other, sizes, true));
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
    m_window->resizeDocks({dock}, {wanted(dock, sizes, false)}, Qt::Vertical);
  }
}

void PanelSizing::reset(DolphinDockWidget *dock) { resize(dock, savedSizes()); }

void PanelSizing::resetAll() { apply(savedSizes()); }

void PanelSizing::apply(const Sizes &sizes) {
  const auto all = docks();
  for (DolphinDockWidget *dock : all) {
    resize(dock, sizes);
  }
  if (QSplitter *outer = m_host.panes()) {
    auto divide = [](QSplitter *splitter, int share) {
      if (splitter->count() == 2 && shownParts(splitter).size() == 2) {
        // Oversized, so that they are scaled down to these proportions
        splitter->setSizes({share * 10000, (100 - share) * 10000});
      }
    };
    divide(outer, sizes.leftShare);
    for (int i = 0; i < outer->count(); ++i) {
      if (auto column = qobject_cast<QSplitter *>(outer->widget(i))) {
        divide(column, sizes.topShare);
      }
    }
  }
  m_host.setAllTabWidths(sizes.tabs);
}

#include "moc_panelsizing.cpp"
