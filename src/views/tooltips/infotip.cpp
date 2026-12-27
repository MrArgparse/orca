/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "infotip.h"

#include <KConfigGroup>
#include <KFileItem>
#include <KLocalizedString>
#include <KSharedConfig>

#include <QRegularExpression>

namespace
{
const char *const Keys[InfoTip::KindCount] = {"AllFiles", "Folders", "Videos", "Music", "Images", "Documents", "Archives", "Programs"};

KConfigGroup settingsGroup()
{
    return KSharedConfig::openConfig()->group(QStringLiteral("InfoTips"));
}

/** A style that is open where one cell ends goes on in the next. */
struct Style {
    QString name;
    QString open;
    QString close;
};

QString opening(const QList<Style> &styles)
{
    QString tags;
    for (const Style &style : styles) {
        tags += style.open;
    }
    return tags;
}

QString closing(const QList<Style> &styles)
{
    QString tags;
    for (auto it = styles.crbegin(); it != styles.crend(); ++it) {
        tags += it->close;
    }
    return tags;
}

/** Escapes @p text, but turns the style tags into rich text, and keeps track of those left open. */
QString markUp(const QString &text, QList<Style> &open)
{
    static const QRegularExpression tag(QStringLiteral("<(/?)(b|i|u|s|big|small|color)(?:=(#[0-9a-fA-F]{6}|#[0-9a-fA-F]{3}|[a-zA-Z]+))?>"));
    QString out;
    qsizetype last = 0;
    auto matches = tag.globalMatch(text);
    while (matches.hasNext()) {
        const auto match = matches.next();
        out += text.mid(last, match.capturedStart() - last).toHtmlEscaped();
        last = match.capturedEnd();
        const QString name = match.captured(2);
        if (match.captured(1).isEmpty()) {
            Style style{name, QStringLiteral("<%1>").arg(name), QStringLiteral("</%1>").arg(name)};
            if (name == QLatin1String("color")) {
                style.open = QStringLiteral("<span style=\"color:%1\">").arg(match.captured(3));
                style.close = QStringLiteral("</span>");
            } else if (name == QLatin1String("big") || name == QLatin1String("small")) {
                style.open = QStringLiteral("<span style=\"font-size:%1\">").arg(name == QLatin1String("big") ? QStringLiteral("large") : name);
                style.close = QStringLiteral("</span>");
            }
            out += style.open;
            open << style;
        } else {
            for (qsizetype i = open.size() - 1; i >= 0; --i) {
                if (open.at(i).name == name) {
                    out += closing(open);
                    open.removeAt(i);
                    out += opening(open);
                    break;
                }
            }
        }
    }
    return out + text.mid(last).toHtmlEscaped();
}
}

