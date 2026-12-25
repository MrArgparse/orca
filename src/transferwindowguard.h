/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef TRANSFERWINDOWGUARD_H
#define TRANSFERWINDOWGUARD_H

#include <QList>
#include <QObject>
#include <QPointer>

class QWidget;

/**
 * Keeps the "File Already Exists" question above the transfer windows of copy and move jobs,
 * with the keyboard. The question is made a child of the transfer window, which window managers
 * keep underneath its children. Both stay visible and nothing is added to the taskbar.
 *
 * Qt tells a Wayland compositor about a window's parent only when the window is first shown,
 * and either of these windows can be the first, so it is told here directly.
 *
 * Install it as an event filter on the application.
 */
class TransferWindowGuard : public QObject
{
public:
    using QObject::QObject;

    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void restack();

    QList<QPointer<QWidget>> m_questions;
    QList<QPointer<QWidget>> m_transfers; // oldest first
    bool m_restackPending = false;
};

#endif
