/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "configbackup.h"

#include "global.h"
#include "transfers/transfermanager.h"

#include <KConfigGroup>
#include <KLocalizedString>
#include <KMessageBox>
#include <KSharedConfig>
#include <KShell>
#include <KZip>

#include <QCheckBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QVBoxLayout>

#include <unistd.h>

namespace {
const QString Marker = QStringLiteral("orca-backup");

struct Item {
  ConfigBackup::Part part;
  QStandardPaths::StandardLocation base;
  const char *path;
};

// Everything a backup can hold: a file or a folder, below one of the user's
// base folders
const Item Items[] = {
    {ConfigBackup::Settings, QStandardPaths::GenericConfigLocation,
     "orca-filesrc"},
    {ConfigBackup::Settings, QStandardPaths::GenericStateLocation,
     "orca-filesstaterc"},
    {ConfigBackup::Settings, QStandardPaths::GenericStateLocation,
     "orca-filescolumnsrc"},
    {ConfigBackup::Settings, QStandardPaths::GenericDataLocation,
     "kxmlgui5/orca-files"},
    {ConfigBackup::Views, QStandardPaths::GenericDataLocation,
     "orca-files/view_properties"},
    {ConfigBackup::Views, QStandardPaths::GenericDataLocation,
     "orca-files/viewtabs.ini"},
    {ConfigBackup::Views, QStandardPaths::GenericDataLocation,
     "orca-files/folder-labels.json"},
    {ConfigBackup::Views, QStandardPaths::GenericDataLocation,
     "orca-files/icons"},
    {ConfigBackup::History, QStandardPaths::GenericDataLocation,
     "orca-files/search-history"},
    {ConfigBackup::History, QStandardPaths::GenericDataLocation,
     "orca-files/search-history.tsv"},
    {ConfigBackup::History, QStandardPaths::GenericDataLocation,
     "orca-files/operations.json"},
    {ConfigBackup::Places, QStandardPaths::GenericDataLocation,
     "user-places.xbel"},
};

QString onDisk(const Item &item) {
  return QStandardPaths::writableLocation(item.base) + QLatin1Char('/') +
         QLatin1String(item.path);
}

/** Where an item is inside the archive. */
QString inArchive(const Item &item) {
  const char *base =
      item.base == QStandardPaths::GenericConfigLocation  ? "config"
      : item.base == QStandardPaths::GenericStateLocation ? "state"
                                                          : "data";
  return QLatin1String(base) + QLatin1Char('/') + QLatin1String(item.path);
}

bool copy(const QString &from, const QString &to) {
  const QFileInfo info(from);
  if (info.isDir()) {
    bool ok = QDir().mkpath(to);
    const QStringList names = QDir(from).entryList(
        QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    for (const QString &name : names) {
      ok &= copy(from + QLatin1Char('/') + name, to + QLatin1Char('/') + name);
    }
    return ok;
  }
  return QDir().mkpath(QFileInfo(to).absolutePath()) && QFile::copy(from, to);
}

/** A box per part among @p offered. Returns the chosen ones, none if cancelled.
 */
int chooseParts(QWidget *parent, const QString &title, const QString &text,
                const QString &button, int offered) {
  QDialog dialog(parent);
  dialog.setWindowTitle(title);
  auto layout = new QVBoxLayout(&dialog);
  auto label = new QLabel(text);
  label->setWordWrap(true);
  layout->addWidget(label);
  const std::pair<ConfigBackup::Part, QString> parts[] = {
      {ConfigBackup::Settings, i18nc("@option:check part of a backup",
                                     "Settings, toolbars and shortcuts")},
      {ConfigBackup::Views, i18nc("@option:check part of a backup",
                                  "View settings, tabs and folder labels")},
      {ConfigBackup::History, i18nc("@option:check part of a backup",
                                    "Search history and operations log")},
      {ConfigBackup::Places, i18nc("@option:check part of a backup",
                                   "Places (shared with other KDE programs)")},
  };
  QList<std::pair<ConfigBackup::Part, QCheckBox *>> boxes;
  for (const auto &[part, name] : parts) {
    if (offered & part) {
      auto box = new QCheckBox(name);
      box->setChecked(true);
      layout->addWidget(box);
      boxes.append({part, box});
    }
  }
  auto buttons =
      new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  buttons->button(QDialogButtonBox::Ok)->setText(button);
  layout->addWidget(buttons);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog,
                   &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog,
                   &QDialog::reject);
  if (dialog.exec() != QDialog::Accepted) {
    return 0;
  }
  int chosen = 0;
  for (const auto &[part, box] : std::as_const(boxes)) {
    if (box->isChecked()) {
      chosen |= part;
    }
  }
  return chosen;
}
} // namespace

