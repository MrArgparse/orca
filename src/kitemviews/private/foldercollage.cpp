/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "foldercollage.h"
#include "folderpictures.h"

#include <KConfigGroup>
#include <KIO/PreviewJob>
#include <KSharedConfig>

#include <QCoreApplication>
#include <QDirIterator>
#include <QMimeDatabase>
#include <QPainter>
#include <QRandomGenerator>
#include <QThreadPool>

#include <limits>

namespace {
constexpr int Tiles = 4;

/** The area of the folder's front, as in KDE's own preview. */
QRect frontOf(const QSize &folder) {
  const int side = folder.width() / 13;
  return QRect(QPoint(side, folder.height() * 30 / 100),
               QPoint(folder.width() - side - 1,
                      folder.height() - folder.height() / 6 - 1));
}

/** The front of a Breeze folder below the step of its flap. */
QRectF breezeFrontOf(const QSize &folder) {
  const qreal unit = folder.width() / 256.0;
  return QRectF(16 * unit, 83 * unit, 224 * unit, 146 * unit);
}

/** Where @p count pictures go in @p front, mostly very wide ones if @p wide. */
QList<QRectF> cellsOf(const QRectF &front, int count, bool wide) {
  const qreal gap = front.width() / 56;
  const qreal x = front.x(), y = front.y();
  const qreal w = (front.width() - gap) / 2, h = (front.height() - gap) / 2;
  const qreal x2 = x + w + gap, y2 = y + h + gap;
  const QRectF topLeft(x, y, w, h), topRight(x2, y, w, h);
  const QRectF bottomLeft(x, y2, w, h), bottomRight(x2, y2, w, h);
  const QRectF left(x, y, w, front.height()), right(x2, y, w, front.height());
  const QRectF top(x, y, front.width(), h), bottom(x, y2, front.width(), h);
  switch (count) {
  case 1:
    return {front};
  case 2:
    return wide ? QList<QRectF>{top, bottom} : QList<QRectF>{left, right};
  case 3:
    return wide ? QList<QRectF>{top, bottomLeft, bottomRight}
                : QList<QRectF>{left, topRight, bottomRight};
  default:
    return {topLeft, topRight, bottomLeft, bottomRight};
  }
}

/** Whether something would show through @p picture; having room for that in
 * its format says nothing. */
bool seeThrough(const QImage &picture) {
  if (!picture.hasAlphaChannel()) {
    return false;
  }
  const QImage image = picture.convertToFormat(QImage::Format_ARGB32);
  for (int y = 0; y < image.height(); ++y) {
    const auto line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
    for (int x = 0; x < image.width(); ++x) {
      if (qAlpha(line[x]) < 250) {
        return true;
      }
    }
  }
  return false;
}

/** Straight pictures filling the front. One is left whole if less than half of
 * it would remain, if it would have to be enlarged much, or if it is
 * see-through. */
void fill(QPainter &painter, const QSize &folder, const QList<QImage> &tiles,
          int stroke) {
  const int count = qMin<int>(tiles.size(), Tiles);
  int wide = 0;
  for (int i = 0; i < count; ++i) {
    // From 16:10 on, a picture loses less lying across than standing
    wide += 5 * tiles.at(i).width() >= 8 * tiles.at(i).height();
  }
  const QList<QRectF> cells =
      cellsOf(breezeFrontOf(folder), count, 2 * wide >= count);

  for (int i = 0; i < count; ++i) {
    QImage tile = tiles.at(i);
    tile.setDevicePixelRatio(1);
    const QRectF room = cells.at(i).adjusted(stroke, stroke, -stroke, -stroke);
    const QSizeF size = tile.size();
    const qreal shape =
        (size.width() / size.height()) / (room.width() / room.height());
    const qreal enlarged =
        qMax(room.width() / size.width(), room.height() / size.height());
    QRectF source(QPointF(), size);
    QRectF target = room;
    if (qMin(shape, 1 / shape) >= 0.5 && enlarged <= 1.25 &&
        !seeThrough(tile)) {
      const QSizeF cut = room.size().scaled(size, Qt::KeepAspectRatio);
      source = QRectF(QPointF((size.width() - cut.width()) / 2,
                              (size.height() - cut.height()) / 2),
                      cut);
    } else {
      QSizeF whole = size;
      if (whole.width() > room.width() || whole.height() > room.height()) {
        whole.scale(room.size(), Qt::KeepAspectRatio);
      }
      target = QRectF(room.center() -
                          QPointF(whole.width() / 2, whole.height() / 2),
                      whole);
    }
    if (stroke > 0 && !tile.hasAlphaChannel()) {
      FolderPictures::drawBorder(painter, target, stroke);
    }
    painter.drawImage(target, tile, source);
  }
}

QThreadPool *pool() {
  // Never destroyed: a thread stuck on a share must not keep the program from
  // ending
  static QThreadPool *threads = [] {
    auto result = new QThreadPool;
    result->setMaxThreadCount(2);
    return result;
  }();
  return threads;
}

/** The files of @p directory something can make a thumbnail of, by name. */
QStringList previewable(const QString &directory, const QStringList &mimeTypes,
                        qulonglong maximumSize) {
  const QMimeDatabase database;
  QStringList files;
  QDirIterator entries(directory, QDir::Files | QDir::Readable);
  for (int seen = 0; entries.hasNext() && seen < 500; ++seen) {
    entries.next();
    const QFileInfo info = entries.fileInfo();
    // Links may lead onto slow drives
    if (info.isSymLink() || info.size() == 0 ||
        qulonglong(info.size()) > maximumSize) {
      continue;
    }
    const QMimeType type = database.mimeTypeForFile(
        info.fileName(), QMimeDatabase::MatchExtension);
    for (const QString &wanted : mimeTypes) {
      if (wanted.endsWith(QLatin1String("/*"))
              ? type.name().startsWith(QStringView(wanted).chopped(1))
              : type.inherits(wanted)) {
        files.append(info.filePath());
        break;
      }
    }
  }
  files.sort(Qt::CaseInsensitive);
  return files;
}
} // namespace

