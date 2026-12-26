/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "multicursoredit.h"

#include <QApplication>
#include <QClipboard>
#include <QMimeData>
#include <QPainter>
#include <QScrollBar>
#include <QTextBlock>

MultiCursorEdit::MultiCursorEdit(QWidget *parent)
    : QPlainTextEdit(parent)
{
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setTabChangesFocus(true);
    connect(this, &QPlainTextEdit::selectionChanged, viewport(), qOverload<>(&QWidget::update));
}

QList<QTextCursor> MultiCursorEdit::cursors() const
{
    QList<QTextCursor> all = m_extra;
    all.append(textCursor());
    return all;
}

void MultiCursorEdit::setCursors(QList<QTextCursor> cursors)
{
    // Cursors which have run into each other become one
    const QTextCursor main = cursors.takeLast();
    m_extra.clear();
    for (const QTextCursor &cursor : std::as_const(cursors)) {
        auto overlaps = [&cursor](const QTextCursor &other) {
            if (cursor.position() == other.position()) {
                return true;
            }
            return cursor.selectionStart() < other.selectionEnd() && other.selectionStart() < cursor.selectionEnd();
        };
        if (!overlaps(main) && std::none_of(m_extra.cbegin(), m_extra.cend(), overlaps)) {
            m_extra.append(cursor);
        }
    }
    setTextCursor(main);

    QList<QTextEdit::ExtraSelection> selections;
    for (const QTextCursor &cursor : std::as_const(m_extra)) {
        QTextEdit::ExtraSelection selection;
        selection.cursor = cursor;
        selection.format.setBackground(palette().highlight());
        selection.format.setForeground(palette().highlightedText());
        selections.append(selection);
    }
    setExtraSelections(selections);
    viewport()->update();
}

void MultiCursorEdit::dropExtras()
{
    if (!m_extra.isEmpty()) {
        setCursors({textCursor()});
    }
}

template<typename Edit>
void MultiCursorEdit::atEveryCursor(Edit edit)
{
    QList<QTextCursor> all = cursors();
    // From the top down, so that what is pasted line by line goes where it is expected
    QList<int> order(all.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&all](int a, int b) {
        return all[a].selectionStart() < all[b].selectionStart();
    });

    QTextCursor block(document());
    block.beginEditBlock();
    for (int i = 0; i < order.size(); ++i) {
        edit(all[order[i]], i);
    }
    block.endEditBlock();
    setCursors(all);
    ensureCursorVisible();
}

