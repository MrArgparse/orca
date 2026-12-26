/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include "dolphin_export.h"

#include <QPlainTextEdit>

/**
 * A plain text box with several cursors:
 * Ctrl+click adds or removes a cursor, Ctrl+drag adds a selection, and Ctrl+Shift+drag selects the
 * same stretch of several lines. Typing, deleting, moving and pasting act at every cursor, and one
 * undo takes back the whole edit.
 */
class DOLPHIN_EXPORT MultiCursorEdit : public QPlainTextEdit
{
    Q_OBJECT

public:
    explicit MultiCursorEdit(QWidget *parent = nullptr);

    /** All cursors, the one Qt knows about last. */
    QList<QTextCursor> cursors() const;

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    void insertFromMimeData(const QMimeData *source) override;
    bool event(QEvent *event) override;

private:
    enum class Drag {
        None,
        Adding, // Ctrl held: a further cursor or selection
        Column, // Ctrl and Shift held
    };

    /** Runs @p edit on each cursor as one step for undo. */
    template<typename Edit>
    void atEveryCursor(Edit edit);
    void setCursors(QList<QTextCursor> cursors);
    void dropExtras();
    void selectColumn(const QPoint &to);
    QString selectedLines() const;

    QList<QTextCursor> m_extra; // QTextCursor follows edits of the text by itself
    Drag m_drag = Drag::None;
    QPoint m_dragStart;
    int m_dragStartScroll = 0;
    bool m_dragged = false;
};
