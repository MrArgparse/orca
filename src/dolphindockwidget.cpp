/*
 * SPDX-FileCopyrightText: 2010 Peter Penz <peter.penz19@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "dolphindockwidget.h"
#include "paneldrag.h"
#include "panelheader.h"

#include <QAbstractButton>
#include <QContextMenuEvent>
#include <QEvent>
#include <QIcon>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>
#include <QStyleOption>
#include <QStylePainter>

namespace
{
// Disable the 'Floatable' feature, i.e., the possibility to drag the
// dock widget out of the main window. This works around problems like
// https://bugs.kde.org/show_bug.cgi?id=288629
// https://bugs.kde.org/show_bug.cgi?id=322299
const QDockWidget::DockWidgetFeatures DefaultDockWidgetFeatures = QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetClosable;
}

DolphinDockWidget::DolphinDockWidget(const QString &title, QWidget *parent, Qt::WindowFlags flags)
    : QDockWidget(title, parent, flags)
    , m_locked(false)
{
    setFeatures(DefaultDockWidgetFeatures);
    updateDragging();
}

DolphinDockWidget::~DolphinDockWidget() = default;

void DolphinDockWidget::setLocked(bool lock)
{
    if (lock != m_locked) {
        m_locked = lock;

        // The title bar stays, so that headers look the same either way. Closable is kept
        // because the show/hide shortcuts need it, so the close button is shrunk to nothing
        // instead; paintEvent() puts a padlock there.
        setFeatures(lock ? QDockWidget::DockWidgetClosable : DefaultDockWidgetFeatures);
        if (auto button = findChild<QAbstractButton *>(QStringLiteral("qt_dockwidget_closebutton"))) {
            button->setMaximumSize(lock ? QSize(0, 0) : QSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX));
        }
        updateGeometry();
        update();
        updateDragging();
        Q_EMIT lockChanged(lock);
    }
}

void DolphinDockWidget::setHeaderVisible(bool visible)
{
    if (visible == !titleBarWidget()) {
        return;
    }
    if (visible) {
        QWidget *none = titleBarWidget();
        setTitleBarWidget(nullptr);
        delete none;
    } else {
        setTitleBarWidget(new QWidget(this)); // takes no room
    }
    updateDragging();
}

void DolphinDockWidget::updateDragging()
{
    // Without a header the terminal has no empty space: a drag there selects text
    const bool wanted = !m_locked && (!titleBarWidget() || objectName() != QLatin1String("terminalDock"));
    if (wanted && !m_drag) {
        m_drag = new PanelDrag(this);
    } else if (!wanted) {
        delete m_drag;
        m_drag = nullptr;
    }
}

bool DolphinDockWidget::isLocked() const
{
    return m_locked;
}

void DolphinDockWidget::paintEvent(QPaintEvent *event)
{
    const int headerHeight = widget() ? widget()->y() : 0;
    if (!titleBarWidget() && !isFloating() && headerHeight > 0) {
        QPainter(this).fillRect(0, 0, width(), headerHeight, panelHeaderTint(palette()));
    }
    if (!m_locked || titleBarWidget() || isFloating()) {
        QDockWidget::paintEvent(event);
        return;
    }
    // Locked: the same title, in the grey of the Places section labels.
    QStylePainter painter(this);
    QStyleOptionDockWidget option;
    initStyleOption(&option);
    const QColor text = option.palette.color(QPalette::WindowText);
    const QColor base = option.palette.color(QPalette::Window);
    option.palette.setColor(QPalette::WindowText,
                            QColor((text.red() * 60 + base.red() * 40) / 100,
                                   (text.green() * 60 + base.green() * 40) / 100,
                                   (text.blue() * 60 + base.blue() * 40) / 100));
    painter.drawControl(QStyle::CE_DockWidgetTitle, option);

    const int titleHeight = widget() ? widget()->y() : 0;
    if (titleHeight < 12) {
        return;
    }
    // A faint padlock where the close button is when unlocked.
    painter.setOpacity(0.45);
    QIcon::fromTheme(QStringLiteral("object-locked"))
        .paint(&painter, padlockRect());
}

bool DolphinDockWidget::event(QEvent *event)
{
    switch (event->type()) {
    case QEvent::Show:
    case QEvent::Hide:
        if (event->spontaneous()) {
            // The Dolphin window has been minimized or restored. We do not want this to be interpreted like a user was toggling the visibility of this widget.
            // We return here so no QDockWidget::visibilityChanged() signal is emitted. This does not seem to happen either way on Wayland.
            return true;
        }
        [[fallthrough]];
    default:
        return QDockWidget::event(event);
    }
}

QRect DolphinDockWidget::padlockRect() const {
  const int titleHeight = widget() ? widget()->y() : 0;
  const int size = qMin(14, titleHeight - 4);
  constexpr int margin = 8;
  return QStyle::visualRect(
      layoutDirection(), rect(),
      QRect(width() - size - margin, (titleHeight - size) / 2, size, size));
}

void DolphinDockWidget::setHeaderActions(const QList<QAction *> &actions) {
  m_headerActions = actions;
}

void DolphinDockWidget::mousePressEvent(QMouseEvent *event) {
  if (m_locked && !titleBarWidget() && event->button() == Qt::LeftButton &&
      padlockRect()
          .adjusted(-4, -4, 4, 4)
          .contains(event->position().toPoint())) {
    Q_EMIT unlockRequested();
    return;
  }
  QDockWidget::mousePressEvent(event);
}

void DolphinDockWidget::contextMenuEvent(QContextMenuEvent *event) {
  // What the panel itself leaves unanswered comes here too; only the header is
  // meant
  if (m_headerActions.isEmpty() ||
      (widget() && event->pos().y() >= widget()->y())) {
    QDockWidget::contextMenuEvent(event);
    return;
  }
  QMenu menu(this);
  menu.addActions(m_headerActions);
  menu.exec(event->globalPos());
  event->accept();
}

#include "moc_dolphindockwidget.cpp"
