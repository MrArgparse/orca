/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "paneldrag.h"

#include "kitemviews/kitemlistwidget.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractSlider>
#include <QApplication>
#include <QComboBox>
#include <QDockWidget>
#include <QGraphicsItem>
#include <QGraphicsView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMouseEvent>
#include <QRubberBand>
#include <QSet>

PanelDrag::PanelDrag(QDockWidget *dock)
    : QObject(dock)
    , m_dock(dock)
{
    qApp->installEventFilter(this);
}

PanelDrag::~PanelDrag()
{
    end();
}

QMainWindow *PanelDrag::window() const
{
    return qobject_cast<QMainWindow *>(m_dock->parentWidget());
}

bool PanelDrag::isEmptySpace(QWidget *widget, const QPoint &position)
{
    if (qobject_cast<QAbstractButton *>(widget) || qobject_cast<QAbstractSlider *>(widget) || qobject_cast<QLineEdit *>(widget)
        || qobject_cast<QComboBox *>(widget)) {
        return false;
    }
    if (auto label = qobject_cast<QLabel *>(widget)) {
        return !(label->textInteractionFlags() & (Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse));
    }
    // The viewport of a list: empty where no entry is
    if (auto view = qobject_cast<QAbstractItemView *>(widget->parentWidget()); view && view->viewport() == widget) {
        return !view->indexAt(position).isValid();
    }
    if (auto view = qobject_cast<QGraphicsView *>(widget->parentWidget()); view && view->viewport() == widget) {
        const QPointF point = view->mapToScene(position);
        const QList<QGraphicsItem *> items = view->items(position);
        // Beside the icon and name of an entry is empty too: a full list would have no room left
        return std::none_of(items.cbegin(), items.cend(), [&point](QGraphicsItem *item) {
            auto entry = dynamic_cast<KItemListWidget *>(item);
            return entry && entry->contains(entry->mapFromScene(point));
        });
    }
    return true;
}

bool PanelDrag::startsDrag(QWidget *widget, const QPoint &position) const
{
    if (m_dock->titleBarWidget()) {
        return isEmptySpace(widget, position);
    }
    // The title is drawn by the dock widget itself; its buttons are widgets of their own
    return widget == m_dock && m_dock->widget() && position.y() < m_dock->widget()->y();
}

PanelDrag::Target PanelDrag::targetAt(const QPoint &point) const
{
    Target target;
    QMainWindow *main = window();
    if (!main || !main->rect().contains(point)) {
        return target;
    }

    // Over another panel: above or below it, or in its middle to share its place
    const auto docks = main->findChildren<QDockWidget *>(Qt::FindDirectChildrenOnly);
    for (QDockWidget *other : docks) {
        if (!other->isVisible() || other->isFloating() || !other->geometry().contains(point)) {
            continue;
        }
        const int third = other->height() / 3;
        const bool middle = point.y() >= other->geometry().top() + third && point.y() <= other->geometry().bottom() - third;
        const auto mates = main->tabifiedDockWidgets(m_dock);
        if (other == m_dock && (middle || mates.isEmpty())) {
            return target; // let go over itself: stays
        }
        if (!(m_dock->allowedAreas() & main->dockWidgetArea(other))) {
            break; // the edges below still count
        }
        // Over its own tabs: out of them, above or below the rest
        target.beside = other == m_dock ? mates.first() : other;
        target.before = point.y() < other->geometry().center().y();
        target.shown = other->geometry();
        // Tabs only with a header, as Qt's dragging had them
        if (!m_dock->titleBarWidget() && middle) {
            target.tab = true;
        } else if (target.before) {
            target.shown.setBottom(other->geometry().center().y());
        } else {
            target.shown.setTop(other->geometry().center().y());
        }
        return target;
    }

    // Near an edge of the window: along that edge
    QRect middle = main->centralWidget() ? main->centralWidget()->geometry() : main->rect();
    for (QDockWidget *other : docks) {
        if (other->isVisible() && !other->isFloating()) {
            middle |= other->geometry(); // the room below the toolbar which panels share
        }
    }
    const int width = qBound(80, m_dock->width(), middle.width() / 3);
    const int height = qBound(80, m_dock->height(), middle.height() / 3);
    Qt::DockWidgetArea area = Qt::NoDockWidgetArea;
    QRect shown = middle;
    if (point.x() < middle.left() + middle.width() / 4 && (m_dock->allowedAreas() & Qt::LeftDockWidgetArea)) {
        area = Qt::LeftDockWidgetArea;
        shown.setWidth(width);
    } else if (point.x() > middle.right() - middle.width() / 4 && (m_dock->allowedAreas() & Qt::RightDockWidgetArea)) {
        area = Qt::RightDockWidgetArea;
        shown.setLeft(middle.right() - width);
    } else if (point.y() > middle.bottom() - middle.height() / 3 && (m_dock->allowedAreas() & Qt::BottomDockWidgetArea)) {
        area = Qt::BottomDockWidgetArea;
        shown.setTop(middle.bottom() - height);
    } else if (point.y() < middle.top() + middle.height() / 4 && (m_dock->allowedAreas() & Qt::TopDockWidgetArea)) {
        area = Qt::TopDockWidgetArea;
        shown.setHeight(height);
    } else {
        return target;
    }
    target.area = area;
    target.shown = shown;
    return target;
}