void MultiCursorEdit::keyPressEvent(QKeyEvent *event)
{
    if (event->matches(QKeySequence::Undo) || event->matches(QKeySequence::Redo) || event->matches(QKeySequence::SelectAll)) {
        dropExtras();
        QPlainTextEdit::keyPressEvent(event);
        return;
    }
    if (m_extra.isEmpty()) {
        QPlainTextEdit::keyPressEvent(event);
        return;
    }

    if (event->key() == Qt::Key_Escape) {
        dropExtras(); // and the dialog stays open
        return;
    }
    if (event->matches(QKeySequence::Copy) || event->matches(QKeySequence::Cut)) {
        const QString text = selectedLines();
        if (!text.isEmpty()) {
            QApplication::clipboard()->setText(text);
            if (event->matches(QKeySequence::Cut)) {
                atEveryCursor([](QTextCursor &cursor, int) {
                    cursor.removeSelectedText();
                });
            }
        }
        return;
    }
    if (event->matches(QKeySequence::Paste)) {
        paste();
        return;
    }

    const bool control = event->modifiers() & Qt::ControlModifier;
    const auto mode = event->modifiers() & Qt::ShiftModifier ? QTextCursor::KeepAnchor : QTextCursor::MoveAnchor;
    QTextCursor::MoveOperation move = QTextCursor::NoMove;
    switch (event->key()) {
    case Qt::Key_Left:
        move = control ? QTextCursor::PreviousWord : QTextCursor::PreviousCharacter;
        break;
    case Qt::Key_Right:
        move = control ? QTextCursor::NextWord : QTextCursor::NextCharacter;
        break;
    case Qt::Key_Up:
        move = QTextCursor::Up;
        break;
    case Qt::Key_Down:
        move = QTextCursor::Down;
        break;
    case Qt::Key_Home:
        move = QTextCursor::StartOfLine;
        break;
    case Qt::Key_End:
        move = QTextCursor::EndOfLine;
        break;
    case Qt::Key_Backspace:
    case Qt::Key_Delete: {
        const bool backwards = event->key() == Qt::Key_Backspace;
        atEveryCursor([=](QTextCursor &cursor, int) {
            if (!cursor.hasSelection() && control) {
                cursor.movePosition(backwards ? QTextCursor::PreviousWord : QTextCursor::NextWord, QTextCursor::KeepAnchor);
            }
            if (backwards) {
                cursor.deletePreviousChar(); // removes the selection if there is one
            } else {
                cursor.deleteChar();
            }
        });
        return;
    }
    case Qt::Key_Return:
    case Qt::Key_Enter:
        atEveryCursor([](QTextCursor &cursor, int) {
            cursor.insertBlock();
        });
        return;
    default: {
        const QString text = event->text();
        if (!text.isEmpty() && text.at(0).isPrint()) {
            atEveryCursor([&text](QTextCursor &cursor, int) {
                cursor.insertText(text);
            });
            return;
        }
        QPlainTextEdit::keyPressEvent(event);
        return;
    }
    }

    QList<QTextCursor> all = cursors();
    for (QTextCursor &cursor : all) {
        cursor.movePosition(move, mode);
    }
    setCursors(all);
    ensureCursorVisible();
}

bool MultiCursorEdit::event(QEvent *event)
{
    // Esc takes the extra cursors away before it closes anything
    if (event->type() == QEvent::ShortcutOverride && !m_extra.isEmpty() && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
        event->accept();
        return true;
    }
    return QPlainTextEdit::event(event);
}

void MultiCursorEdit::inputMethodEvent(QInputMethodEvent *event)
{
    if (m_extra.isEmpty() || event->commitString().isEmpty()) {
        QPlainTextEdit::inputMethodEvent(event);
        return;
    }
    const QString text = event->commitString();
    atEveryCursor([&text](QTextCursor &cursor, int) {
        cursor.insertText(text);
    });
    event->accept();
}

QString MultiCursorEdit::selectedLines() const
{
    QList<QTextCursor> all = cursors();
    std::sort(all.begin(), all.end(), [](const QTextCursor &a, const QTextCursor &b) {
        return a.selectionStart() < b.selectionStart();
    });
    QStringList parts;
    for (const QTextCursor &cursor : std::as_const(all)) {
        if (cursor.hasSelection()) {
            parts << cursor.selectedText().replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
        }
    }
    return parts.join(QLatin1Char('\n'));
}

void MultiCursorEdit::insertFromMimeData(const QMimeData *source)
{
    if (m_extra.isEmpty() || !source->hasText()) {
        QPlainTextEdit::insertFromMimeData(source);
        return;
    }
    const QString text = source->text();
    QStringList lines = text.split(QLatin1Char('\n'));
    if (lines.size() > 1 && lines.last().isEmpty()) {
        lines.removeLast();
    }
    // One copied line for each cursor, or else all of it at each
    const bool lineEach = lines.size() == m_extra.size() + 1;
    atEveryCursor([&](QTextCursor &cursor, int i) {
        cursor.insertText(lineEach ? lines.at(i) : text);
    });
}

void MultiCursorEdit::selectColumn(const QPoint &to)
{
    // The start moves with the text when the drag scrolls it
    const QPoint from(m_dragStart.x(), m_dragStart.y() - (verticalScrollBar()->value() - m_dragStartScroll) * fontMetrics().lineSpacing());
    const int first = cursorForPosition(from).blockNumber();
    const int last = cursorForPosition(to).blockNumber();

    QList<QTextCursor> column;
    const int step = first <= last ? 1 : -1;
    for (int number = first;; number += step) {
        QTextCursor line(document()->findBlockByNumber(number));
        const int y = cursorRect(line).center().y();
        QTextCursor cursor(document());
        cursor.setPosition(cursorForPosition(QPoint(from.x(), y)).position());
        cursor.setPosition(cursorForPosition(QPoint(to.x(), y)).position(), QTextCursor::KeepAnchor);
        column.append(cursor); // the line under the mouse comes last, and is Qt's own cursor
        if (number == last) {
            break;
        }
    }
    setCursors(column);
}

