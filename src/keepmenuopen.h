/*
 * SPDX-FileCopyrightText: 2026 Mr. Argparse
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>

/**
 * Lets several boxes be ticked in one visit to a context menu: clicking a checkbox in a marked
 * menu, or in one of its submenus, leaves the menu open. Entries of which only one can be chosen
 * close it as ever. The menu's triggered() signal is emitted as usual, so whoever uses such a
 * menu listens to that, not to what exec() answers.
 */
namespace KeepMenuOpen
{
inline constexpr const char *Property = "orcaKeepOpenOnTick";

/** The menu and those it was opened from, if one of them is marked. */
inline QList<QMenu *> markedChain(QMenu *menu)
{
    QList<QMenu *> chain;
    bool marked = false;
    while (menu && !chain.contains(menu)) {
        chain << menu;
        marked = marked || menu->property(Property).toBool();
        QMenu *parent = nullptr;
        const QList<QObject *> holders = menu->menuAction()->associatedObjects();
        for (QObject *holder : holders) {
            if (auto other = qobject_cast<QMenu *>(holder); other && other->isVisible()) {
                parent = other;
                break;
            }
        }
        menu = parent;
    }
    return marked ? chain : QList<QMenu *>();
}

class Filter : public QObject
{
public:
    using QObject::QObject;

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        const auto type = event->type();
        if (type != QEvent::MouseButtonPress && type != QEvent::MouseButtonRelease && type != QEvent::KeyPress) {
            return false;
        }
        auto menu = qobject_cast<QMenu *>(watched);
        if (!menu) {
            return false;
        }
        QAction *action = nullptr;
        if (type == QEvent::KeyPress) {
            if (static_cast<QKeyEvent *>(event)->key() != Qt::Key_Space) {
                return false;
            }
            action = menu->activeAction();
        } else {
            action = menu->actionAt(static_cast<QMouseEvent *>(event)->position().toPoint());
            if (type == QEvent::MouseButtonPress) {
                m_pressed = action;
                return false;
            }
            // The release of the click which opened the menu is not a click on an entry
            const bool clicked = action && action == m_pressed;
            m_pressed = nullptr;
            if (!clicked) {
                return false;
            }
        }
        if (!action || !action->isEnabled() || !action->isCheckable() || action->menu() || (action->actionGroup() && action->actionGroup()->isExclusive())) {
            return false;
        }
        const QList<QMenu *> chain = markedChain(menu);
        if (chain.isEmpty()) {
            return false;
        }
        action->trigger(); // Qt tells the menu, and those above it
        return true;
    }

private:
    QPointer<QAction> m_pressed;
};

inline void mark(QMenu *menu)
{
    static QPointer<Filter> filter;
    if (!filter) {
        filter = new Filter(qApp);
        qApp->installEventFilter(filter);
    }
    menu->setProperty(Property, true);
}
}
