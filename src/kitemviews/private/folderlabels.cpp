/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "folderlabels.h"

#include <KConfig>
#include <KConfigGroup>
#include <KDirNotify>
#include <KFileItem>
#include <KIO/Global>
#include <KLocalizedString>

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

FolderLabels *FolderLabels::instance()
{
    static FolderLabels *s_instance = new FolderLabels;
    return s_instance;
}

QList<FolderLabels::Style> FolderLabels::defaultColors()
{
    // The folder colors that come with the icon theme
    QList<Style> list;
    const std::pair<const char *, QString> colors[] = {
        {"red", i18nc("@item folder color", "Red")},
        {"orange", i18nc("@item folder color", "Orange")},
        {"yellow", i18nc("@item folder color", "Yellow")},
        {"green", i18nc("@item folder color", "Green")},
        {"cyan", i18nc("@item folder color", "Cyan")},
        {"blue", i18nc("@item folder color", "Blue")},
        {"violet", i18nc("@item folder color", "Violet")},
        {"magenta", i18nc("@item folder color", "Magenta")},
        {"brown", i18nc("@item folder color", "Brown")},
        {"grey", i18nc("@item folder color", "Grey")},
        {"black", i18nc("@item folder color", "Black")}};
    for (const auto &[id, name] : colors) {
      list << Style{QLatin1String(id), name, QString()};
    }
    return list;
}

QList<FolderLabels::Style> FolderLabels::defaultStatuses()
{
  return {{QStringLiteral("checked"), i18nc("@item folder status", "Checked"),
           QStringLiteral("emblem-success")},
          {QStringLiteral("important"),
           i18nc("@item folder status", "Important"),
           QStringLiteral("emblem-important")},
          {QStringLiteral("flagged"), i18nc("@item folder status", "Flagged"),
           QStringLiteral("flag-red")},
          {QStringLiteral("pinned"), i18nc("@item folder status", "Pinned"),
           QStringLiteral("window-pin"), true}};
}

QList<FolderLabels::Style> FolderLabels::defaultTabColors()
{
  const std::pair<QString, const char *> colors[] = {
      {i18nc("@item tab color", "Red"), "#da4453"},
      {i18nc("@item tab color", "Orange"), "#f67400"},
      {i18nc("@item tab color", "Yellow"), "#fdbc4b"},
      {i18nc("@item tab color", "Green"), "#27ae60"},
      {i18nc("@item tab color", "Cyan"), "#1abc9c"},
      {i18nc("@item tab color", "Blue"), "#3daee9"},
      {i18nc("@item tab color", "Violet"), "#9b59b6"},
      {i18nc("@item tab color", "Grey"), "#7f8c8d"}};
  QList<Style> list;
  for (const auto &[name, value] : colors) {
    list << Style{QLatin1String(value), name, QLatin1String(value)};
    }
    return list;
}

QList<FolderLabels::Style> FolderLabels::tabColorStyles() const
{
    return m_tabColors;
}

QString FolderLabels::tabColor(const QString &id) const
{
    for (const Style &style : m_tabColors) {
        if (style.id == id) {
            return style.look;
        }
    }
    return QString();
}

void FolderLabels::setTabColorStyles(const QList<Style> &colors)
{
    load();
    if (colors == m_tabColors) {
        return;
    }
    m_tabColors = colors;
    saveStyles();
    Q_EMIT changed({});
}

QList<FolderLabels::Style> FolderLabels::colorStyles() const
{
    return m_colors;
}

QList<FolderLabels::Style> FolderLabels::statusStyles() const
{
    return m_statuses;
}

static QStringList ids(const QList<FolderLabels::Style> &styles)
{
    QStringList list;
    for (const FolderLabels::Style &style : styles) {
        list << style.id;
    }
    return list;
}

QStringList FolderLabels::colors()
{
    return ids(instance()->m_colors);
}

QStringList FolderLabels::statuses()
{
    return ids(instance()->m_statuses);
}

