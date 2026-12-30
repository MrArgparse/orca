/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include "search/instant/indexservice.h"
#include "settings/settingspagebase.h"

#include <QList>

class QCheckBox;
class QLabel;
class QListWidget;
class QRadioButton;
class QSpinBox;
class QTreeWidget;

/** Which folders the name search keeps file lists of, what it leaves out, and what the search
 * bar remembers.
 */
class SearchSettingsPage : public SettingsPageBase
{
    Q_OBJECT

public:
    explicit SearchSettingsPage(QWidget *parent);

    void applySettings() override;
    void restoreDefaults() override;

    /** Shows the page in a window of its own. */
    static void openDialog(QWidget *parent);

private:
    void load();
    void addRow(const Search::IndexService::Folder &folder);
    void showSelected();
    void storeSelected();
    int selectedRow() const;
    void updateCounts();

    QList<Search::IndexService::Folder> m_folders;
    QTreeWidget *m_table;
    QWidget *m_options;
    QLabel *m_title;
    QCheckBox *m_monitor;
    QCheckBox *m_scanOnStart;
    QCheckBox *m_oneFileSystem;
    QCheckBox *m_rescan;
    QSpinBox *m_hours;
    QSpinBox *m_minutes;
    QLabel *m_networkNote;
    QLabel *m_lastScan;
    QListWidget *m_excludes;
    QCheckBox *m_history;
    QCheckBox *m_historyAlways = nullptr;
    QCheckBox *m_historyForget = nullptr;
    QSpinBox *m_historyDays = nullptr;
    QSpinBox *m_historySize;
    QRadioButton *m_typeMemory[3];
    QRadioButton *m_locationMemory[3];
    bool m_isLoading = false;
};
