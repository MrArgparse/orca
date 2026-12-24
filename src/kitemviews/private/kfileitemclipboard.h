/*
 * SPDX-FileCopyrightText: 2011 Peter Penz <peter.penz19@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef KFILEITEMCLIPBOARD_H
#define KFILEITEMCLIPBOARD_H

#include "dolphin_export.h"

#include <QList>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QUrl>

/**
 * @brief Wrapper for QClipboard to provide fast access for checking
 *        whether a KFileItem has been clipped.
 */
class DOLPHIN_EXPORT KFileItemClipboard : public QObject
{
    Q_OBJECT

public:
    static KFileItemClipboard *instance();

    bool isCut(const QUrl &url) const;

    /**
     * Keeps \a urls marked as cut while they are being moved, even after another cut or copy
     * has replaced the clipboard. Call with false once the transfer has ended.
     */
    void setMoving(const QList<QUrl> &urls, bool moving);

    QList<QUrl> cutItems() const;

Q_SIGNALS:
    void cutItemsChanged();

protected:
    ~KFileItemClipboard() override;

private Q_SLOTS:
    void updateCutItems();

private:
    KFileItemClipboard();

    QSet<QUrl> m_cutItems;
    QHash<QUrl, int> m_movingItems; // url -> number of transfers moving it

    friend class KFileItemClipboardSingleton;
};

#endif
