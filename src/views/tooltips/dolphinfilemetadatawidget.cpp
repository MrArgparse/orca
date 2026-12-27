/*
 * SPDX-FileCopyrightText: 2010 Peter Penz <peter.penz19@gmail.com>
 * SPDX-FileCopyrightText: 2008 Fredrik Höglund <fredrik@kde.org>
 * SPDX-FileCopyrightText: 2012 Mark Gaiser <markg85@gmail.com>
 * SPDX-FileCopyrightText: 2026 MrArgparse
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "dolphinfilemetadatawidget.h"

#include "orcadate.h"

#include "dolphin_generalsettings.h"
#include "kitemviews/private/kbaloorolesprovider.h"
#include "kitemviews/private/mediadetailsreader.h"

#include <KFileMetaData/UserMetaData>
#include <KFormat>
#include <KLocalizedString>

#include <QBoxLayout>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThread>

#include <fcntl.h>
#include <sys/stat.h>

namespace
{
/** Breaks a long name or path into lines, after a space or punctuation where there is one. */
QString wrapped(const QString &text)
{
    constexpr qsizetype Width = 60;
    QString out;
    qsizetype start = 0;
    while (text.size() - start > Width) {
        qsizetype end = start + Width;
        for (qsizetype i = end; i > start + Width / 2; --i) {
            if (QStringLiteral(" ._-/,").contains(text.at(i - 1))) {
                end = i;
                break;
            }
        }
        out += text.mid(start, end - start) + QLatin1Char('\n');
        start = end;
    }
    return out + text.mid(start);
}

/** The same, but only where a line is wider than @p width. */
QString wrappedToWidth(const QString &text, const QFontMetrics &metrics, int width)
{
    QString out;
    qsizetype start = 0;
    while (start < text.size() && metrics.horizontalAdvance(text.mid(start)) > width) {
        // The most characters which fit, and at least one
        qsizetype fits = 1;
        qsizetype tooMany = text.size() - start;
        while (tooMany - fits > 1) {
            const qsizetype middle = (fits + tooMany) / 2;
            (metrics.horizontalAdvance(text.mid(start, middle)) > width ? tooMany : fits) = middle;
        }
        qsizetype end = start + fits;
        for (qsizetype i = end; i > start + fits / 2; --i) {
            if (QStringLiteral(" ._-/,").contains(text.at(i - 1))) {
                end = i;
                break;
            }
        }
        if (end < text.size() && text.at(end).isLowSurrogate()) {
            end += end - 1 > start ? -1 : 1; // not through the middle of a character
        }
        out += text.mid(start, end - start) + QLatin1Char('\n');
        start = end;
    }
    return out + text.mid(start);
}

/**
 * Fills lines of at most @p width with the pieces @p separator divides the text into, so that
 * a line ends between two tags or two words. Only a piece too wide by itself is broken.
 */
QString filledToWidth(const QString &text, const QString &separator, const QFontMetrics &metrics, int width)
{
    QStringList lines;
    const QStringList paragraphs = text.split(QLatin1Char('\n'));
    for (const QString &paragraph : paragraphs) {
        const QStringList pieces = paragraph.split(separator);
        QString line;
        for (qsizetype i = 0; i < pieces.size(); ++i) {
            // A comma stays with its tag at the end of a line
            const QString piece = i + 1 < pieces.size() ? pieces.at(i) + separator.trimmed() : pieces.at(i);
            const QString longer = i == 0 ? piece : line + QLatin1Char(' ') + piece;
            if (i > 0 && metrics.horizontalAdvance(longer) > width) {
                lines << line;
                line = piece;
            } else {
                line = longer;
            }
            if (metrics.horizontalAdvance(line) > width) {
                QStringList broken = wrappedToWidth(line, metrics, width).split(QLatin1Char('\n'));
                line = broken.takeLast();
                lines << broken;
            }
        }
        lines << line;
    }
    return lines.join(QLatin1Char('\n'));
}
}

/** A date as the date style in the settings has it. */
static QString dateText(const QDateTime &time)
{
    return OrcaDate::chosen() ? OrcaDate::iso(time) : KFormat().formatRelativeDateTime(time, QLocale::LongFormat);
}

