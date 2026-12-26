/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QStringList>

/**
 * The words searched for in the past, newest first. Only the text is kept, in a file of Orca's
 * own which is read every time, as each window is a process of its own.
 */
namespace Search::History
{
/** The past searches, no more than the chosen number; also while remembering is switched off. */
QStringList entries();
/** Does nothing while remembering is switched off. */
void add(const QString &term);
void remove(const QString &term);
void clear();
} // namespace Search::History