int ConfigBackup::partsIn(const QString &archive) {
  KZip zip(archive);
  if (!zip.open(QIODevice::ReadOnly) || !zip.directory()->entry(Marker)) {
    return 0;
  }
  int parts = 0;
  for (const Item &item : Items) {
    if (zip.directory()->entry(inArchive(item))) {
      parts |= item.part;
    }
  }
  return parts;
}

QString ConfigBackup::backUp(const QString &archive, int parts) {
  KSharedConfig::openConfig()->sync();
  KSharedConfig::openStateConfig()->sync();

  // Written beside it first, so that a backup which fails does not take an
  // older one with it
  const QString partial = archive + QLatin1String(".part");
  bool ok = false;
  {
    KZip zip(partial);
    ok = zip.open(QIODevice::WriteOnly) &&
         zip.writeFile(Marker, QByteArrayLiteral("1\n"));
    for (const Item &item : Items) {
      if (!ok || !(parts & item.part)) {
        continue;
      }
      const QFileInfo info(onDisk(item));
      if (info.isDir()) {
        ok = zip.addLocalDirectory(info.filePath(), inArchive(item));
      } else if (info.exists()) {
        ok = zip.addLocalFile(info.filePath(), inArchive(item));
      }
    }
    ok = zip.close() && ok;
  }
  if (ok) {
    QFile::remove(archive);
    ok = QFile::rename(partial, archive);
  }
  if (!ok) {
    QFile::remove(partial);
    return i18nc("@info", "The backup could not be written to %1.", archive);
  }
  return QString();
}

QString ConfigBackup::restore(const QString &archive, int parts) {
  KZip zip(archive);
  if (!zip.open(QIODevice::ReadOnly) || !zip.directory()->entry(Marker)) {
    return i18nc("@info", "%1 is not a backup of Orca.", archive);
  }
  // Everything is taken out of the archive before anything is replaced
  QTemporaryDir unpacked;
  for (const Item &item : Items) {
    const KArchiveEntry *entry =
        parts & item.part ? zip.directory()->entry(inArchive(item)) : nullptr;
    if (!entry) {
      continue;
    }
    const QString to = unpacked.filePath(inArchive(item));
    bool ok = false;
    if (entry->isDirectory()) {
      ok = static_cast<const KArchiveDirectory *>(entry)->copyTo(to);
    } else {
      // copyTo() wants the folder there already
      const QString folder = QFileInfo(to).absolutePath();
      ok = QDir().mkpath(folder) &&
           static_cast<const KArchiveFile *>(entry)->copyTo(folder);
    }
    if (!ok) {
      return i18nc("@info", "%1 could not be read. Nothing was changed.",
                   archive);
    }
  }

  const int held = partsIn(archive);
  for (const Item &item : Items) {
    if (!(parts & held & item.part)) {
      continue;
    }
    const QString target = onDisk(item);
    const QString from = unpacked.filePath(inArchive(item));
    // A part is put back as it was: what the backup does not have goes, except
    // Places
    if (!QFileInfo::exists(from) && item.part == Places) {
      continue;
    }
    if (QFileInfo(target).isDir()) {
      QDir(target).removeRecursively();
    } else {
      QFile::remove(target);
    }
    if (QFileInfo::exists(from) && !copy(from, target)) {
      return i18nc("@info", "%1 could not be restored.", target);
    }
  }
  return QString();
}

