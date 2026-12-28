/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "backupsettingspage.h"

#include "configbackup.h"

#include <KLocalizedString>

#include <QCheckBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>

BackupSettingsPage::BackupSettingsPage(QWidget *parent)
    : SettingsPageBase(parent) {
  auto layout = new QFormLayout(this);
  layout->setFormAlignment(Qt::AlignHCenter);

  auto folderRow = new QHBoxLayout;
  m_folder = new QLineEdit(ConfigBackup::folder());
  m_folder->setMinimumWidth(m_folder->fontMetrics().averageCharWidth() * 40);
  auto browse = new QPushButton(QIcon::fromTheme(QStringLiteral("folder-open")),
                                QString());
  browse->setToolTip(i18nc("@info:tooltip", "Choose a folder"));
  browse->setAccessibleName(browse->toolTip());
  folderRow->addWidget(m_folder, 1);
  folderRow->addWidget(browse);
  layout->addRow(i18nc("@label:textbox", "Backup folder:"), folderRow);

  const std::pair<int, QString> names[] = {
      {ConfigBackup::Settings, i18nc("@option:check part of a backup",
                                     "Settings, toolbars and shortcuts")},
      {ConfigBackup::Views, i18nc("@option:check part of a backup",
                                  "View settings, tabs and folder labels")},
      {ConfigBackup::History, i18nc("@option:check part of a backup",
                                    "Search history and operations log")},
      {ConfigBackup::Places, i18nc("@option:check part of a backup",
                                   "Places (shared with other KDE programs)")},
  };
  const int chosen = ConfigBackup::chosenParts();
  QString label = i18nc("@info", "Back up:");
  for (const auto &[part, name] : names) {
    auto box = new QCheckBox(name);
    box->setChecked(chosen & part);
    layout->addRow(label, box);
    label.clear();
    m_parts.append({part, box});
    connect(box, &QCheckBox::toggled, this,
            [this] { m_backUp->setEnabled(parts() != 0); });
    connect(box, &QCheckBox::clicked, this, &BackupSettingsPage::save);
  }

  m_backUp =
      new QPushButton(QIcon::fromTheme(QStringLiteral("document-export")),
                      i18nc("@action:button", "Back Up"));
  m_backUp->setEnabled(chosen != 0);
  auto backUpRow = new QHBoxLayout;
  backUpRow->addWidget(m_backUp);
  backUpRow->addStretch();
  layout->addRow(QString(), backUpRow);

  m_result = new QLabel;
  m_result->setWordWrap(true);
  m_result->setTextInteractionFlags(Qt::TextSelectableByMouse);
  layout->addRow(QString(), m_result);

  auto restore =
      new QPushButton(QIcon::fromTheme(QStringLiteral("document-import")),
                      i18nc("@action:button", "Restore…"));
  auto restoreRow = new QHBoxLayout;
  restoreRow->addWidget(restore);
  restoreRow->addStretch();
  layout->addRow(i18nc("@title:group", "Restore:"), restoreRow);

  connect(m_folder, &QLineEdit::textEdited, this, &BackupSettingsPage::save);
  connect(browse, &QPushButton::clicked, this, [this] {
    const QString folder =
        QFileDialog::getExistingDirectory(this, QString(), m_folder->text());
    if (!folder.isEmpty()) {
      m_folder->setText(folder);
      save();
    }
  });
  connect(m_backUp, &QPushButton::clicked, this, &BackupSettingsPage::backUp);
  connect(restore, &QPushButton::clicked, this, [this] {
    save();
    ConfigBackup::restoreInteractively(this);
  });
}

void BackupSettingsPage::applySettings() { save(); }

void BackupSettingsPage::restoreDefaults() {
  m_folder->setText(QDir::homePath());
  for (const auto &[part, box] : std::as_const(m_parts)) {
    box->setChecked(true);
  }
  Q_EMIT changed();
}

void BackupSettingsPage::save() {
  ConfigBackup::setChoice(m_folder->text(), parts());
}

void BackupSettingsPage::backUp() {
  save();
  QString archive;
  const QString error =
      ConfigBackup::backUpToFolder(ConfigBackup::folder(), parts(), &archive);
  m_result->setText(error.isEmpty() ? i18nc("@info", "Saved as %1", archive)
                                    : error);
}

int BackupSettingsPage::parts() const {
  int parts = 0;
  for (const auto &[part, box] : m_parts) {
    if (box->isChecked()) {
      parts |= part;
    }
  }
  return parts;
}

#include "moc_backupsettingspage.cpp"
