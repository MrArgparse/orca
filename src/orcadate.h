/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef ORCADATE_H
#define ORCADATE_H

#include "dolphin_contentdisplaysettings.h"

#include <QDateTime>
#include <QLocale>

/** The "year-month-day, 24 hours" date style, which is the same in every language. */
namespace OrcaDate
{
inline bool chosen()
{
    return ContentDisplaySettings::useIsoDates();
}

inline QString iso(const QDateTime &time)
{
    return QLocale::c().toString(time.toLocalTime(), QStringLiteral("yyyy-MM-dd HH:mm"));
}
}

#endif