namespace InfoTip
{
QList<Field> fields()
{
    const QString path = i18nc("@title:menu", "Name and Path");
    const QString date = i18nc("@title:menu", "Date and Time");
    const QString size = i18nc("@title:menu", "Size and Count");
    const QString general = i18nc("@title:menu", "General");
    const QString document = i18nc("@title:menu", "Documents");
    const QString movie = i18nc("@title:menu", "Movies");
    const QString music = i18nc("@title:menu", "Music");
    const QString dimensions = i18nc("@title:menu", "Picture Dimensions");
    const QString camera = i18nc("@title:menu", "Picture Metadata");
    return {
        {QStringLiteral("name"), i18nc("@label", "Name"), path},
        {QStringLiteral("path"), i18nc("@label", "Full Path"), path},
        {QStringLiteral("folder"), i18nc("@label", "Folder"), path},
        {QStringLiteral("extension"), i18nc("@label", "Extension"), path},
        {QStringLiteral("modified"), i18nc("@label", "Modified"), date},
        {QStringLiteral("accessed"), i18nc("@label", "Accessed"), date},
        {QStringLiteral("created"), i18nc("@label", "Created"), date},
        {QStringLiteral("size"), i18nc("@label", "Size"), size},
        {QStringLiteral("type"), i18nc("@label", "Type"), general},
        {QStringLiteral("permissions"), i18nc("@label", "Permissions"), general},
        {QStringLiteral("tags"), i18nc("@label", "Tags"), general},
        {QStringLiteral("rating"), i18nc("@label", "Rating"), general},
        {QStringLiteral("comment"), i18nc("@label", "Comment"), general},
        {QStringLiteral("title"), i18nc("@label", "Title"), document},
        {QStringLiteral("author"), i18nc("@label", "Author"), document},
        {QStringLiteral("publisher"), i18nc("@label", "Publisher"), document},
        {QStringLiteral("pages"), i18nc("@label", "Page Count"), document},
        {QStringLiteral("duration"), i18nc("@label", "Duration"), movie},
        {QStringLiteral("videocodec"), i18nc("@label", "Video Codec"), movie},
        {QStringLiteral("framerate"), i18nc("@label", "Frame Rate"), movie},
        {QStringLiteral("aspectratio"), i18nc("@label", "Aspect Ratio"), movie},
        {QStringLiteral("pixelformat"), i18nc("@label", "Pixel Format"), movie},
        {QStringLiteral("colorspace"), i18nc("@label", "Color Space"), movie},
        {QStringLiteral("audiocodec"), i18nc("@label", "Audio Codec"), music},
        {QStringLiteral("audiochannels"), i18nc("@label", "Audio Channels"), music},
        {QStringLiteral("audiolanguages"), i18nc("@label", "Audio Languages"), music},
        {QStringLiteral("samplerate"), i18nc("@label", "Sample Rate"), music},
        {QStringLiteral("bitrate"), i18nc("@label", "Bitrate"), music},
        {QStringLiteral("artist"), i18nc("@label", "Artist"), music},
        {QStringLiteral("album"), i18nc("@label", "Album"), music},
        {QStringLiteral("genre"), i18nc("@label", "Genre"), music},
        {QStringLiteral("track"), i18nc("@label", "Track"), music},
        {QStringLiteral("year"), i18nc("@label", "Release Year"), music},
        {QStringLiteral("dimensions"), i18nc("@label", "Dimensions"), dimensions},
        {QStringLiteral("datetaken"), i18nc("@label", "Creation Date"), camera},
        {QStringLiteral("cameramake"), i18nc("@label", "Camera Make"), camera},
        {QStringLiteral("cameramodel"), i18nc("@label", "Camera Model"), camera},
        {QStringLiteral("aperture"), i18nc("@label", "Aperture"), camera},
        {QStringLiteral("exposure"), i18nc("@label", "Exposure Time"), camera},
        {QStringLiteral("iso"), i18nc("@label", "ISO"), camera},
        {QStringLiteral("focallength"), i18nc("@label", "Focal Length"), camera},
        // These stand by themselves at the end of the menu
        {QStringLiteral("foldercontents"), i18nc("@label", "Folder Contents"), QString()},
        {QStringLiteral("thumbnail:left"), i18nc("@label", "Thumbnail on the Left"), QString()},
        {QStringLiteral("thumbnail:right"), i18nc("@label", "Thumbnail on the Right"), QString()},
        {QStringLiteral("thumbnail"), i18nc("@label", "Thumbnail Between Lines"), QString()},
        {QStringLiteral("standard"), i18nc("@label", "Standard Details"), QString()},
    };
}

QString kindName(Kind kind)
{
    switch (kind) {
    case Folders:
        return i18nc("@item:inlistbox", "Folders");
    case Videos:
        return i18nc("@item:inlistbox", "Videos");
    case Music:
        return i18nc("@item:inlistbox", "Music");
    case Images:
        return i18nc("@item:inlistbox", "Images");
    case Documents:
        return i18nc("@item:inlistbox", "Documents");
    case Archives:
        return i18nc("@item:inlistbox", "Archives");
    case Programs:
        return i18nc("@item:inlistbox", "Programs");
    default:
        return i18nc("@item:inlistbox", "All files");
    }
}

Kind kindOf(const KFileItem &item)
{
    if (item.isDir()) {
        return Folders;
    }
    const QString mime = item.mimetype();
    if (mime.startsWith(QLatin1String("video/"))) {
        return Videos;
    }
    if (mime.startsWith(QLatin1String("audio/"))) {
        return Music;
    }
    if (mime.startsWith(QLatin1String("image/"))) {
        return Images;
    }
    if ((mime.startsWith(QLatin1String("text/")) && !mime.contains(QLatin1String("x-shellscript"))) || mime == QLatin1String("application/pdf")
        || mime == QLatin1String("application/msword") || mime == QLatin1String("application/epub+zip") || mime.contains(QLatin1String("officedocument"))
        || mime.contains(QLatin1String("opendocument")) || mime.startsWith(QLatin1String("application/vnd.ms-"))) {
        return Documents;
    }
    static const QStringList archives{QStringLiteral("zip"),
                                      QStringLiteral("x-7z"),
                                      QStringLiteral("x-tar"),
                                      QStringLiteral("x-compressed-tar"),
                                      QStringLiteral("x-rar"),
                                      QStringLiteral("vnd.rar"),
                                      QStringLiteral("gzip"),
                                      QStringLiteral("x-xz"),
                                      QStringLiteral("x-bzip"),
                                      QStringLiteral("zstd"),
                                      QStringLiteral("x-cd-image"),
                                      QStringLiteral("x-iso9660"),
                                      QStringLiteral("java-archive")};
    if (std::any_of(archives.cbegin(), archives.cend(), [&mime](const QString &part) {
            return mime.contains(part);
        })) {
        return Archives;
    }
    static const QStringList programs{QStringLiteral("x-executable"),
                                      QStringLiteral("x-sharedlib"),
                                      QStringLiteral("x-pie-executable"),
                                      QStringLiteral("appimage"),
                                      QStringLiteral("x-shellscript"),
                                      QStringLiteral("x-desktop"),
                                      QStringLiteral("x-ms-dos-executable"),
                                      QStringLiteral("x-msdownload")};
    if (std::any_of(programs.cbegin(), programs.cend(), [&mime](const QString &part) {
            return mime.contains(part);
        })) {
        return Programs;
    }
    return AllFiles;
}

QString defaultTemplate(Kind kind)
{
    QHash<QString, QString> labels;
    const auto all = fields();
    for (const Field &field : all) {
        labels.insert(field.key, field.label);
    }
    auto line = [&labels](const QString &left, const QString &right = QString()) -> QString { // not a string builder: it would refer to the local
        QString text = QStringLiteral("<b>%1:</b>  {%2}").arg(labels.value(left), left);
        if (!right.isEmpty()) {
            text += QStringLiteral("    <b>%1:</b>  {%2}").arg(labels.value(right), right);
        }
        return text + QLatin1Char('\n');
    };
    QString text = QStringLiteral("<b>{name}</b>\n{thumbnail:left}\n");
    for (const char *key : {"size", "type", "modified", "accessed", "created", "tags", "rating", "comment"}) {
        text += line(QLatin1String(key));
    }
    // Two to a line: pictures on the left and sound on the right, as Directory Opus has it
    if (kind == Videos) {
        text += QLatin1Char('\n') + line(QStringLiteral("videocodec"), QStringLiteral("audiocodec"))
            + line(QStringLiteral("dimensions"), QStringLiteral("audiochannels")) + line(QStringLiteral("duration"), QStringLiteral("audiolanguages"))
            + line(QStringLiteral("framerate"), QStringLiteral("samplerate")) + line(QStringLiteral("bitrate"), QStringLiteral("aspectratio"))
            + line(QStringLiteral("pixelformat"), QStringLiteral("colorspace")) + line(QStringLiteral("datetaken"));
    } else if (kind == Music) {
        text += QLatin1Char('\n') + line(QStringLiteral("title")) + line(QStringLiteral("artist")) + line(QStringLiteral("album"))
            + line(QStringLiteral("genre"), QStringLiteral("year")) + line(QStringLiteral("track"), QStringLiteral("duration"))
            + line(QStringLiteral("bitrate"), QStringLiteral("samplerate")) + line(QStringLiteral("audiochannels"));
    } else if (kind == Images) {
        text += QLatin1Char('\n') + line(QStringLiteral("dimensions")) + line(QStringLiteral("datetaken"))
            + line(QStringLiteral("cameramake"), QStringLiteral("cameramodel")) + line(QStringLiteral("aperture"), QStringLiteral("exposure"))
            + line(QStringLiteral("iso"), QStringLiteral("focallength"));
    } else if (kind == Documents) {
        text += QLatin1Char('\n') + line(QStringLiteral("title")) + line(QStringLiteral("author")) + line(QStringLiteral("pages"));
    } else if (kind == Folders) {
        text += line(QStringLiteral("foldercontents"));
    }
    return text;
}

QList<Type> types()
{
    const KConfigGroup config = settingsGroup();
    QList<Type> all;
    auto read = [&config, &all](Type type, const QString &fallback) {
        type.text = config.readEntry(QLatin1String("Template") + type.id, fallback);
        type.off = config.readEntry(QLatin1String("NoTip") + type.id, false);
        all << type;
    };
    for (int kind = 0; kind < KindCount; ++kind) {
        read({QLatin1String(Keys[kind]), kindName(Kind(kind)), {}, {}, false, false}, defaultTemplate(Kind(kind)));
    }
    const QStringList own = config.readEntry("OwnTypes", QStringList());
    for (const QString &id : own) {
        read({id, config.readEntry(QLatin1String("Name") + id, QString()), config.readEntry(QLatin1String("Extensions") + id, QStringList()), {}, false, true},
             defaultTemplate(AllFiles));
    }
    return all;
}

Type typeOf(const KFileItem &item)
{
    const QList<Type> all = types();
    if (!item.isDir()) {
        const QString name = item.name().toLower();
        for (qsizetype i = KindCount; i < all.size(); ++i) {
            for (const QString &extension : all.at(i).extensions) {
                if (name.endsWith(QLatin1Char('.') + extension.toLower())) {
                    return all.at(i);
                }
            }
        }
    }
    return all.at(kindOf(item));
}

void store(const QList<Type> &types)
{
    KConfigGroup config = settingsGroup();
    config.deleteGroup(); // what was removed leaves nothing behind
    QStringList own;
    for (qsizetype i = 0; i < types.size(); ++i) {
        const Type &type = types.at(i);
        const QString fallback = defaultTemplate(!type.custom && i < KindCount ? Kind(i) : AllFiles);
        if (type.text != fallback) {
            config.writeEntry(QLatin1String("Template") + type.id, type.text);
        }
        if (type.off) {
            config.writeEntry(QLatin1String("NoTip") + type.id, true);
        }
        if (type.custom) {
            own << type.id;
            config.writeEntry(QLatin1String("Name") + type.id, type.name);
            config.writeEntry(QLatin1String("Extensions") + type.id, type.extensions);
        }
    }
    if (!own.isEmpty()) {
        config.writeEntry("OwnTypes", own);
    }
    config.sync();
}

QStringList commands(const QString &text)
{
    // One to a line; it ends at the last brace there, so that the command can have braces of its own
    static const QRegularExpression command(QStringLiteral("\\{command:(.*)\\}"));
    QStringList found;
    auto matches = command.globalMatch(text);
    while (matches.hasNext()) {
        found << matches.next().captured(1);
    }
    return found;
}

QString expandStandard(const QString &text, Kind kind)
{
    if (!text.contains(QLatin1String("{standard}"))) {
        return text;
    }
    // The built-in rows of this kind, without the name and the thumbnail above them
    QString rows = defaultTemplate(kind);
    rows.remove(QStringLiteral("<b>{name}</b>\n{thumbnail:left}\n"));
    QString expanded = text;
    return expanded.replace(QStringLiteral("{standard}"), rows.trimmed());
}

QString render(const QString &text, const QHash<QString, QString> &values)
{
    static const QRegularExpression field(QStringLiteral("\\{([a-z]+|command:.*)\\}"));
    static const QRegularExpression column(QStringLiteral("\\t+| {2,}"));
    QSet<QString> known;
    const auto all = fields();
    for (const Field &f : all) {
        known.insert(f.key);
    }

    QList<Style> styles;
    auto fill = [&](const QString &part, int &found, int &filled, bool &worded) -> QString {
        QString out = opening(styles);
        qsizetype last = 0;
        auto matches = field.globalMatch(part);
        while (matches.hasNext()) {
            const auto match = matches.next();
            const QString key = match.captured(1);
            if (!known.contains(key) && !key.startsWith(QLatin1String("command:"))) {
                continue; // left as written
            }
            const QString before = part.mid(last, match.capturedStart() - last);
            out += markUp(before, styles);
            const QString value = values.value(key);
            ++found;
            filled += !value.isEmpty();
            out += value.toHtmlEscaped().replace(QLatin1Char('\n'), QLatin1String("<br>"));
            last = match.capturedEnd();
        }
        out += markUp(part.mid(last), styles);
        // A cell of nothing but tags is nothing to show
        static const QRegularExpression tags(QStringLiteral("</?(b|i|u|s|big|small|color)(=[#a-zA-Z0-9]+)?>"));
        worded = worded || !QString(part).remove(tags).trimmed().isEmpty();
        return out + closing(styles);
    };

    struct Row {
        QStringList cells; // none: an empty line
    };
    QList<Row> rows;
    qsizetype columns = 1;
    bool gap = false;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty()) {
            gap = !rows.isEmpty();
            continue;
        }
        // A command keeps its spaces: its line is one cell unless the columns are set apart outside it
        QStringList parts;
        if (trimmed.contains(QLatin1String("{command:"))) {
            const qsizetype at = trimmed.indexOf(QLatin1String("{command:"));
            const auto split = column.match(trimmed);
            if (split.hasMatch() && split.capturedStart() < at) {
                parts << trimmed.left(split.capturedStart()) << trimmed.mid(split.capturedEnd());
            } else {
                parts << trimmed;
            }
        } else {
            parts = trimmed.split(column, Qt::SkipEmptyParts);
        }

