/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef PANELHEADER_H
#define PANELHEADER_H

#include <QPalette>

/** The background of the header of every side panel: a tint of the accent color. Read it when
 * painting, so that it follows a change of the color. */
inline QColor panelHeaderTint(const QPalette &palette)
{
    QColor tint = palette.color(QPalette::Active, QPalette::Highlight);
    tint.setAlpha(45);
    return tint;
}

#endif
