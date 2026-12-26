/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef BATCHRENAME_H
#define BATCHRENAME_H

#include "dolphin_export.h"

#include <QList>
#include <QRegularExpression>
#include <QSet>
#include <QString>

/** How the advanced rename makes new names out of old ones. */
namespace BatchRename
{
enum class Scope {
    Name,
    Extension,
    Both
};
enum class Case {
    Keep,
    Lower,
    Upper,
    FirstLetter,
    Title
};

struct Rules {
    Scope scope = Scope::Name; // what searching and the case change work on
    QString newName; // replaces the name before anything else, unless empty
    QString search;
    QString replacement; // with a regular expression, $1 or \1 stands for the first group
    bool regex = false;
    bool matchCase = false;
    bool allMatches = true;
    Case letters = Case::Keep;
    QString prefix;
    QString suffix; // in front of the extension
    bool number = false;
    bool numberInFront = false;
    int start = 1;
    int step = 1;
    int digits = 1;
};

/** The new name for @p name, which is number @p index (from 0) of the items renamed. */
DOLPHIN_EXPORT QString newName(const Rules &rules, const QString &name, bool isFolder, int index);

struct Entry {
    QString folder; // the items of one folder must not end up with the same name
    QString from;
    QString to;
};

enum class Problem {
    None,
    Unchanged,
    Invalid, // no name can look like this
    Twice, // two items would get the same name
    Exists, // something else has that name
    Circle // names which would have to be exchanged
};

struct Plan {
    QList<Problem> problems; // one for each entry
    QList<int> order; // the entries to rename, so that a name is free when it is taken
    bool possible = true;
};

/** @p existing holds "folder/name" of everything which is there now. */
DOLPHIN_EXPORT Plan plan(const QList<Entry> &entries, const QSet<QString> &existing);
}

#endif
