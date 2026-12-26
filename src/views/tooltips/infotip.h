/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include "dolphin_export.h"

#include <QHash>
#include <QString>
#include <QStringList>

class KFileItem;

/**
 * The text of the tooltip, written by the user: one template for each kind of file, with fields
 * such as {size} or {duration} in it. It is filled in the same way for every file, wherever it is.
 */
namespace InfoTip
{
enum Kind {
    AllFiles,
    Folders,
    Videos,
    Music,
    Images,
    Documents,
    Archives,
    Programs,
    KindCount,
};

struct Field {
    QString key; // as written between the braces
    QString label; // for the Insert Field menu and the built-in templates
    QString group;
};

/** A group of files with a tooltip of its own: a built-in kind, or one the user made out of extensions. */
struct Type {
    QString id;
    QString name;
    QStringList extensions; // of the user's own types
    QString text; // the template
    bool off = false; // no tooltip at all
    bool custom = false;
};

DOLPHIN_EXPORT QList<Field> fields();
/** The built-in group @p item falls into. */
DOLPHIN_EXPORT Kind kindOf(const KFileItem &item);

DOLPHIN_EXPORT QString defaultTemplate(Kind kind);
/** Every type, the built-in ones first and in the order of Kind. */
DOLPHIN_EXPORT QList<Type> types();
/** The type whose tooltip @p item gets: one of the user's if it claims the extension. */
DOLPHIN_EXPORT Type typeOf(const KFileItem &item);
/** Stores @p types as all there is. */
DOLPHIN_EXPORT void store(const QList<Type> &types);

/** The commands of the {command:…} fields in @p text. Their values are filed under "command:…". */
DOLPHIN_EXPORT QStringList commands(const QString &text);

/** @p text with {standard} replaced by the built-in rows for @p kind. */
DOLPHIN_EXPORT QString expandStandard(const QString &text, Kind kind);

/**
 * @p text with its fields filled in from @p values, as rich text. A line whose fields are all
 * empty is left out. Two or more spaces or a tab start a new column. The tags <b> <i> <u> <s> <big>
 * <small> and <color=#rrggbb> style the text.
 */
DOLPHIN_EXPORT QString render(const QString &text, const QHash<QString, QString> &values);
}