const FolderLabels::Style *FolderLabels::find(const QString &id, bool isColor) const
{
    for (const Style &style : isColor ? m_colors : m_statuses) {
        if (style.id == id) {
            return &style;
        }
    }
    return nullptr;
}

QString FolderLabels::displayName(const QString &id)
{
    const Style *style = instance()->find(id, true);
    if (!style) {
        style = instance()->find(id, false);
    }
    return style ? style->name : QString();
}

QString FolderLabels::idForName(const QString &name, bool isColor)
{
    for (const Style &style : isColor ? instance()->m_colors : instance()->m_statuses) {
        if (style.name == name) {
            return style.id;
        }
    }
    return QString();
}

/** The SVG of a folder in the given color. */
static QByteArray folderSvg(const QString &color)
{
    QFile file(QStringLiteral(":/orca/folder-template.svg"));
    file.open(QIODevice::ReadOnly);
    return file.readAll().replace("#da4453", color.toLatin1());
}

/** Where the icon of an own color is, writing it if needed. */
QString FolderLabels::iconFor(const Style &style, bool isColor) const
{
    if (!isColor) {
        return style.look;
    }
    if (style.look.isEmpty()) {
        return QLatin1String("folder-") + style.id;
    }
    // The color is part of the name, so that a changed color is not served from an icon cache
    const QString file = m_iconDir + style.id + QLatin1Char('-') + style.look.mid(1) + QLatin1String(".svg");
    if (!QFileInfo::exists(file)) {
        QDir().mkpath(m_iconDir);
        QSaveFile svg(file);
        if (svg.open(QIODevice::WriteOnly)) {
            svg.write(folderSvg(style.look));
            svg.commit();
        }
    }
    return file;
}

QString FolderLabels::decorationIcon(const QString &id)
{
    const FolderLabels *labels = instance();
    if (const Style *style = labels->find(id, true)) {
        return labels->iconFor(*style, true);
    }
    const Style *style = labels->find(id, false);
    return style ? labels->iconFor(*style, false) : QString();
}

QIcon FolderLabels::icon(const QString &name)
{
    return QDir::isAbsolutePath(name) ? QIcon(name) : QIcon::fromTheme(name);
}

QIcon FolderLabels::preview(const Style &style, bool isColor)
{
    if (!isColor) {
        return icon(style.look);
    }
    if (style.look.isEmpty()) {
        return QIcon::fromTheme(QLatin1String("folder-") + style.id);
    }
    QPixmap pixmap;
    pixmap.loadFromData(folderSvg(style.look), "SVG");
    return QIcon(pixmap);
}

int FolderLabels::folderCount(const QString &id, bool isColor) const
{
    int count = 0;
    for (const Label &label : m_labels) {
        count += (isColor ? label.color : label.status) == id;
    }
    return count;
}

static QList<FolderLabels::Style> readStyles(const QJsonValue &value, const QList<FolderLabels::Style> &fallback)
{
    if (!value.isArray()) {
        return fallback;
    }
    QList<FolderLabels::Style> styles;
    for (const QJsonValue &v : value.toArray()) {
        const QJsonObject o = v.toObject();
        const FolderLabels::Style style{o.value(QLatin1String("id")).toString(),
                                        o.value(QLatin1String("name")).toString(),
                                        o.value(QLatin1String("look")).toString(),
                                        o.value(QLatin1String("top")).toBool()};
        if (!style.id.isEmpty() && !style.name.isEmpty()) {
            styles << style;
        }
    }
    return styles;
}

static QJsonArray writeStyles(const QList<FolderLabels::Style> &styles)
{
    QJsonArray array;
    for (const FolderLabels::Style &style : styles) {
        array.append(QJsonObject{{QStringLiteral("id"), style.id},
                                 {QStringLiteral("name"), style.name},
                                 {QStringLiteral("look"), style.look},
                                 {QStringLiteral("top"), style.top}});
    }
    return array;
}