FolderCollage::FolderCollage(const KFileItem &folder, const Options &options,
                             QObject *parent)
    : QObject(parent), m_folder(folder), m_options(options) {
  const KConfigGroup settings(KSharedConfig::openConfig(),
                              QStringLiteral("PreviewSettings"));
  const qulonglong maximumSize =
      folder.isSlow()
          ? settings.readEntry<qulonglong>("MaximumRemoteSize", 0)
          : settings.readEntry<qulonglong>(
                "MaximumSize", std::numeric_limits<qulonglong>::max());

  QPointer<FolderCollage> self(this);
  pool()->start([self, directory = folder.localPath(),
                 types = KIO::PreviewJob::supportedMimeTypes(), maximumSize,
                 page = options.page] {
    QStringList files = previewable(directory, types, maximumSize);
    // A DVD keeps its films one level down
    if (files.isEmpty() &&
        QFileInfo(directory + QLatin1String("/VIDEO_TS")).isDir()) {
      files = previewable(directory + QLatin1String("/VIDEO_TS"), types,
                          maximumSize);
    }
    const int pages = (files.size() + Tiles - 1) / Tiles;
    // Some more than are shown, for those no thumbnail comes of
    const QStringList some =
        pages ? files.mid((page % pages) * Tiles, 2 * Tiles) : QStringList();
    QMetaObject::invokeMethod(
        qApp,
        [self, some, pages] {
          if (self) {
            self->preview(some, pages);
          }
        },
        Qt::QueuedConnection);
  });
}

FolderCollage::~FolderCollage() {
  if (m_job) {
    m_job->kill();
  }
}

KFileItem FolderCollage::folder() const { return m_folder; }

int FolderCollage::page() const { return m_options.page; }

