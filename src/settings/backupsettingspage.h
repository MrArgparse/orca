/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include "settingspagebase.h"

#include <QList>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;

/**
 * Backs the configuration up into a folder chosen once, and restores a backup.
 * What is chosen here is kept as soon as it is changed, so that Back Up can be
 * pressed without applying first.
 */
class BackupSettingsPage : public SettingsPageBase {
  Q_OBJECT

public:
  explicit BackupSettingsPage(QWidget *parent);

  void applySettings() override;
  void restoreDefaults() override;

private:
  void backUp();
  void save();
  int parts() const;

  QLineEdit *m_folder;
  QList<std::pair<int, QCheckBox *>> m_parts;
  QPushButton *m_backUp;
  QLabel *m_result;
};