bool FolderLabels::loadStyles()
{
    QJsonObject root;
    QFile file(m_stylesFile);
    if (file.open(QIODevice::ReadOnly)) {
        root = QJsonDocument::fromJson(file.readAll()).object();
    }
    const QList<Style> colors = readStyles(root.value(QLatin1String("colors")), defaultColors());
    const QList<Style> statuses = readStyles(root.value(QLatin1String("statuses")), defaultStatuses());
    const QList<Style> tabColors = readStyles(root.value(QLatin1String("tabColors")), defaultTabColors());
    if (colors == m_colors && statuses == m_statuses && tabColors == m_tabColors) {
        return false;
    }
    m_colors = colors;
    m_statuses = statuses;
    m_tabColors = tabColors;
    return true;
}

void FolderLabels::saveStyles() const
{
    // Untouched lists are not written, so that they stay the defaults
    QJsonObject root;
    const auto add = [&root](const QString &key, const QList<Style> &styles, const QList<Style> &defaults) {
        if (styles != defaults) {
            root.insert(key, writeStyles(styles));
        }
    };
    add(QStringLiteral("colors"), m_colors, defaultColors());
    add(QStringLiteral("statuses"), m_statuses, defaultStatuses());
    add(QStringLiteral("tabColors"), m_tabColors, defaultTabColors());
    if (root.isEmpty()) {
        QFile::remove(m_stylesFile);
        return;
    }
    QSaveFile file(m_stylesFile);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(root).toJson());
        file.commit();
    }
}

void FolderLabels::countPins()
{
    m_pins = 0;
    for (const Label &label : std::as_const(m_labels)) {
        const Style *style = find(label.status, false);
        m_pins += style && style->top;
    }
}

QString FolderLabels::iconNameForUrl(const QUrl &url) const
{
    if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isDir()) {
        return iconName(KFileItem(url));
    }
    return KIO::iconNameForUrl(url);
}

FolderLabels::FolderLabels()
    : QObject(QCoreApplication::instance())
    , m_file(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QLatin1String("/orca-files/folder-labels.json"))
    , m_watcher(new QFileSystemWatcher(this))
{
    const QString dir = QFileInfo(m_file).absolutePath();
    m_stylesFile = dir + QLatin1String("/label-styles.json");
    m_iconDir = dir + QLatin1String("/icons/");
    QDir().mkpath(dir);
    loadStyles();
    load();
    // The file is replaced on every save, so watch its directory to see other windows' changes.
    m_watcher->addPath(dir);
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, &FolderLabels::load);

    // Labels follow folders that are renamed or moved with Dolphin and other KDE programs.
    auto notify = new org::kde::KDirNotify(QString(), QString(), QDBusConnection::sessionBus(), this);
    const auto follow = [this](const QString &from, const QString &to) {
        moved(QUrl(from), QUrl(to));
    };
    connect(notify, &org::kde::KDirNotify::FileRenamed, this, follow);
    connect(notify, &org::kde::KDirNotify::FileMoved, this, follow);
    connect(notify, &org::kde::KDirNotify::FilesRemoved, this, &FolderLabels::removed);
}

QString FolderLabels::key(const QUrl &url)
{
    const QUrl clean = url.adjusted(QUrl::StripTrailingSlash | QUrl::NormalizePathSegments);
    return clean.isLocalFile() ? clean.toLocalFile() : clean.toString();
}

QUrl FolderLabels::urlForKey(const QString &key)
{
    return key.startsWith(QLatin1Char('/')) ? QUrl::fromLocalFile(key) : QUrl(key);
}

void FolderLabels::load()
{
    const bool restyled = loadStyles();
    QHash<QString, Label> labels;
    QFile file(m_file);
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
        for (auto it = root.begin(); it != root.end(); ++it) {
            const QJsonObject entry = it.value().toObject();
            labels.insert(it.key(), Label{entry.value(QLatin1String("color")).toString(), entry.value(QLatin1String("status")).toString()});
        }
    }
    if (labels == m_labels && !restyled) {
        return;
    }

    QList<QUrl> different;
    for (auto it = labels.cbegin(); it != labels.cend(); ++it) {
        if (restyled || m_labels.value(it.key()) != it.value()) {
            different << urlForKey(it.key());
        }
    }
    for (auto it = m_labels.cbegin(); it != m_labels.cend(); ++it) {
        if (!labels.contains(it.key())) {
            different << urlForKey(it.key());
        }
    }
    m_labels = labels;
    countPins();
    Q_EMIT changed(different);
}