void MultiCursorEdit::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && event->modifiers() & Qt::ControlModifier) {
        m_dragStart = event->position().toPoint();
        m_dragStartScroll = verticalScrollBar()->value();
        m_dragged = false;
        if (event->modifiers() & Qt::ShiftModifier) {
            m_drag = Drag::Column;
            selectColumn(m_dragStart);
        } else {
            m_drag = Drag::Adding;
        }
        return;
    }
    if (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton) {
        dropExtras();
    }
    m_drag = Drag::None;
    QPlainTextEdit::mousePressEvent(event);
}

void MultiCursorEdit::mouseMoveEvent(QMouseEvent *event)
{
    const QPoint position = event->position().toPoint();
    if (m_drag == Drag::Column) {
        selectColumn(position);
        ensureCursorVisible();
        return;
    }
    if (m_drag == Drag::Adding) {
        if (!m_dragged && (position - m_dragStart).manhattanLength() < QApplication::startDragDistance()) {
            return;
        }
        QList<QTextCursor> all = cursors();
        if (!m_dragged) {
            m_dragged = true;
            QTextCursor added = cursorForPosition(m_dragStart);
            all.append(added);
        }
        all.last().setPosition(cursorForPosition(position).position(), QTextCursor::KeepAnchor);
        // Not merged while dragging, so a selection passing over another does not swallow it
        const QTextCursor main = all.takeLast();
        m_extra = all;
        setTextCursor(main);
        QList<QTextEdit::ExtraSelection> selections;
        for (const QTextCursor &cursor : std::as_const(m_extra)) {
            QTextEdit::ExtraSelection selection;
            selection.cursor = cursor;
            selection.format.setBackground(palette().highlight());
            selection.format.setForeground(palette().highlightedText());
            selections.append(selection);
        }
        setExtraSelections(selections);
        ensureCursorVisible();
        return;
    }
    QPlainTextEdit::mouseMoveEvent(event);
}

void MultiCursorEdit::mouseReleaseEvent(QMouseEvent *event)
{
    const Drag drag = m_drag;
    m_drag = Drag::None;
    if (drag == Drag::Adding && event->button() == Qt::LeftButton) {
        QList<QTextCursor> all = cursors();
        if (!m_dragged) {
            const QTextCursor clicked = cursorForPosition(m_dragStart);
            const auto there = std::find_if(all.begin(), all.end(), [&clicked](const QTextCursor &cursor) {
                return cursor.position() == clicked.position()
                    || (cursor.hasSelection() && clicked.position() >= cursor.selectionStart() && clicked.position() <= cursor.selectionEnd());
            });
            if (there == all.end()) {
                all.append(clicked);
            } else if (all.size() > 1) {
                all.erase(there);
            }
        }
        setCursors(all);
        return;
    }
    if (drag == Drag::Column) {
        return;
    }
    QPlainTextEdit::mouseReleaseEvent(event);
}

void MultiCursorEdit::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->modifiers() & Qt::ControlModifier) {
        mousePressEvent(event);
        return;
    }
    QPlainTextEdit::mouseDoubleClickEvent(event);
}

void MultiCursorEdit::paintEvent(QPaintEvent *event)
{
    QPlainTextEdit::paintEvent(event);
    if (!hasFocus()) {
        return;
    }
    QPainter painter(viewport());
    for (const QTextCursor &cursor : std::as_const(m_extra)) {
        QRect rect = cursorRect(cursor);
        rect.setWidth(std::max(1, cursorWidth()));
        painter.fillRect(rect, palette().text());
    }
}

#include "moc_multicursoredit.cpp"