DolphinFileMetaDataWidget::DolphinFileMetaDataWidget(QWidget *parent)
    : QWidget(parent)
    , m_above(new QLabel(this))
    , m_preview(new QLabel(this))
    , m_below(new QLabel(this))
    , m_rule(new QFrame(this))
    , m_body(new QBoxLayout(QBoxLayout::TopToBottom))
{
    auto layout = new QVBoxLayout(this);
    layout->addWidget(m_above);
    layout->addWidget(m_rule);
    layout->addLayout(m_body);
    m_body->addWidget(m_preview, 0, Qt::AlignTop);
    m_body->addWidget(m_below, 1, Qt::AlignTop); // any width to spare is the text's, not a gap beside the preview
    m_rule->setFrameShape(QFrame::HLine);
    m_rule->setForegroundRole(QPalette::Mid);
    m_rule->hide();
    for (QLabel *label : {m_above, m_preview, m_below}) {
        label->setForegroundRole(QPalette::ToolTipText);
    }
    for (QLabel *label : {m_above, m_below}) {
        label->setTextFormat(Qt::RichText);
    }
    m_preview->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    layout->setSizeConstraint(QLayout::SetFixedSize);

    m_patience.setSingleShot(true);
    m_patience.setInterval(700);
    connect(&m_patience, &QTimer::timeout, this, [this] {
        if (!std::exchange(m_finished, true)) {
            Q_EMIT metaDataRequestFinished(m_items);
        }
    });
}

DolphinFileMetaDataWidget::~DolphinFileMetaDataWidget()
{
    forget();
}

void DolphinFileMetaDataWidget::setPreview(const QPixmap &pixmap)
{
    // Kept even where the template shows none: the tooltip manager waits for it
    m_picture = pixmap;
    // The preview's width says how wide the heading may be
    render();
}