void FolderLabels::save()
{
    countPins();
    QJsonObject root;
    for (auto it = m_labels.cbegin(); it != m_labels.cend(); ++it) {
        QJsonObject entry;
        if (!it->color.isEmpty()) {
            entry.insert(QLatin1String("color"), it->color);
        }
        if (!it->status.isEmpty()) {
            entry.insert(QLatin1String("status"), it->status);
        }
        root.insert(it.key(), entry);
    }
    QSaveFile file(m_file);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(root).toJson());
        file.commit();
    }
}

QString FolderLabels::color(const KFileItem &item) const
{
    if (!item.isDir()) {
        return QString();
    }
    const QString color = m_labels.value(key(item.url())).color;
    if (!color.isEmpty()) {
        return color;
    }
    // A color given before this file existed is only in .directory, where the icon name shows it.
    const QString icon = item.iconName();
    if (icon.startsWith(QLatin1String("folder-")) && colors().contains(icon.mid(7))) {
        return icon.mid(7);
    }
    return QString();
}

QString FolderLabels::status(const QUrl &url) const
{
    return m_labels.isEmpty() ? QString() : m_labels.value(key(url)).status;
}

bool FolderLabels::hasPins() const
{
    return m_pins > 0;
}

bool FolderLabels::isPinned(const QUrl &url) const
{
    const Style *style = find(status(url), false);
    return style && style->top;
}

QString FolderLabels::iconName(const KFileItem &item) const
{
    const QString own = color(item);
    return own.isEmpty() ? item.iconName() : decorationIcon(own);
}

/** Sets or deletes the Icon entry of \a folder's .directory file. */
static void writeDirectoryIcon(const QString &folder, const QString &icon)
{
    const QString file = folder + QLatin1String("/.directory");
    if (icon.isEmpty() && !QFileInfo::exists(file)) {
        return;
    }
    KConfig config(file, KConfig::SimpleConfig);
    KConfigGroup group = config.group(QStringLiteral("Desktop Entry"));
    if (icon.isEmpty()) {
        group.deleteEntry("Icon");
    } else {
        group.writeEntry("Icon", icon);
    }
    config.sync();
}

/** Statuses used to be shown by changing the folder's icon to one of these. */
static void removeOldStatusIcon(const QString &folder)
{
    static const QStringList old = QStringLiteral("bookmark cloud development games mail music print tar temp important").split(QLatin1Char(' '));
    if (!QFileInfo::exists(folder + QLatin1String("/.directory"))) {
        return;
    }
    for (const auto location : {QStandardPaths::MusicLocation, QStandardPaths::HomeLocation}) {
        if (QStandardPaths::writableLocation(location) == folder) {
            return; // its icon isn't a status
        }
    }
    const KConfig config(folder + QLatin1String("/.directory"), KConfig::SimpleConfig);
    const QString icon = config.group(QStringLiteral("Desktop Entry")).readEntry("Icon", QString());
    if (icon.startsWith(QLatin1String("folder-")) && old.contains(icon.mid(7))) {
        writeDirectoryIcon(folder, QString());
    }
}

void FolderLabels::setColor(const QList<QUrl> &folders, const QString &color)
{
    load();
    QStringList touched;
    for (const QUrl &url : folders) {
        const QString k = key(url);
        Label label = m_labels.value(k);
        label.color = color;
        if (label == Label{}) {
            m_labels.remove(k);
        } else {
            m_labels.insert(k, label);
        }
        if (url.isLocalFile()) {
            writeDirectoryIcon(url.toLocalFile(), color.isEmpty() ? QString() : decorationIcon(color));
        }
        touched << url.toString();
    }
    save();
    Q_EMIT changed(folders);
    org::kde::KDirNotify::emitFilesChanged(QUrl::fromStringList(touched));
}

