/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "protocol.h"

#include <KFileMetaData/TypeInfo>
#include <KIO/WorkerBase>
#include <KLocalizedString>

#include <QCoreApplication>
#include <QDate>
#include <QFile>
#include <QLocalSocket>
#include <QMimeDatabase>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>

#include <sys/stat.h>

/**
 * Turns orcasearch:?search=…&url=… into a list of files. The searching is done
 * inside Orca, which keeps the file lists; this worker asks Orca for matching
 * paths and looks up what the view wants to know about them.
 */
class SearchWorker : public KIO::WorkerBase
{
public:
    using KIO::WorkerBase::WorkerBase;

    KIO::WorkerResult listDir(const QUrl &url) override;
    KIO::WorkerResult stat(const QUrl &url) override;

private:
};

namespace
{
bool isOfType(const QString &mime, KFileMetaData::Type::Type type)
{
    auto contains = [&mime](std::initializer_list<QLatin1String> parts) {
        return std::any_of(parts.begin(), parts.end(), [&mime](QLatin1String part) {
            return mime.contains(part);
        });
    };
    using namespace Qt::StringLiterals;
    switch (type) {
    case KFileMetaData::Type::Audio:
        return mime.startsWith("audio/"_L1);
    case KFileMetaData::Type::Video:
        return mime.startsWith("video/"_L1);
    case KFileMetaData::Type::Image:
        return mime.startsWith("image/"_L1);
    case KFileMetaData::Type::Text:
        return mime.startsWith("text/"_L1);
    case KFileMetaData::Type::Archive:
        return contains({"zip"_L1, "-tar"_L1, "compressed"_L1, "x-7z"_L1, "rar"_L1, "x-xz"_L1, "x-bzip"_L1, "zstd"_L1});
    case KFileMetaData::Type::Spreadsheet:
        return contains({"spreadsheet"_L1, "ms-excel"_L1, "text/csv"_L1});
    case KFileMetaData::Type::Presentation:
        return contains({"presentation"_L1, "ms-powerpoint"_L1});
    case KFileMetaData::Type::Document:
        return mime.startsWith("text/"_L1)
            || contains({"pdf"_L1,
                         "opendocument"_L1,
                         "officedocument"_L1,
                         "msword"_L1,
                         "ms-excel"_L1,
                         "ms-powerpoint"_L1,
                         "epub"_L1,
                         "rtf"_L1,
                         "spreadsheet"_L1,
                         "presentation"_L1});
    default:
        return true;
    }
}
} // namespace

KIO::WorkerResult SearchWorker::stat(const QUrl &url)
{
    KIO::UDSEntry entry;
    entry.fastInsert(KIO::UDSEntry::UDS_NAME, QStringLiteral("."));
    entry.fastInsert(KIO::UDSEntry::UDS_FILE_TYPE, S_IFDIR);
    entry.fastInsert(KIO::UDSEntry::UDS_ACCESS, 0500);
    entry.fastInsert(KIO::UDSEntry::UDS_URL, url.url());
    statEntry(entry);
    return KIO::WorkerResult::pass();
}

