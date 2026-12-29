/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "folderpictures.h"

#include <KConfigGroup>
#include <KSharedConfig>

#include <QCoreApplication>
#include <QDirIterator>
#include <QIcon>
#include <QImageReader>
#include <QPainter>
#include <QRegularExpression>
#include <QThreadPool>

namespace
{
constexpr int PictureSize = 256;

KConfigGroup settingsGroup()
{
    return KSharedConfig::openConfig()->group(QStringLiteral("FolderPictures"));
}
}

FolderPictures &FolderPictures::instance()
{
    // Never destroyed: a thread stuck on a share must not keep the program from ending
    static FolderPictures *pictures = new FolderPictures;
    return *pictures;
}

FolderPictures::FolderPictures()
    : m_pool(new QThreadPool)
{
    m_pool->setMaxThreadCount(4);
    read();
    m_watcher = KConfigWatcher::create(KSharedConfig::openConfig());
    connect(m_watcher.data(), &KConfigWatcher::configChanged, this, [this](const KConfigGroup &group) {
        if (group.name() == QLatin1String("FolderPictures")) {
            read();
            Q_EMIT changed();
        }
    });
}

QStringList FolderPictures::defaultNames()
{
    return {QStringLiteral("folder.jpg"), QStringLiteral("folder.png"), QStringLiteral("cover.*"), QStringLiteral("*-poster.jpg")};
}

void FolderPictures::read()
{
    const KConfigGroup group = settingsGroup();
    m_settings.enabled = group.readEntry("Enabled", false);
    m_settings.names = group.readEntry("Names", defaultNames());
    m_settings.onShares = group.readEntry("OnShares", true);
    m_settings.pictureOnly = group.readEntry("PictureOnly", false);
    m_settings.previewBorder = group.readEntry("PreviewBorder", true);
    m_settings.previewTilt = group.readEntry("PreviewTilt", true);
}

const FolderPictures::Settings &FolderPictures::settings() const
{
    return m_settings;
}

void FolderPictures::store(const Settings &settings)
{
    KConfigGroup group = settingsGroup();
    const auto flags = KConfig::Persistent | KConfig::Notify;
    group.writeEntry("Enabled", settings.enabled, flags);
    group.writeEntry("Names", settings.names, flags);
    group.writeEntry("OnShares", settings.onShares, flags);
    group.writeEntry("PictureOnly", settings.pictureOnly, flags);
    group.writeEntry("PreviewBorder", settings.previewBorder, flags);
    group.writeEntry("PreviewTilt", settings.previewTilt, flags);
    group.sync();
    m_settings = settings;
    Q_EMIT changed();
}

void FolderPictures::request(const QString &folder, const std::shared_ptr<std::atomic_bool> &cancelled)
{
    m_pool->start([this, folder, names = m_settings.names, cancelled] {
        if (*cancelled) {
            return;
        }
        const QImage picture = find(folder, names);
        QMetaObject::invokeMethod(
            this,
            [this, folder, picture, cancelled] {
                Q_EMIT loaded(folder, picture, cancelled);
            },
            Qt::QueuedConnection);
    });
}

QImage FolderPictures::find(const QString &folder, const QStringList &names)
{
    QList<QRegularExpression> patterns;
    for (const QString &name : names) {
        patterns.append(QRegularExpression::fromWildcard(name, Qt::CaseInsensitive));
    }
    // The folder is gone through once; for each pattern the files which fit it are noted
    QList<QStringList> matches(patterns.size());
    QDirIterator entries(folder, QDir::Files | QDir::Hidden);
    while (entries.hasNext()) {
        entries.next();
        const QString name = entries.fileName();
        for (int i = 0; i < patterns.size(); ++i) {
            if (patterns.at(i).match(name).hasMatch()) {
                matches[i].append(name);
                break;
            }
        }
    }
    for (QStringList &candidates : matches) {
        candidates.sort(Qt::CaseInsensitive);
        for (const QString &name : std::as_const(candidates)) {
            QImageReader reader(folder + QLatin1Char('/') + name);
            reader.setDecideFormatFromContent(true);
            reader.setAutoTransform(true);
            const QSize size = reader.size();
            if (size.isValid() && (size.width() > PictureSize || size.height() > PictureSize)) {
                // Enough for both ways of showing it
                const QSize scaled = size.scaled(PictureSize, PictureSize, Qt::KeepAspectRatioByExpanding);
                if (scaled.width() < size.width()) {
                    reader.setScaledSize(scaled);
                }
            }
            const QImage image = reader.read();
            if (!image.isNull()) {
                return image;
            }
        }
    }
    return QImage();
}