void FolderLabels::setStatus(const QList<QUrl> &folders, const QString &status)
{
    load();
    for (const QUrl &url : folders) {
        const QString k = key(url);
        Label label = m_labels.value(k);
        label.status = status;
        if (label == Label{}) {
            m_labels.remove(k);
        } else {
            m_labels.insert(k, label);
        }
        if (url.isLocalFile()) {
            removeOldStatusIcon(url.toLocalFile());
        }
    }
    save();
    Q_EMIT changed(folders);
    org::kde::KDirNotify::emitFilesChanged(folders);
}

void FolderLabels::setStyles(const QList<Style> &colors, const QList<Style> &statuses)
{
    load();
    if (colors == m_colors && statuses == m_statuses) {
        return;
    }
    const QList<Style> oldColors = m_colors;
    m_colors = colors;
    m_statuses = statuses;

    QList<QUrl> folders;
    for (auto it = m_labels.begin(); it != m_labels.end();) {
        const QUrl url = urlForKey(it.key());
        folders << url;
        const QString color = it->color;
        if (!color.isEmpty()) {
            const Style *now = find(color, true);
            const auto before = std::find_if(oldColors.cbegin(), oldColors.cend(), [&](const Style &s) {
                return s.id == color;
            });
            if (url.isLocalFile() && (!now || before == oldColors.cend() || before->look != now->look)) {
                writeDirectoryIcon(url.toLocalFile(), now ? iconFor(*now, true) : QString());
            }
            if (!now) {
                it->color.clear();
            }
        }
        if (!it->status.isEmpty() && !find(it->status, false)) {
            it->status.clear();
        }
        it = *it == Label{} ? m_labels.erase(it) : std::next(it);
    }
    // Icons of colors that are gone or changed
    QStringList wanted;
    for (const Style &style : std::as_const(m_colors)) {
        if (!style.look.isEmpty()) {
            wanted << QFileInfo(iconFor(style, true)).fileName();
        }
    }
    for (const Style &style : oldColors) {
        const QString file = style.id + QLatin1Char('-') + style.look.mid(1) + QLatin1String(".svg");
        if (!style.look.isEmpty() && !wanted.contains(file)) {
            QFile::remove(m_iconDir + file);
        }
    }
    saveStyles();
    save();
    Q_EMIT changed(folders);
    if (!folders.isEmpty()) {
        org::kde::KDirNotify::emitFilesChanged(folders);
    }
}

void FolderLabels::moved(const QUrl &from, const QUrl &to)
{
    load();
    const QString source = key(from);
    const QString target = key(to);
    const QString inside = source + QLatin1Char('/');
    QList<std::pair<QString, QString>> renames; // the folder itself and everything labeled below it
    for (auto it = m_labels.cbegin(); it != m_labels.cend(); ++it) {
        if (it.key() == source) {
            renames.append({it.key(), target});
        } else if (it.key().startsWith(inside)) {
            renames.append({it.key(), target + it.key().mid(source.size())});
        }
    }
    if (renames.isEmpty()) {
        return;
    }
    QList<QUrl> different;
    for (const auto &[oldKey, newKey] : std::as_const(renames)) {
        m_labels.insert(newKey, m_labels.take(oldKey));
        different << urlForKey(newKey);
    }
    save();
    Q_EMIT changed(different);
}

void FolderLabels::removed(const QStringList &urls)
{
    load();
    bool any = false;
    for (const QString &removedUrl : urls) {
        const QUrl url(removedUrl);
        if (url.isLocalFile() && QFileInfo::exists(url.toLocalFile())) {
            continue; // only its content went away
        }
        const QString source = key(url);
        const QString inside = source + QLatin1Char('/');
        any |= m_labels.removeIf([&](const auto &it) {
                   return it.key() == source || it.key().startsWith(inside);
               })
            > 0;
    }
    if (any) {
        save();
    }
}

#include "moc_folderlabels.cpp"