        // Label and value go together; a pair whose fields are all empty is left out
        Row row;
        for (qsizetype i = 0; i < parts.size(); i += 2) {
            int found = 0;
            int filled = 0;
            bool worded = false;
            QStringList pair{fill(parts.at(i), found, filled, worded)};
            if (i + 1 < parts.size()) {
                pair << fill(parts.at(i + 1), found, filled, worded);
            }
            if (worded && (found == 0 || filled > 0)) {
                row.cells << pair;
            }
        }
        if (row.cells.isEmpty()) {
            continue;
        }
        if (std::exchange(gap, false)) {
            rows << Row{};
        }
        columns = std::max(columns, row.cells.size());
        rows << row;
    }

    QString table;
    for (const Row &row : std::as_const(rows)) {
        table += QLatin1String("<tr>");
        if (row.cells.isEmpty()) {
            table += QStringLiteral("<td colspan=\"%1\">&nbsp;</td>").arg(columns);
        }
        for (qsizetype i = 0; i < row.cells.size(); ++i) {
            const qsizetype span = i + 1 == row.cells.size() ? columns - i : 1;
            // Room after a label, and more after a value which has a neighbour
            const QLatin1String room(i + 1 == row.cells.size() ? "" : i % 2 ? "&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;" : "&nbsp;&nbsp;");
            table += QStringLiteral("<td colspan=\"%1\" style=\"white-space: pre-wrap\">%2%3</td>").arg(span).arg(row.cells.at(i), room);
        }
        table += QLatin1String("</tr>");
    }
    return table.isEmpty() ? QString() : QStringLiteral("<table cellspacing=\"1\">%1</table>").arg(table);
}
}
