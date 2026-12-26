/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef LABELSSETTINGSPAGE_H
#define LABELSSETTINGSPAGE_H

#include "kitemviews/private/folderlabels.h"
#include "settings/settingspagebase.h"

class QTreeWidget;

/**
 * The colors and statuses that can be given to folders, and the colors for tabs.
 */
class LabelsSettingsPage : public SettingsPageBase
{
    Q_OBJECT

public:
    explicit LabelsSettingsPage(QWidget *parent);

    void applySettings() override;
    /** Does nothing: each list has its own button, so that the Defaults button of the dialog can't remove anything. */
    void restoreDefaults() override;

private:
    struct List {
        bool isColor = false;
        bool forTabs = false;
        QTreeWidget *tree = nullptr;
        QList<FolderLabels::Style> styles;
    };
    QWidget *createList(List &list);
    void fill(const List &list, int current);
    /** Asks for the name and look of \a style. False if cancelled. */
    bool edit(FolderLabels::Style &style, const List &list);

    List m_colors;
    List m_statuses;
    List m_tabColors;
};

#endif
