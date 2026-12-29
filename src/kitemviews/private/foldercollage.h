/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef FOLDERCOLLAGE_H
#define FOLDERCOLLAGE_H

#include "dolphin_export.h"

#include <KFileItem>

#include <QHash>
#include <QImage>
#include <QObject>
#include <QPointer>

namespace KIO {
class PreviewJob;
}

/**
 * The preview of a folder without a picture of its own, showing up to four of
 * the files in it, for when the border or the tilt of KDE's preview is not
 * wanted. KDE draws both without a way to switch them off, so the whole of it
 * is drawn here, on the same places.
 */
class DOLPHIN_EXPORT FolderCollage : public QObject {
  Q_OBJECT

public:
  struct Options {
    QImage folder; // the folder icon, in pixels
    QStringList plugins;
    qreal devicePixelRatio = 1.0;
    int page = 0; // which four files, for hovering
    bool border = true;
    bool tilt = true;
    bool breeze = false; // the folder has Breeze's shape
  };

  /** Starts at once; finished() follows, then the job deletes itself. */
  FolderCollage(const KFileItem &folder, const Options &options,
                QObject *parent);
  ~FolderCollage() override;

  KFileItem folder() const;
  int page() const;

  /** @p tiles drawn on @p folder; @p seed decides how each is tilted. Straight
   * ones on a Breeze folder fill the front, cut to the shape of their place. */
  static QImage compose(const QImage &folder, const QList<QImage> &tiles,
                        bool border, bool tilt, quint32 seed,
                        bool breeze = false);

Q_SIGNALS:
  /** @p image is null if there is nothing to show; @p pages is how many sets of
   * files there are. */
  void finished(FolderCollage *job, const QImage &image, int pages);

private:
  void preview(const QStringList &files, int pages);
  void end(const QImage &image, int pages);

  KFileItem m_folder;
  Options m_options;
  QPointer<KIO::PreviewJob> m_job;
  QHash<QString, QImage> m_thumbnails;
};

#endif