void FolderCollage::preview(const QStringList &files, int pages) {
  if (files.isEmpty()) {
    end(QImage(), pages);
    return;
  }
  KFileItemList items;
  for (const QString &file : files) {
    items.append(KFileItem(QUrl::fromLocalFile(file)));
  }
  // Large enough for one file alone filling the front
  QSize size = frontOf(m_options.folder.size()).size();
  if (m_options.breeze && !m_options.tilt) {
    // To be cut to shape, a wide one has to be wider than its place
    size = breezeFrontOf(m_options.folder.size()).size().toSize();
    if (files.size() == 1) {
      size = size * 3 / 2;
    }
  }
  size /= m_options.devicePixelRatio;
  m_job = new KIO::PreviewJob(items, size, &m_options.plugins);
  m_job->setDevicePixelRatio(m_options.devicePixelRatio);
  connect(m_job, &KIO::PreviewJob::generated, this,
          [this](const KFileItem &item, const QImage &image) {
            m_thumbnails.insert(item.localPath(), image);
          });
  connect(m_job, &KIO::PreviewJob::result, this, [this, files, pages] {
    QList<QImage> tiles;
    for (const QString &file : files) {
      const auto thumbnail = m_thumbnails.constFind(file);
      if (thumbnail != m_thumbnails.cend() && tiles.size() < Tiles) {
        tiles.append(*thumbnail);
      }
    }
    m_job = nullptr;
    end(tiles.isEmpty()
            ? QImage()
            : compose(m_options.folder, tiles, m_options.border, m_options.tilt,
                      quint32(qHash(m_folder.localPath()) + m_options.page),
                      m_options.breeze),
        pages);
  });
}

void FolderCollage::end(const QImage &image, int pages) {
  QImage result = image;
  if (!result.isNull()) {
    result.setDevicePixelRatio(m_options.devicePixelRatio);
  }
  Q_EMIT finished(this, result, pages);
  deleteLater();
}

QImage FolderCollage::compose(const QImage &folder, const QList<QImage> &tiles,
                              bool border, bool tilt, quint32 seed,
                              bool breeze) {
  QImage result = folder.convertToFormat(QImage::Format_ARGB32_Premultiplied);
  result.setDevicePixelRatio(1);
  QPainter painter(&result);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setRenderHint(QPainter::SmoothPixmapTransform);

  const QRect front = frontOf(result.size());
  const int stroke = border ? qMax(1, qRound(result.width() / 170.0)) : 0;
  if (breeze && !tilt) {
    fill(painter, result.size(), tiles, stroke);
    return result;
  }
  QRandomGenerator random(seed);
  const int columns = tiles.size() == 1 ? 1 : 2;
  const QSize cell(front.width() / columns, front.height() / columns);

  for (int i = 0; i < tiles.size() && i < Tiles; ++i) {
    QImage tile = tiles.at(i);
    tile.setDevicePixelRatio(1);
    // A little room between neighbours, also without a border
    const QSize room = cell - QSize(2 * stroke + 2, 2 * stroke + 2);
    QSize size = tile.size();
    if (size.width() > room.width() || size.height() > room.height()) {
      size.scale(room, Qt::KeepAspectRatio);
    }
    const QPointF centre(
        front.x() + cell.width() * (i % columns) + cell.width() / 2.0,
        front.y() + cell.height() * (i / columns) + cell.height() / 2.0);
    const QRectF picture(-size.width() / 2.0, -size.height() / 2.0,
                         size.width(), size.height());

    painter.save();
    painter.translate(centre);
    const int angle = int(random.bounded(17)) - 8;
    if (tilt) {
      painter.rotate(angle);
    }
    // Pictures with see-through parts are not put on paper, as in KDE's preview
    if (border && !tile.hasAlphaChannel()) {
      FolderPictures::drawBorder(painter, picture, stroke);
    }
    painter.drawImage(picture, tile);
    painter.restore();
  }
  return result;
}

#include "moc_foldercollage.cpp"