qreal FolderPictures::tiltOf(const QString &folder) {
  const size_t hash = qHash(folder);
  const int degrees = 3 + int(hash % 6);
  return (hash / 6) % 2 ? degrees : -degrees;
}

/** Draws @p picture within @p area as large as it goes when turned by @p angle.
 */
static void drawTurned(QPainter &painter, const QImage &picture,
                       const QRectF &area, qreal angle, int border = 0) {
  QImage source = picture;
  source.setDevicePixelRatio(1);
  const QRectF turned = QTransform().rotate(angle).mapRect(
      QRectF(QPointF(), QSizeF(source.size())));
  // The edge has to fit in as well
  const qreal scale = qMin((area.width() - 2 * border) / turned.width(),
                           (area.height() - 2 * border) / turned.height());
  const QSizeF size = QSizeF(source.size()) * scale;
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setRenderHint(QPainter::SmoothPixmapTransform);
  painter.translate(area.center());
  painter.rotate(angle);
  const QRectF at(QPointF(-size.width() / 2, -size.height() / 2), size);
  // As in KDE's preview, what has see-through parts is not put on paper
  if (border > 0 && !source.hasAlphaChannel()) {
    FolderPictures::drawBorder(painter, at, border);
  }
  painter.drawImage(at, source);
  painter.restore();
}

void FolderPictures::drawBorder(QPainter &painter, const QRectF &picture,
                                int width) {
  const QRectF paper = picture.adjusted(-width, -width, width, width);
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(Qt::NoPen);
  painter.setBrush(QColor(0, 0, 0, 40));
  for (int ring = width; ring > 0; --ring) {
    painter.drawRoundedRect(
        paper.adjusted(-ring, -ring, ring, ring).translated(0, width / 2.0),
        ring, ring);
  }
  painter.setBrush(Qt::white);
  painter.drawRoundedRect(paper, width / 2.0, width / 2.0);
  painter.restore();
}

QImage FolderPictures::tilted(const QImage &picture, qreal angle) {
  QImage result(picture.size(), QImage::Format_ARGB32_Premultiplied);
  result.fill(Qt::transparent);
  QPainter painter(&result);
  drawTurned(painter, picture, QRectF(QPointF(), QSizeF(picture.size())),
             angle);
  painter.end();
  result.setDevicePixelRatio(picture.devicePixelRatio());
  return result;
}

bool FolderPictures::isBreezeFolder(const QString &name) {
  // Without a theme of its own set, Qt draws from the fallback one
  const QString theme = QIcon::themeName().isEmpty() ? QIcon::fallbackThemeName()
                                                     : QIcon::themeName();
  return theme.startsWith(QLatin1String("breeze")) &&
         (name.startsWith(QLatin1String("folder")) ||
          name == QLatin1String("inode-directory") ||
          name == QLatin1String("user-home") ||
          name == QLatin1String("user-desktop"));
}

/** Where a straight picture goes on a Breeze folder drawn PictureSize wide, in
 * 256ths: beside the step of the flap when it is tall, else below it, whichever
 * leaves it larger. */
static QRectF onBreeze(const QSizeF &picture) {
  constexpr qreal unit = PictureSize / 256.0;
  const QRectF beside(104 * unit, 67 * unit, 136 * unit, 162 * unit);
  const QRectF below(16 * unit, 83 * unit, 224 * unit, 146 * unit);
  const auto width = [&picture](const QRectF &area) {
    return picture.scaled(area.size(), Qt::KeepAspectRatio).width();
  };
  return width(beside) >= width(below) ? beside : below;
}

QImage FolderPictures::onFolder(const QImage &picture, const QIcon &folderIcon,
                                qreal angle, bool border) {
  QImage result(PictureSize, PictureSize, QImage::Format_ARGB32_Premultiplied);
  result.fill(Qt::transparent);
  QPainter painter(&result);
  painter.setRenderHint(QPainter::SmoothPixmapTransform);
  folderIcon.paint(&painter, result.rect());

  // The front of the folder: below the tab, inside the edges
  const QRect front(PictureSize * 11 / 100, PictureSize * 30 / 100,
                    PictureSize * 78 / 100, PictureSize * 56 / 100);
  // The whole of it, so that nothing of a cover or a poster is cut off
  drawTurned(painter, picture,
             angle == 0 && isBreezeFolder(folderIcon.name())
                 ? onBreeze(picture.size())
                 : QRectF(front),
             angle,
             border ? qRound(PictureSize / 170.0) : 0);
  return result;
}

#include "moc_folderpictures.cpp"