void PanelDrag::move(const Target &target)
{
    QMainWindow *main = window();
    if (!main || target.shown.isEmpty()) {
        return;
    }
    if (target.beside && !target.tab && !main->tabifiedDockWidgets(target.beside).isEmpty()) {
        moveBesideTabs(target);
        return;
    }
    // Taken out first: a split does not reorder panels which already share a column
    main->removeDockWidget(m_dock);
    if (target.tab) {
        main->tabifyDockWidget(target.beside, m_dock);
    } else if (target.beside) {
        main->splitDockWidget(target.beside, m_dock, Qt::Vertical);
        if (target.before) {
            main->removeDockWidget(target.beside);
            main->splitDockWidget(m_dock, target.beside, Qt::Vertical);
            target.beside->show();
        }
    } else {
        main->addDockWidget(target.area, m_dock);
    }
    m_dock->show();
    m_dock->raise();
}

void PanelDrag::moveBesideTabs(const Target &target)
{
    // Qt cannot split a panel off next to tabs, so the whole column is put together again
    QMainWindow *main = window();
    const Qt::DockWidgetArea area = main->dockWidgetArea(target.beside);

    struct Group {
        QList<QDockWidget *> docks;
        QDockWidget *current = nullptr; // the others are kept out of sight
    };
    QList<Group> column;
    QSet<QDockWidget *> seen{m_dock};
    const auto docks = main->findChildren<QDockWidget *>(Qt::FindDirectChildrenOnly);
    for (QDockWidget *dock : docks) {
        if (seen.contains(dock) || !dock->isVisible() || dock->isFloating() || main->dockWidgetArea(dock) != area) {
            continue;
        }
        Group group;
        QList<QDockWidget *> members = main->tabifiedDockWidgets(dock);
        members.prepend(dock);
        for (QDockWidget *member : std::as_const(members)) {
            if (seen.contains(member)) {
                continue;
            }
            seen.insert(member);
            group.docks.append(member);
            if (member->x() >= 0 && member->y() >= 0) {
                group.current = member;
            }
        }
        // m_dock was the one in sight
        if (!group.current) {
            group.current = group.docks.first();
        }
        column.append(group);
    }
    std::sort(column.begin(), column.end(), [](const Group &a, const Group &b) {
        return a.current->y() < b.current->y();
    });
    const auto beside = std::find_if(column.begin(), column.end(), [&target](const Group &group) {
        return group.docks.contains(target.beside);
    });
    column.insert(target.before ? beside : beside + 1, Group{{m_dock}, m_dock});

    for (const Group &group : std::as_const(column)) {
        for (QDockWidget *dock : group.docks) {
            main->removeDockWidget(dock);
        }
    }
    for (const Group &group : std::as_const(column)) {
        QDockWidget *first = group.docks.first();
        main->addDockWidget(area, first);
        first->show();
        for (QDockWidget *dock : group.docks.mid(1)) {
            main->tabifyDockWidget(first, dock);
            dock->show();
        }
        group.current->raise();
    }
}

void PanelDrag::end()
{
    if (m_dragging) {
        QApplication::restoreOverrideCursor();
    }
    delete m_highlight;
    m_pressed = false;
    m_dragging = false;
}

bool PanelDrag::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        auto widget = qobject_cast<QWidget *>(watched);
        // A press nobody takes goes up to the parents: only the first one counts
        if (m_pressed || !widget || (widget != m_dock && !m_dock->isAncestorOf(widget))) {
            break;
        }
        const auto mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() == Qt::LeftButton && startsDrag(widget, mouse->position().toPoint())) {
            // Without modifiers over the contents, where they select
            if (m_dock->titleBarWidget() && mouse->modifiers() != Qt::NoModifier) {
                break;
            }
            m_pressed = true;
            m_start = mouse->globalPosition().toPoint();
            // Qt must not see a press on the header, or it starts a drag of its own
            if (!m_dock->titleBarWidget()) {
                return true;
            }
        }
        break;
    }
    case QEvent::MouseMove: {
        if (!m_pressed || !watched->isWidgetType() || !window()) {
            break;
        }
        const auto mouse = static_cast<QMouseEvent *>(event);
        const QPoint global = mouse->globalPosition().toPoint();
        if (!(mouse->buttons() & Qt::LeftButton)) {
            end();
            break;
        }
        if (!m_dragging && (global - m_start).manhattanLength() < 2 * QApplication::startDragDistance()) {
            break;
        }
        if (!m_dragging) {
            m_dragging = true;
            QApplication::setOverrideCursor(Qt::ClosedHandCursor);
            m_highlight = new QRubberBand(QRubberBand::Rectangle, window());
        }
        const Target target = targetAt(window()->mapFromGlobal(global));
        m_highlight->setGeometry(target.shown);
        m_highlight->setVisible(!target.shown.isEmpty());
        m_highlight->raise();
        return true;
    }
    case QEvent::MouseButtonRelease:
        if (m_pressed && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
            const bool dragged = m_dragging;
            if (dragged && window()) {
                const Target target = targetAt(window()->mapFromGlobal(static_cast<QMouseEvent *>(event)->globalPosition().toPoint()));
                end();
                move(target);
                // The widget still gets the release, so that it does not stay pressed
            }
            end();
        }
        break;
    case QEvent::ShortcutOverride:
    case QEvent::KeyPress:
        if (m_dragging && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
            event->accept();
            end();
            return true;
        }
        break;
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

#include "moc_paneldrag.cpp"
