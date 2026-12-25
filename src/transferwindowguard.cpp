/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "transferwindowguard.h"

#include <KWindowSystem>

#include <QEvent>
#include <QGuiApplication>
#include <QTimer>
#include <QWidget>
#include <QWindow>
#include <qpa/qplatformnativeinterface.h>

#include <wayland-client.h>

namespace
{
// Makes \a child a child of \a parent, or of nothing without one. Only the compositor is told on Wayland: Qt's own idea of
// the parent stays, so the question's modality does not come to block the transfer window.
void setParentWindow(QWindow *child, QWindow *parent)
{
    if (!child || child == parent) {
        return;
    }
    if (!KWindowSystem::isPlatformWayland()) {
        child->setTransientParent(parent); // X11 takes this at any time
        return;
    }
    auto native = QGuiApplication::platformNativeInterface();
    auto childToplevel = static_cast<wl_proxy *>(native->nativeResourceForWindow(QByteArrayLiteral("xdg_toplevel"), child));
    auto parentToplevel = parent ? static_cast<wl_proxy *>(native->nativeResourceForWindow(QByteArrayLiteral("xdg_toplevel"), parent)) : nullptr;
    if (childToplevel && (parentToplevel || !parent)) {
        constexpr uint32_t setParent = 1; // xdg_toplevel.set_parent in xdg-shell
        wl_proxy_marshal_flags(childToplevel, setParent, nullptr, wl_proxy_get_version(childToplevel), 0, parentToplevel);
    }
}
}

bool TransferWindowGuard::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() != QEvent::Show && event->type() != QEvent::Hide) {
        return false;
    }
    auto widget = qobject_cast<QWidget *>(watched);
    if (!widget || !widget->isWindow()) {
        return false;
    }
    QList<QPointer<QWidget>> *list = nullptr;
    if (widget->inherits("KIO::RenameDialog") || widget->inherits("KIO::SkipDialog")) {
        list = &m_questions;
    } else if (widget->inherits("KWidgetJobTrackerPrivate::ProgressWidget")) {
        list = &m_transfers;
    } else {
        return false;
    }
    if (event->type() == QEvent::Show) {
        list->removeAll(widget);
        list->append(widget);
    } else if (list != &m_questions || event->spontaneous() || !list->contains(widget)) {
        return false; // only an answered question changes anything by going away
    }
    if (!m_restackPending) {
        m_restackPending = true;
        QTimer::singleShot(0, this, [this] { // once the new window exists
            m_restackPending = false;
            restack();
        });
    }
    return false;
}

void TransferWindowGuard::restack()
{
    const auto gone = [](const QPointer<QWidget> &w) {
        return !w || !w->isVisible() || !w->windowHandle();
    };
    m_questions.removeIf(gone);
    m_transfers.removeIf(gone);
    if (m_questions.isEmpty()) {
        // Answered: the transfer windows are on their own again
        for (const auto &transfer : std::as_const(m_transfers)) {
            setParentWindow(transfer->windowHandle(), transfer->windowHandle()->transientParent());
        }
        return;
    }
    if (m_transfers.isEmpty()) {
        return;
    }
    // One chain: the main window, the transfer windows, then the question on top
    QWindow *below = m_questions.first()->windowHandle()->transientParent();
    for (const auto &transfer : std::as_const(m_transfers)) {
        setParentWindow(transfer->windowHandle(), below);
        below = transfer->windowHandle();
    }
    for (const auto &question : std::as_const(m_questions)) {
        setParentWindow(question->windowHandle(), below);
        // Now, and once more after the compositor has given a new transfer window the keyboard
        for (const int delay : {0, 250}) {
            QTimer::singleShot(delay, question.data(), [window = question.data()] {
                if (window->isVisible()) {
                    window->raise();
                    window->activateWindow(); // asks for a token with the window that has the keyboard
                }
            });
        }
    }
}
