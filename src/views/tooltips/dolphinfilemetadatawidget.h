/*
 * SPDX-FileCopyrightText: 2010 Peter Penz <peter.penz19@gmail.com>
 * SPDX-FileCopyrightText: 2008 Fredrik Höglund <fredrik@kde.org>
 * SPDX-FileCopyrightText: 2012 Mark Gaiser <markg85@gmail.com>
 * SPDX-FileCopyrightText: 2026 MrArgparse
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef DOLPHINFILEMETADATAWIDGET_H
#define DOLPHINFILEMETADATAWIDGET_H

#include "config-dolphin.h"
#include "dolphin_export.h"
#include "infotip.h"

#include <KFileItem>
#include <KFileMetaData/Properties>

#include <QHash>
#include <QPixmap>
#include <QTimer>
#include <QWidget>

class QBoxLayout;
class QFrame;
class QLabel;
class QProcess;

/**
 * @brief The content of the tooltip of one file: the user's template for its kind, filled in,
 *        with a preview where the template has {thumbnail}.
 */
class DOLPHIN_EXPORT DolphinFileMetaDataWidget : public QWidget
{
    Q_OBJECT

public:
    explicit DolphinFileMetaDataWidget(QWidget *parent = nullptr);
    ~DolphinFileMetaDataWidget() override;

    void setPreview(const QPixmap &pixmap);
    QPixmap preview() const;

    void setName(const QString &name);
    QString name() const;

    /**
     * Sets the items for which the tooltip should be shown.
     * The signal metaDataRequestFinished() will be emitted,
     * as soon as it is filled in.
     */
    void setItems(const KFileItemList &items);
    KFileItemList items() const;

    /** The rich text above and below the preview. */
    QString text() const;

Q_SIGNALS:
    /**
     * Is emitted after the content has been gathered for the items
     * set by DolphinFileMetaDataWidget::setItems().
     */
    void metaDataRequestFinished(const KFileItemList &items);

    /** Kept for the tooltip manager; the text has no links. */
    void urlActivated(const QUrl &url);

private:
    void forget();
    void gatherInBackground();
    void readMedia();
    void readStreams();
    void runCommands();
    void drop(QProcess *process);
    void slotMediaReady(const QString &path);
    void addMedia(const KFileMetaData::PropertyMultiMap &properties);
    void render();
    void showPreview();
    void partFinished();

    QLabel *m_above;
    QLabel *m_preview;
    QLabel *m_below;
    QFrame *m_rule; // under the name, where the preview stands beside the text
    QBoxLayout *m_body; // the preview and the text which goes with it
    QString m_name;
    KFileItemList m_items;
    QPixmap m_picture; // the preview as it came, before being made to fit
    int m_pictureEdge = 256; // the longest side the template gives it
    QString m_template;
    QHash<QString, QString> m_values;
    QString m_awaitedMedia;
    QProcess *m_probe = nullptr;
    QList<QProcess *> m_commands;
    QTimer m_patience; // show what there is if a share is slow to answer
    int m_pending = 0;
    int m_generation = 0; // tells late answers about an earlier file apart
    bool m_finished = true;
};

#endif