QString ConfigBackup::folder() {
  const QString folder = KSharedConfig::openConfig()
                             ->group(QStringLiteral("Backup"))
                             .readPathEntry("Folder", QString());
  return folder.isEmpty() ? QDir::homePath() : folder;
}

int ConfigBackup::chosenParts() {
  return KSharedConfig::openConfig()
      ->group(QStringLiteral("Backup"))
      .readEntry("Parts", AllParts);
}

void ConfigBackup::setChoice(const QString &folder, int parts) {
  KConfigGroup group =
      KSharedConfig::openConfig()->group(QStringLiteral("Backup"));
  group.writePathEntry("Folder", KShell::tildeExpand(folder.trimmed()));
  group.writeEntry("Parts", parts);
  group.sync();
}

QString ConfigBackup::backUpToFolder(const QString &folder, int parts,
                                     QString *archive) {
  // Not created: a share which is not mounted would leave the backup on the
  // local disk
  if (!QDir::isAbsolutePath(folder) || !QFileInfo(folder).isDir()) {
    return i18nc("@info", "There is no folder %1.", folder);
  }
  const QString stem = QDir(folder).filePath(
      QLatin1String("orca-backup-") + QDateTime::currentDateTime().toString(
                                          QStringLiteral("yyyy-MM-dd-HHmmss")));
  // Twice within one second must not replace the first
  QString name = stem + QLatin1String(".zip");
  for (int i = 2; QFileInfo::exists(name); ++i) {
    name = stem + QStringLiteral("-%1.zip").arg(i);
  }
  const QString error = backUp(name, parts);
  if (error.isEmpty()) {
    *archive = name;
  }
  return error;
}

void ConfigBackup::restoreInteractively(QWidget *parent) {
  const QString title = i18nc("@title:window", "Restore Configuration");
  const QString archive = QFileDialog::getOpenFileName(
      parent, title, folder(), i18nc("file type", "Zip archive (*.zip)"));
  if (archive.isEmpty()) {
    return;
  }
  const int held = partsIn(archive);
  if (!held) {
    KMessageBox::error(parent,
                       i18nc("@info", "%1 is not a backup of Orca.", archive));
    return;
  }
  // Other windows are processes of their own, which would write over what is
  // put back
  if (!Dolphin::dolphinGuiInstances(QString()).isEmpty()) {
    KMessageBox::error(parent,
                       i18nc("@info", "Close the other Orca windows first."));
    return;
  }
  if (TransferManager::instance() &&
      !TransferManager::instance()->transfers().isEmpty()) {
    KMessageBox::error(
        parent, i18nc("@info", "Wait for the file transfers to finish first."));
    return;
  }
  const int parts =
      chooseParts(parent, title,
                  i18nc("@info", "Replace these with what the backup holds. "
                                 "Orca restarts afterwards."),
                  i18nc("@action:button", "Restore and Restart"), held);
  if (!parts) {
    return;
  }
  // What is there now is kept, in case this was the wrong backup
  const QString before =
      QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) +
      QLatin1String("/orca-files/before-restore.zip");
  QDir().mkpath(QFileInfo(before).absolutePath());
  QString error = backUp(before, AllParts);
  if (error.isEmpty()) {
    error = restore(archive, parts);
  }
  if (!error.isEmpty()) {
    KMessageBox::error(parent, error);
    return;
  }
  QProcess::startDetached(QCoreApplication::applicationFilePath(), {});
  // Ends without saving anything, which would undo part of what was just put
  // back
  ::_exit(0);
}
