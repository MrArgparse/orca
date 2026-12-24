/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

// What Orca and its search worker say to each other. A record is one letter,
// the length of what follows as four bytes, and the data.
namespace Search::Protocol {
/** Environment variable holding the path of Orca's socket. */
constexpr char SocketVariable[] = "ORCA_SEARCH_SOCKET";
// Worker to Orca
constexpr char Folder = 'f'; // empty to search all indexed folders
constexpr char Term = 't';
constexpr char Hidden = 'h';
constexpr char Options =
    'o'; // FileIndex::MatchOption flags as a decimal number
constexpr char Go = 'g';
// Orca to worker
constexpr char Match = 'm';
constexpr char End = 'e';
} // namespace Search::Protocol