KIO::WorkerResult SearchWorker::listDir(const QUrl &url)
{
    const QUrlQuery query(url);
    auto value = [&query](const QString &key) {
        return query.queryItemValue(key, QUrl::FullyDecoded);
    };

    const QUrl folderUrl = QUrl::fromUserInput(value(QStringLiteral("url")), QString(), QUrl::AssumeLocalFile);
    QString folder = folderUrl.isLocalFile() ? folderUrl.toLocalFile() : QString();
    if (folder == QLatin1String("/")) {
        folder.clear(); // "Everywhere"
    }
    const QDate since = QDate::fromString(value(QStringLiteral("since")), Qt::ISODate);
    const QString typeName = value(QStringLiteral("type"));
    const bool onlyFolders = typeName == QLatin1String("Folder");
    const bool onlyFiles = typeName == QLatin1String("Files");
    const bool onlyApplications = typeName == QLatin1String("Applications");
    const auto type = typeName.isEmpty() || onlyFiles || onlyApplications ? KFileMetaData::Type::Empty : KFileMetaData::TypeInfo::fromName(typeName).type();
    const unsigned options = value(QStringLiteral("match")).toUInt();
    const bool regex = options & 8; // FileIndex::Regex
    QString term = value(QStringLiteral("search"));
    if (term.isEmpty()) {
        term = regex ? QStringLiteral(".") : QStringLiteral("*"); // Only filters were chosen
    } else if (regex && !QRegularExpression(term).isValid()) {
        warning(i18n("Not a valid regular expression: %1", QRegularExpression(term).errorString()));
        return KIO::WorkerResult::pass();
    }
    QMimeDatabase mimeDatabase;

    QLocalSocket socket;
    socket.connectToServer(qEnvironmentVariable(Search::Protocol::SocketVariable));
    if (!socket.waitForConnected(5000)) {
        return KIO::WorkerResult::fail(KIO::ERR_WORKER_DEFINED, i18n("This search can only be opened in Orca."));
    }

    auto send = [&socket](char what, const QByteArray &data) {
        const quint32 length = data.size();
        socket.write(&what, 1);
        socket.write(reinterpret_cast<const char *>(&length), sizeof(length));
        socket.write(data);
    };
    send(Search::Protocol::Folder, QFile::encodeName(folder));
    send(Search::Protocol::Term, term.toUtf8());
    send(Search::Protocol::Options, QByteArray::number(options));
    // Views decide themselves whether to show hidden files
    send(Search::Protocol::Hidden, value(QStringLiteral("hidden")) == QLatin1String("yes") ? "1" : "0");
    send(Search::Protocol::Go, QByteArray());
    socket.flush();

    KIO::UDSEntry dot;
    dot.fastInsert(KIO::UDSEntry::UDS_NAME, QStringLiteral("."));
    dot.fastInsert(KIO::UDSEntry::UDS_FILE_TYPE, S_IFDIR);
    dot.fastInsert(KIO::UDSEntry::UDS_ACCESS, 0500);
    listEntry(dot);

    QByteArray buffer;
    const qint64 earliest = since.isValid() ? since.startOfDay().toSecsSinceEpoch() : 0;
    while (!wasKilled()) {
        qsizetype used = 0;
        KIO::UDSEntryList entries;
        while (buffer.size() - used >= 5) {
            quint32 length;
            memcpy(&length, buffer.constData() + used + 1, sizeof(length));
            if (buffer.size() - used < 5 + qsizetype(length)) {
                break;
            }
            const char what = buffer.at(used);
            const char *data = buffer.constData() + used + 5;
            used += 5 + length;
            if (what == Search::Protocol::End) {
                listEntries(entries);
                return KIO::WorkerResult::pass();
            }

            Search::Protocol::MatchInfo info;
            if (length <= sizeof(info)) {
                continue;
            }
            memcpy(&info, data, sizeof(info));
            const QString path = QFile::decodeName(QByteArray(data + sizeof(info), length - sizeof(info)));
            const bool isDir = S_ISDIR(info.mode);
            if (since.isValid() && info.modified < earliest) {
                continue;
            }
            if (onlyFolders ? !isDir : isDir && (onlyFiles || onlyApplications || type != KFileMetaData::Type::Empty)) {
                continue;
            }
            if (onlyApplications || (type != KFileMetaData::Type::Empty && type != KFileMetaData::Type::Folder)) {
                // .ts is also Qt's name for translation files, but here it means video
                const QString mime = path.endsWith(QLatin1String(".ts"), Qt::CaseInsensitive)
                    ? QStringLiteral("video/mp2t")
                    : mimeDatabase.mimeTypeForFile(path, QMimeDatabase::MatchExtension).name();
                if (onlyApplications ? mime != QLatin1String("application/x-desktop") && !mime.contains(QLatin1String("appimage")) : !isOfType(mime, type)) {
                    continue;
                }
            }

            KIO::UDSEntry entry;
            entry.reserve(9);
            entry.fastInsert(KIO::UDSEntry::UDS_NAME, path.section(QLatin1Char('/'), -1));
            entry.fastInsert(KIO::UDSEntry::UDS_URL, QUrl::fromLocalFile(path).url());
            entry.fastInsert(KIO::UDSEntry::UDS_LOCAL_PATH, path);
            entry.fastInsert(KIO::UDSEntry::UDS_FILE_TYPE, info.mode & S_IFMT);
            entry.fastInsert(KIO::UDSEntry::UDS_ACCESS, info.mode & 07777);
            entry.fastInsert(KIO::UDSEntry::UDS_SIZE, info.size);
            entry.fastInsert(KIO::UDSEntry::UDS_MODIFICATION_TIME, info.modified);
            if (info.isLink) {
                entry.fastInsert(KIO::UDSEntry::UDS_LINK_DEST, QFile::symLinkTarget(path));
            }
            entries.append(entry);
        }
        buffer.remove(0, used);
        if (!entries.isEmpty()) {
            listEntries(entries);
        }
        if (socket.bytesAvailable() == 0 && !socket.waitForReadyRead(100)) {
            if (socket.state() != QLocalSocket::ConnectedState && socket.bytesAvailable() == 0) {
                break;
            }
            continue;
        }
        buffer += socket.readAll();
    }
    return KIO::WorkerResult::pass();
}

class KIOPluginForMetaData : public QObject
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.kde.kio.worker.orcasearch" FILE "orcasearch.json")
};

extern "C" Q_DECL_EXPORT int kdemain(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("kio_orcasearch"));
    KLocalizedString::setApplicationDomain("dolphin");
    if (argc != 4) {
        return -1;
    }
    SearchWorker worker("orcasearch", argv[2], argv[3]);
    worker.dispatchLoop();
    return 0;
}

#include "worker.moc"
