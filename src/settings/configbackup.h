/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QString>

class QWidget;

/**
 * Backs up Orca's configuration into a zip archive and puts one back, part by
 * part. What is stored with the folders themselves (their icon, view settings
 * kept in file attributes) stays with the folders and is not part of it.
 */
namespace ConfigBackup {
/** The parts a backup is made of; values are bits. */
enum Part {
  Settings = 1, // settings, toolbars and shortcuts
  Views = 2,    // view settings, tabs, folder labels and their icons
  History = 4,  // searches and file operations
  Places = 8,   // shared with other KDE programs
};
constexpr int AllParts = Settings | Views | History | Places;

/** The parts @p archive holds, none if it is not a backup of Orca. */
int partsIn(const QString &archive);
/** Returns what went wrong, or an empty string. */
QString backUp(const QString &archive, int parts);
/** Replaces the given parts with those in @p archive. Returns what went wrong,
 * or an empty string. */
QString restore(const QString &archive, int parts);

/** Asks what to back up and where to. */
void backUpInteractively(QWidget *parent);
/** Asks for a backup, puts it back and restarts Orca. */
void restoreInteractively(QWidget *parent);
} // namespace ConfigBackup