void DolphinFileMetaDataWidget::showPreview()
{
    QPixmap shown = m_picture;
    const int edge = qRound(m_pictureEdge * shown.devicePixelRatio());
    if (shown.width() > edge || shown.height() > edge) {
        shown = shown.scaled(edge, edge, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    m_preview->setPixmap(shown);
}

QPixmap DolphinFileMetaDataWidget::preview() const
{
    return m_preview->pixmap(Qt::ReturnByValue);
}

void DolphinFileMetaDataWidget::setName(const QString &name)
{
    m_name = name;
}

QString DolphinFileMetaDataWidget::name() const
{
    return m_name;
}

KFileItemList DolphinFileMetaDataWidget::items() const
{
    return m_items;
}

QString DolphinFileMetaDataWidget::text() const
{
    return m_above->text() + m_below->text();
}

void DolphinFileMetaDataWidget::forget()
{
    ++m_generation;
    m_patience.stop();
    if (!m_awaitedMedia.isEmpty()) {
        MediaDetailsReader::instance().cancel(std::exchange(m_awaitedMedia, QString()));
    }
    if (QProcess *probe = std::exchange(m_probe, nullptr)) {
        drop(probe);
    }
    for (QProcess *process : std::exchange(m_commands, {})) {
        drop(process);
    }
    m_pending = 0;
    m_finished = true;
}

void DolphinFileMetaDataWidget::setItems(const KFileItemList &items)
{
    forget();
    m_items = items;
    m_values.clear();
    if (items.isEmpty()) {
        m_template.clear();
        render();
        return;
    }
    const KFileItem item = items.first();
    m_template = InfoTip::expandStandard(InfoTip::typeOf(item).text, InfoTip::kindOf(item));
    m_finished = false;
    m_pending = 1; // held until everything has been started

    const KFormat format;
    auto date = [&format, &item](KFileItem::FileTimes which) {
        const QDateTime time = item.time(which);
        return time.isValid() ? dateText(time) : QString();
    };
    m_values.insert(QStringLiteral("name"), item.text());
    const QString shownPath = item.localPath().isEmpty() ? item.url().toDisplayString() : item.localPath();
    m_values.insert(QStringLiteral("path"), shownPath);
    m_values.insert(QStringLiteral("folder"), QFileInfo(shownPath).path());
    if (!item.isDir()) {
        m_values.insert(QStringLiteral("extension"), QFileInfo(item.name()).suffix());
    }
    m_values.insert(QStringLiteral("type"), item.mimeComment());
    if (!item.isDir()) {
        m_values.insert(QStringLiteral("size"), format.formatByteSize(item.size()));
    }
    m_values.insert(QStringLiteral("modified"), date(KFileItem::ModificationTime));
    m_values.insert(QStringLiteral("accessed"), date(KFileItem::AccessTime));
    m_values.insert(QStringLiteral("created"), date(KFileItem::CreationTime));
    m_values.insert(QStringLiteral("permissions"), item.permissionsString());

    if (!item.localPath().isEmpty()) {
        gatherInBackground();
        readMedia();
        readStreams();
        runCommands();
    }
    render();
    m_patience.start();
    // Never from within this call, which the tooltip manager does not expect
    QTimer::singleShot(0, this, [this, generation = m_generation] {
        if (generation == m_generation) {
            partFinished();
        }
    });
}

// What needs the disk and may hang with it: tags, and the number of items in a folder
void DolphinFileMetaDataWidget::gatherInBackground()
{
    const KFileItem item = m_items.first();
    const QString path = item.localPath();
    const bool folder = item.isDir();
    const int generation = m_generation;
    ++m_pending;
    QPointer<DolphinFileMetaDataWidget> self(this);
    // Some listings, search results among them, come without these two dates
    const bool needAccessed = m_values.value(QStringLiteral("accessed")).isEmpty() && m_template.contains(QLatin1String("{accessed}"));
    const bool needCreated = m_values.value(QStringLiteral("created")).isEmpty() && m_template.contains(QLatin1String("{created}"));
    QThread *thread = QThread::create([self, path, folder, needAccessed, needCreated, generation] {
        QHash<QString, QString> found;
        if (needAccessed || needCreated) {
            // Asked of the system directly: not every build of Qt knows the time of creation
            struct statx info {
            };
            if (statx(AT_FDCWD, QFile::encodeName(path).constData(), 0, STATX_ATIME | STATX_BTIME, &info) == 0) {
                auto addDate = [&found, &info](const QString &key, unsigned int bit, const statx_timestamp &stamp) {
                    // A share's mount says that it keeps no access times of its own, and the system
                    // then does not vouch for one. It still hands over the server's, as stat() does.
                    if ((info.stx_mask & bit) || (bit == STATX_ATIME && stamp.tv_sec > 0)) {
                        found.insert(key, dateText(QDateTime::fromSecsSinceEpoch(stamp.tv_sec)));
                    }
                };
                if (needAccessed) {
                    addDate(QStringLiteral("accessed"), STATX_ATIME, info.stx_atime);
                }
                if (needCreated) {
                    addDate(QStringLiteral("created"), STATX_BTIME, info.stx_btime);
                }
            }
        }
        const KFileMetaData::UserMetaData data(path);
        found.insert(QStringLiteral("tags"), data.tags().join(QLatin1String(", ")));
        if (const int rating = data.rating(); rating > 0) {
            found.insert(QStringLiteral("rating"), QString(rating / 2, QChar(0x2605)) + (rating % 2 ? QStringLiteral("½") : QString()));
        }
        found.insert(QStringLiteral("comment"), data.userComment());
        if (folder) {
            const int count = QDir(path).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).size();
            const int folders = QDir(path).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size();
            found.insert(QStringLiteral("size"), i18ncp("@item:intable", "%1 item", "%1 items", count));
            found.insert(QStringLiteral("foldercontents"),
                         i18nc("@info folders, files",
                               "%1, %2",
                               i18ncp("@info", "%1 folder", "%1 folders", folders),
                               i18ncp("@info", "%1 file", "%1 files", count - folders)));
        }
        QMetaObject::invokeMethod(qApp, [self, found, generation] {
            if (self && generation == self->m_generation) {
                self->m_values.insert(found);
                self->render();
                self->partFinished();
            }
        });
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void DolphinFileMetaDataWidget::readMedia()
{
    const KFileItem item = m_items.first();
    static const QStringList media{
        QStringLiteral("dimensions"),  QStringLiteral("duration"),   QStringLiteral("videocodec"), QStringLiteral("framerate"), QStringLiteral("aspectratio"),
        QStringLiteral("pixelformat"), QStringLiteral("colorspace"), QStringLiteral("datetaken"),  QStringLiteral("bitrate"),   QStringLiteral("audiocodec"),
        QStringLiteral("title"),       QStringLiteral("artist"),     QStringLiteral("album"),      QStringLiteral("genre"),     QStringLiteral("track"),
        QStringLiteral("year"),        QStringLiteral("author"),     QStringLiteral("publisher"),  QStringLiteral("pages"),     QStringLiteral("cameramake"),
        QStringLiteral("cameramodel"), QStringLiteral("aperture"),   QStringLiteral("exposure"),   QStringLiteral("iso"),       QStringLiteral("focallength")};
    const bool wanted = std::any_of(media.cbegin(), media.cend(), [this](const QString &key) {
        return m_template.contains(QLatin1Char('{') + key + QLatin1Char('}'));
    });
    if (!wanted || item.isDir() || item.mimetype().startsWith(QLatin1String("text/")) || (item.isSlow() && !GeneralSettings::toolTipShareMedia())) {
        return;
    }
    const QString path = item.localPath();
    const qint64 modified = item.time(KFileItem::ModificationTime).toSecsSinceEpoch();
    MediaDetailsReader &reader = MediaDetailsReader::instance();
    KFileMetaData::PropertyMultiMap properties;
    if (reader.lookup(path, modified, item.size(), properties)) {
        addMedia(properties);
        return;
    }
    connect(&reader, &MediaDetailsReader::ready, this, &DolphinFileMetaDataWidget::slotMediaReady, Qt::UniqueConnection);
    ++m_pending;
    m_awaitedMedia = path;
    reader.request(path, modified, item.size());
    reader.prioritize({path}); // ahead of the columns: someone is looking
}

void DolphinFileMetaDataWidget::slotMediaReady(const QString &path)
{
    if (path != m_awaitedMedia) {
        return;
    }
    m_awaitedMedia.clear();
    const KFileItem item = m_items.first();
    KFileMetaData::PropertyMultiMap properties;
    if (MediaDetailsReader::instance().lookup(path, item.time(KFileItem::ModificationTime).toSecsSinceEpoch(), item.size(), properties)) {
        addMedia(properties);
        render();
    }
    partFinished();
}

void DolphinFileMetaDataWidget::addMedia(const KFileMetaData::PropertyMultiMap &properties)
{
    static const QHash<QByteArray, QString> keys{
        {"dimensions", QStringLiteral("dimensions")},
        {"duration", QStringLiteral("duration")},
        {"videoCodec", QStringLiteral("videocodec")},
        {"frameRate", QStringLiteral("framerate")},
        {"aspectRatio", QStringLiteral("aspectratio")},
        {"pixelFormat", QStringLiteral("pixelformat")},
        {"colorSpace", QStringLiteral("colorspace")},
        {"imageDateTime", QStringLiteral("datetaken")},
        {"bitrate", QStringLiteral("bitrate")},
        {"audioCodec", QStringLiteral("audiocodec")},
        {"title", QStringLiteral("title")},
        {"artist", QStringLiteral("artist")},
        {"album", QStringLiteral("album")},
        {"genre", QStringLiteral("genre")},
        {"track", QStringLiteral("track")},
        {"releaseYear", QStringLiteral("year")},
        {"author", QStringLiteral("author")},
        {"publisher", QStringLiteral("publisher")},
        {"pageCount", QStringLiteral("pages")},
    };
    // What the camera wrote, which is not among the columns
    auto camera = [this, &properties](KFileMetaData::Property::Property property, const QString &key, const QString &format) {
        const QVariant value = properties.value(property);
        QString text = value.userType() == QMetaType::Double ? QLocale().toString(value.toDouble(), 'g', 4) : value.toString();
        if (!text.isEmpty()) {
            m_values.insert(key, format.isEmpty() ? text : format.arg(text));
        }
    };
    camera(KFileMetaData::Property::Manufacturer, QStringLiteral("cameramake"), QString());
    camera(KFileMetaData::Property::Model, QStringLiteral("cameramodel"), QString());
    camera(KFileMetaData::Property::PhotoFNumber, QStringLiteral("aperture"), QStringLiteral("f/%1"));
    camera(KFileMetaData::Property::PhotoExposureTime, QStringLiteral("exposure"), QStringLiteral("%1 s"));
    camera(KFileMetaData::Property::PhotoISOSpeedRatings, QStringLiteral("iso"), QString());
    camera(KFileMetaData::Property::PhotoFocalLength, QStringLiteral("focallength"), QStringLiteral("%1 mm"));

    // Videos and documents carry the date they were made under another name than photos do
    const QVariant made = properties.value(KFileMetaData::Property::CreationDate);
    const QDateTime madeAt = made.toDateTime();
    if (const QString text = madeAt.isValid() ? dateText(madeAt.toLocalTime()) : made.toString(); !text.isEmpty()) {
        m_values.insert(QStringLiteral("datetaken"), text);
    }

    QSet<QByteArray> roles(keys.keyBegin(), keys.keyEnd());
    roles << "width" << "height";
    const auto values = KBalooRolesProvider::instance().roleValues(properties, m_items.first().localPath(), roles);
    for (const auto &[role, value] : values) {
        const QString key = keys.value(role);
        if (role == "dimensions") {
            const QSize size = value.toSize();
            if (!size.isEmpty()) {
                m_values.insert(key, QStringLiteral("%1 × %2").arg(size.width()).arg(size.height()));
            }
        } else if (!key.isEmpty()) {
            m_values.insert(key, value.userType() == QMetaType::QDateTime ? dateText(value.toDateTime()) : value.toString());
        }
    }
}

// Languages, channels and sample rate are not among what KDE's readers give: ffprobe has them
void DolphinFileMetaDataWidget::readStreams()
{
    const KFileItem item = m_items.first();
    const bool wanted = m_template.contains(QLatin1String("{audiolanguages}")) || m_template.contains(QLatin1String("{audiochannels}"))
        || m_template.contains(QLatin1String("{samplerate}"));
    const bool audible = item.mimetype().startsWith(QLatin1String("video/")) || item.mimetype().startsWith(QLatin1String("audio/"));
    const QString ffprobe = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
    if (!wanted || !audible || ffprobe.isEmpty() || (item.isSlow() && !GeneralSettings::toolTipShareMedia())) {
        return;
    }
    ++m_pending;
    m_probe = new QProcess(this);
    connect(m_probe, &QProcess::finished, this, [this] {
        QProcess *probe = std::exchange(m_probe, nullptr);
        const auto streams = QJsonDocument::fromJson(probe->readAllStandardOutput()).object().value(QLatin1String("streams")).toArray();
        probe->deleteLater();
        QStringList languages;
        QStringList channels;
        QStringList rates;
        for (const auto &value : streams) {
            const QJsonObject stream = value.toObject();
            const QString language = stream.value(QLatin1String("tags")).toObject().value(QLatin1String("language")).toString();
            if (!language.isEmpty() && language != QLatin1String("und")) {
                languages << language;
            }
            if (const int count = stream.value(QLatin1String("channels")).toInt(); count > 0) {
                channels << QString::number(count);
            }
            if (const int rate = stream.value(QLatin1String("sample_rate")).toString().toInt(); rate > 0) {
                rates << i18nc("@info sample rate", "%1 kHz", QLocale().toString(rate / 1000.0, 'g', 4));
            }
        }
        channels.removeDuplicates();
        rates.removeDuplicates();
        m_values.insert(QStringLiteral("audiolanguages"), languages.join(QLatin1String(", ")));
        m_values.insert(QStringLiteral("audiochannels"), channels.join(QLatin1String(", ")));
        m_values.insert(QStringLiteral("samplerate"), rates.join(QLatin1String(", ")));
        render();
        partFinished();
    });
    m_probe->start(ffprobe,
                   {QStringLiteral("-v"),
                    QStringLiteral("quiet"),
                    QStringLiteral("-of"),
                    QStringLiteral("json"),
                    QStringLiteral("-select_streams"),
                    QStringLiteral("a"),
                    QStringLiteral("-show_entries"),
                    QStringLiteral("stream=channels,sample_rate:stream_tags=language"),
                    QStringLiteral("file:") + item.localPath()});
}

// The user's own commands, with the file as $1. Its name is never put into the script itself.
void DolphinFileMetaDataWidget::runCommands()
{
    const QString path = m_items.first().localPath();
    const QStringList commands = InfoTip::commands(m_template);
    for (const QString &command : commands) {
        auto process = new QProcess(this);
        m_commands.append(process);
        ++m_pending;
        process->setStandardErrorFile(QProcess::nullDevice());
        process->setWorkingDirectory(QFileInfo(path).path());
        connect(process, &QProcess::finished, this, [this, process, command] {
            const QString output = QString::fromLocal8Bit(process->read(4000)).trimmed();
            m_values.insert(QLatin1String("command:") + command, output.section(QLatin1Char('\n'), 0, 9));
            m_commands.removeOne(process);
            process->deleteLater();
            render();
            partFinished();
        });
        QTimer::singleShot(30000, process, &QProcess::kill); // checksums and folder sizes take a while
        process->start(QStringLiteral("bash"), {QStringLiteral("-c"), command, QStringLiteral("orca"), path});
    }
}

/** Lets a program end by itself: one stuck on a share must not be waited for. */
void DolphinFileMetaDataWidget::drop(QProcess *process)
{
    process->disconnect(this);
    process->setParent(nullptr);
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
    process->kill();
    if (process->state() == QProcess::NotRunning) {
        process->deleteLater();
    }
}

void DolphinFileMetaDataWidget::render()
{
    static const QRegularExpression token(QStringLiteral("\\{thumbnail(?::(left|right))?(?::([0-9]{1,4}))?\\}"));
    const QRegularExpressionMatch place = token.match(m_template);
    const bool shown = place.hasMatch();
    const QString side = place.captured(1);
    m_pictureEdge = place.captured(2).isEmpty() ? 256 : qBound(32, place.captured(2).toInt(), 512);
    showPreview();

    // Tags and comments take the width the other rows give the tooltip, or a fair one if those
    // are narrow. Measured without them first.
    const QFontMetrics plain(m_below->font());
    QFont bold = m_above->font();
    bold.setBold(true);
    const QFontMetrics metrics(bold);
    QHash<QString, QString> others = m_values;
    others.remove(QStringLiteral("tags"));
    others.remove(QStringLiteral("comment"));
    m_below->setText(InfoTip::render(shown ? m_template.mid(place.capturedEnd()) : m_template, others));
    const int beyondLabel = m_below->sizeHint().width() - metrics.horizontalAdvance(QStringLiteral("Audio Channels:  "));
    const int valueRoom = std::max(beyondLabel, 360);

    auto withValues = [this, &plain, valueRoom](const QString &text, const auto &wrap) {
        QHash<QString, QString> values = m_values;
        for (const char *key : {"name", "path", "folder", "tags", "comment"}) {
            const auto it = values.find(QLatin1String(key));
            if (it == values.end()) {
                continue;
            }
            if (*key == 't') {
                *it = filledToWidth(*it, QStringLiteral(", "), plain, valueRoom);
            } else if (*key == 'c') {
                *it = filledToWidth(*it, QStringLiteral(" "), plain, valueRoom);
            } else {
                *it = wrap(*it);
            }
        }
        return InfoTip::render(text, values);
    };
    const QString below = shown ? withValues(m_template.mid(place.capturedEnd()), wrapped) : QString();

    const bool beside = !side.isEmpty();
    m_body->setDirection(side == QLatin1String("left")        ? QBoxLayout::LeftToRight
                             : side == QLatin1String("right") ? QBoxLayout::RightToLeft
                                                              : QBoxLayout::TopToBottom);
    m_body->setSpacing(beside ? 16 : -1);
    m_below->setText(below);
    m_below->setVisible(!below.isEmpty());
    m_preview->setVisible(shown);

    // What comes before the preview is as wide as the tooltip turns out to be, so its long names
    // break only where they are wider than that, or than a fair width for a narrow tooltip
    int across = 0;
    if (shown) {
        const int picture = m_preview->sizeHint().width();
        const int text = below.isEmpty() ? 0 : m_below->sizeHint().width();
        across = beside ? picture + text + (text ? 16 : 0) : std::max(picture, text);
    }
    const int room = std::max(across, 600) - 8;
    QString above = withValues(shown ? m_template.left(place.capturedStart()) : m_template, [&metrics, room](const QString &text) {
        return wrappedToWidth(text, metrics, room);
    });

    // With the preview beside the text, what comes before it is a heading over the two
    m_above->setAlignment((beside ? Qt::AlignHCenter : Qt::AlignLeft) | Qt::AlignVCenter);
    if (beside) {
        // The rows are a table, which the label's alignment does not move
        above.replace(QLatin1String("<table "), QLatin1String("<table align=\"center\" "));
    }
    m_above->setText(above);
    m_above->setVisible(!above.isEmpty());
    m_rule->setVisible(beside && !above.isEmpty());
}

void DolphinFileMetaDataWidget::partFinished()
{
    adjustSize();
    if (isVisible()) {
        window()->adjustSize();
    }
    if (--m_pending <= 0 && !std::exchange(m_finished, true)) {
        m_patience.stop();
        Q_EMIT metaDataRequestFinished(m_items);
    }
}

#include "moc_dolphinfilemetadatawidget.cpp"
