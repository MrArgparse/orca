/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include "dolphin_export.h"

#include <KFileItem>
#include <KFileMetaData/Properties>

#include <QLabel>

/**
 * The media details of one file on a network share. The KDE widget which fills the tooltip and the
 * information panel leaves such files unread, so this stands under it.
 */
class DOLPHIN_EXPORT MediaDetailsLabel : public QLabel
{
    Q_OBJECT

public:
    explicit MediaDetailsLabel(QWidget *parent = nullptr);
    ~MediaDetailsLabel() override;

    /** Shows the details of @p item if it is on a share and that was asked for, else nothing. */
    void setItem(const KFileItem &item);
    /** Shows nothing and no longer waits for anything. */
    void reset();

Q_SIGNALS:
    /** The text changed after setItem() returned. */
    void changed();

private:
    void slotReady(const QString &path);
    void show(const KFileMetaData::PropertyMultiMap &properties);
    QString m_awaited;
    QString m_path;
    qint64 m_modified = 0;
    qint64 m_size = 0;
};
