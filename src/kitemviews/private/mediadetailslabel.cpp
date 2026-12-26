/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "mediadetailslabel.h"

#include "config-dolphin.h"
#include "dolphin_generalsettings.h"
#include "kitemviews/kfileitemmodel.h"
#include "mediadetailsreader.h"
#if HAVE_BALOO
#include "kbaloorolesprovider.h"
#endif

#include <KLocalizedString>

#include <QDateTime>
#include <QFileInfo>

MediaDetailsLabel::MediaDetailsLabel(QWidget *parent)
    : QLabel(parent)
{
    setTextFormat(Qt::RichText);
    hide();
}

MediaDetailsLabel::~MediaDetailsLabel()
{
    if (!m_awaited.isEmpty()) {
        MediaDetailsReader::instance().cancel(m_awaited);
    }
}

void MediaDetailsLabel::reset()
{
    if (!m_awaited.isEmpty()) {
        MediaDetailsReader::instance().cancel(std::exchange(m_awaited, QString()));
    }
    m_path.clear();
    clear();
    hide();
}

void MediaDetailsLabel::setItem(const KFileItem &item)
{
    reset();
    if (!GeneralSettings::toolTipShareMedia() || item.isNull() || item.isDir() || item.localPath().isEmpty() || !item.isSlow()
        || item.mimetype().startsWith(QLatin1String("text/"))) {
        return;
    }
    m_path = item.localPath();
    const qint64 modified = item.time(KFileItem::ModificationTime).toSecsSinceEpoch();
    MediaDetailsReader &reader = MediaDetailsReader::instance();
    KFileMetaData::PropertyMultiMap properties;
    if (reader.lookup(m_path, modified, item.size(), properties)) {
        show(properties);
        return;
    }
    connect(&reader, &MediaDetailsReader::ready, this, &MediaDetailsLabel::slotReady, Qt::UniqueConnection);
    m_awaited = m_path;
    setText(i18nc("@info:status", "Reading media details…").toHtmlEscaped());
    QLabel::show();
    reader.request(m_path, modified, item.size());
    reader.prioritize({m_path}); // ahead of the columns: someone is looking
}

void MediaDetailsLabel::slotReady(const QString &path)
{
    if (path != m_awaited) {
        return;
    }
    m_awaited.clear();
    KFileMetaData::PropertyMultiMap properties;
    const QFileInfo info(path);
    if (MediaDetailsReader::instance().lookup(path, info.lastModified().toSecsSinceEpoch(), info.size(), properties)) {
        show(properties);
    } else {
        clear();
        hide();
    }
    Q_EMIT changed();
}

void MediaDetailsLabel::show(const KFileMetaData::PropertyMultiMap &properties)
{
    QString rows;
#if HAVE_BALOO
    static const QList<QByteArray> order{"title",
                                         "artist",
                                         "album",
                                         "genre",
                                         "track",
                                         "releaseYear",
                                         "author",
                                         "publisher",
                                         "pageCount",
                                         "dimensions",
                                         "duration",
                                         "videoCodec",
                                         "audioCodec",
                                         "frameRate",
                                         "bitrate",
                                         "aspectRatio",
                                         "pixelFormat",
                                         "colorSpace",
                                         "imageDateTime"};
    QSet<QByteArray> roles(order.cbegin(), order.cend());
    roles << "width" << "height";
    const auto values = KBalooRolesProvider::instance().roleValues(properties, m_path, roles);
    QHash<QByteArray, QVariant> found;
    for (const auto &[role, value] : values) {
        found.insert(role, value);
    }
    QHash<QByteArray, QString> names;
    const auto information = KFileItemModel::rolesInformation();
    for (const auto &role : information) {
        names.insert(role.role, role.translation);
    }
    for (const QByteArray &role : order) {
        const QVariant value = found.value(role);
        QString text;
        if (role == "dimensions") {
            const QSize size = value.toSize();
            if (!size.isEmpty()) {
                text = QStringLiteral("%1 × %2").arg(size.width()).arg(size.height());
            }
        } else {
            text = value.toString();
        }
        if (!text.isEmpty()) {
            rows += QStringLiteral("<tr><td align=\"right\">%1:&nbsp;</td><td>%2</td></tr>").arg(names.value(role).toHtmlEscaped(), text.toHtmlEscaped());
        }
    }
#else
    Q_UNUSED(properties)
#endif
    setText(rows.isEmpty() ? QString() : QStringLiteral("<table>%1</table>").arg(rows));
    setVisible(!rows.isEmpty());
}

#include "moc_mediadetailslabel.cpp"
