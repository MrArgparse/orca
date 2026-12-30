/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "searchsettingspage.h"

#include "dolphin_searchsettings.h"
#include "search/historydialog.h"
#include "search/instant/instantsearch.h"
#include "search/searchhistory.h"

#include "orcadate.h"

#include <KLocalization>
#include <KLocalizedString>
#include <KMessageBox>

#include <QButtonGroup>
#include <QCheckBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QStorageInfo>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

using Folder = Search::IndexService::Folder;

namespace
{
QString pathOf(const Folder &folder)
{
    return QFile::decodeName(folder.path.c_str());
}

bool isNetworkFolder(const QString &path)
{
    static const QByteArrayList types{"cifs", "smb3", "smbfs", "nfs", "nfs4", "fuse.sshfs", "davfs"};
    return types.contains(QStorageInfo(path).fileSystemType());
}
} // namespace

SearchSettingsPage::SearchSettingsPage(QWidget *parent)
    : SettingsPageBase(parent)
{
    auto layout = new QVBoxLayout(this);
    auto tabs = new QTabWidget(this);
    layout->addWidget(tabs);

    auto foldersPage = new QWidget;
    tabs->addTab(foldersPage, i18nc("@title:tab", "Indexed Folders"));
    auto foldersLayout = new QVBoxLayout(foldersPage);
    auto foldersNote = new QLabel(i18nc("@info", "Searched by the Indexed Folders button. Here is also faster inside them."));
    foldersNote->setWordWrap(true);
    foldersLayout->addWidget(foldersNote);
    auto columns = new QHBoxLayout;
    foldersLayout->addLayout(columns);

    auto left = new QVBoxLayout;
    columns->addLayout(left, 1);
    m_table = new QTreeWidget;
    m_table->setRootIsDecorated(false);
    m_table->setHeaderLabels({i18nc("@title:column", "Active"), i18nc("@title:column", "Folder"), i18nc("@title:column number of files", "Files")});
    m_table->header()->setStretchLastSection(false);
    m_table->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_table->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    left->addWidget(m_table);

    auto buttons = new QHBoxLayout;
    left->addLayout(buttons);
    auto add = new QPushButton(QIcon::fromTheme(QStringLiteral("list-add")), i18nc("@action:button", "Add Folder…"));
    auto remove = new QPushButton(QIcon::fromTheme(QStringLiteral("list-remove")), i18nc("@action:button", "Remove"));
    auto rescanNow = new QPushButton(QIcon::fromTheme(QStringLiteral("view-refresh")), i18nc("@action:button", "Rescan Now"));
    rescanNow->setToolTip(i18nc("@info:tooltip",
                                "Read the selected folder again. Folders just "
                                "added are scanned once applied."));
    buttons->addWidget(add);
    buttons->addWidget(remove);
    buttons->addWidget(rescanNow);
    buttons->addStretch();

    m_options = new QWidget;
    m_options->setMinimumWidth(fontMetrics().averageCharWidth() * 40);
    columns->addWidget(m_options);
    auto options = new QVBoxLayout(m_options);
    options->setContentsMargins(0, 0, 0, 0);
    m_title = new QLabel;
    m_title->setTextFormat(Qt::PlainText);
    QFont bold = m_title->font();
    bold.setBold(true);
    m_title->setFont(bold);
    options->addWidget(m_title);
    m_monitor = new QCheckBox(i18nc("@option:check", "Monitor for changes"));
    m_scanOnStart = new QCheckBox(i18nc("@option:check", "Scan when Orca starts"));
    m_scanOnStart->setToolTip(i18nc("@info:tooltip",
                                    "Without this, the saved list is used as it is. Changes made while Orca "
                                    "was not running are found by the next rescan."));
    m_oneFileSystem = new QCheckBox(i18nc("@option:check", "Stay on one file system"));
    m_rescan = new QCheckBox(i18nc("@option:check", "Rescan every"));
    for (QCheckBox *box : {m_monitor, m_scanOnStart, m_oneFileSystem, m_rescan}) {
        options->addWidget(box);
        connect(box, &QCheckBox::toggled, this, &SearchSettingsPage::storeSelected);
    }
    m_hours = new QSpinBox;
    m_hours->setRange(0, 999);
    KLocalization::setupSpinBoxFormatString(m_hours, ki18ncp("@item:valuesuffix", "%v hour", "%v hours"));
    m_minutes = new QSpinBox;
    m_minutes->setRange(0, 59);
    KLocalization::setupSpinBoxFormatString(m_minutes, ki18ncp("@item:valuesuffix", "%v minute", "%v minutes"));
    auto interval = new QHBoxLayout;
    interval->addWidget(m_hours);
    interval->addWidget(m_minutes);
    interval->addStretch();
    options->addLayout(interval);
    connect(m_hours, &QSpinBox::valueChanged, this, &SearchSettingsPage::storeSelected);
    connect(m_minutes, &QSpinBox::valueChanged, this, &SearchSettingsPage::storeSelected);
    m_networkNote = new QLabel(i18nc("@info",
                                     "This is a network share. Changes made on other computers "
                                     "or on the server are only found by rescanning."));
    m_networkNote->setWordWrap(true);
    options->addWidget(m_networkNote);
    m_lastScan = new QLabel;
    m_lastScan->setWordWrap(true);
    options->addWidget(m_lastScan);
    options->addStretch();

    auto excludePage = new QWidget;
    tabs->addTab(excludePage, i18nc("@title:tab", "Exclude"));
    auto excludeLayout = new QVBoxLayout(excludePage);
    auto explanation = new QLabel(i18nc("@info", "Folders, and names such as node_modules or *.tmp, which are left out."));
    explanation->setWordWrap(true);
    excludeLayout->addWidget(explanation);
    m_excludes = new QListWidget;
    excludeLayout->addWidget(m_excludes);
    auto excludeButtons = new QHBoxLayout;
    excludeLayout->addLayout(excludeButtons);
    auto excludeFolder = new QPushButton(QIcon::fromTheme(QStringLiteral("folder-add")), i18nc("@action:button", "Add Folder…"));
    auto excludeName = new QPushButton(QIcon::fromTheme(QStringLiteral("list-add")), i18nc("@action:button", "Add Name…"));
    auto excludeRemove = new QPushButton(QIcon::fromTheme(QStringLiteral("list-remove")), i18nc("@action:button", "Remove"));
    excludeButtons->addWidget(excludeFolder);
    excludeButtons->addWidget(excludeName);
    excludeButtons->addWidget(excludeRemove);
    excludeButtons->addStretch();

    auto barPage = new QWidget;
    tabs->addTab(barPage, i18nc("@title:tab", "Search Bar"));
    auto barLayout = new QVBoxLayout(barPage);
    auto barNote = new QLabel(i18nc("@info", "These apply to all three search buttons."));
    barNote->setWordWrap(true);
    barLayout->addWidget(barNote);
    barLayout->addSpacing(fontMetrics().height());

    m_history = new QCheckBox(i18nc("@option:check", "Enable search history"));
    m_history->setToolTip(i18nc("@info:tooltip",
                                "A search is kept when you press Enter or do something with a result. "
                                "Ctrl+Space or the arrow in the search box lists past searches."));
    barLayout->addWidget(m_history);
    auto historyOptions = new QWidget;
    auto historyLayout = new QVBoxLayout(historyOptions);
    historyLayout->setContentsMargins(fontMetrics().height() * 3 / 2, 0, 0, 0);
    m_historyAlways = new QCheckBox(i18nc("@option:check", "Always show suggestions while typing"));
    historyLayout->addWidget(m_historyAlways);

    auto ageRow = new QHBoxLayout;
    m_historyForget = new QCheckBox(i18nc("@option:check followed by a number of days", "Forget searches older than"));
    m_historyDays = new QSpinBox;
    m_historyDays->setRange(1, 3650);
    m_historyDays->setSuffix(i18nc("@item:valuesuffix", " days"));
    ageRow->addWidget(m_historyForget);
    ageRow->addWidget(m_historyDays);
    ageRow->addStretch();
    historyLayout->addLayout(ageRow);

    auto sizeRow = new QHBoxLayout;
    auto sizeLabel = new QLabel(i18nc("@label:spinbox", "Searches to remember:"));
    m_historySize = new QSpinBox;
    m_historySize->setRange(1, 5000);
    sizeLabel->setBuddy(m_historySize);
    sizeRow->addWidget(sizeLabel);
    sizeRow->addWidget(m_historySize);
    sizeRow->addStretch();
    historyLayout->addLayout(sizeRow);

    auto historyButtons = new QHBoxLayout;
    auto showAll = new QPushButton(QIcon::fromTheme(QStringLiteral("view-history")), i18nc("@action:button", "Show All History…"));
    auto clearHistory = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-clear-history")), i18nc("@action:button", "Clear Now"));
    clearHistory->setToolTip(i18nc("@info:tooltip", "Forget all past searches now"));
    historyButtons->addWidget(showAll);
    historyButtons->addWidget(clearHistory);
    historyButtons->addStretch();
    historyLayout->addLayout(historyButtons);
    barLayout->addWidget(historyOptions);

    const auto updateHistoryOptions = [this] {
        const bool on = m_history->isChecked();
        m_historyAlways->setEnabled(on);
        m_historyForget->setEnabled(on);
        m_historyDays->setEnabled(on && m_historyForget->isChecked());
        m_historySize->setEnabled(on);
        if (!m_isLoading) {
            Q_EMIT changed();
        }
    };
    for (QCheckBox *box : {m_history, m_historyAlways, m_historyForget}) {
        connect(box, &QCheckBox::toggled, this, updateHistoryOptions);
    }
    for (QSpinBox *box : {m_historyDays, m_historySize}) {
        connect(box, &QSpinBox::valueChanged, this, [this] {
            if (!m_isLoading) {
                Q_EMIT changed();
            }
        });
    }
    connect(showAll, &QPushButton::clicked, this, [this] {
        Search::HistoryDialog(this, false).exec();
    });
    connect(clearHistory, &QPushButton::clicked, this, [] {
        Search::History::clear();
    });

    barLayout->addSpacing(fontMetrics().height());
    barLayout->addWidget(new QLabel(i18nc("@title:group", "File type filter (Videos, Audio, Documents…):")));
    const QString memoryChoices[] = {i18nc("@option:radio", "Don't remember it"),
                                     i18nc("@option:radio", "One choice for all panes"),
                                     i18nc("@option:radio", "A separate choice for each pane")};
    // Radio buttons on one widget exclude each other unless each set has a group
    const auto addMemory = [this, barLayout, &memoryChoices](QRadioButton *(&buttons)[3]) {
        auto group = new QButtonGroup(this);
        for (int i = 0; i < 3; ++i) {
            buttons[i] = new QRadioButton(memoryChoices[i]);
            group->addButton(buttons[i]);
            barLayout->addWidget(buttons[i]);
            connect(buttons[i], &QRadioButton::toggled, this, [this](bool on) {
                if (on && !m_isLoading) {
                    Q_EMIT changed();
                }
            });
        }
    };
    addMemory(m_typeMemory);
    barLayout->addSpacing(fontMetrics().height());
    barLayout->addWidget(new QLabel(i18nc("@title:group", "Where to search (Here, Indexed Folders, Everywhere):")));
    addMemory(m_locationMemory);
    barLayout->addStretch();

    connect(m_table, &QTreeWidget::itemSelectionChanged, this, &SearchSettingsPage::showSelected);
    connect(m_table, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item, int column) {
        const int row = m_table->indexOfTopLevelItem(item);
        if (!m_isLoading && column == 0 && row >= 0) {
            m_folders[row].active = item->checkState(0) == Qt::Checked;
            Q_EMIT changed();
        }
    });
    connect(add, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getExistingDirectory(this, i18nc("@title:window", "Add Folder to Index"), QDir::homePath());
        const std::string encoded = QFile::encodeName(path).toStdString();
        if (path.isEmpty() || std::any_of(m_folders.cbegin(), m_folders.cend(), [&encoded](const Folder &f) {
                return f.path == encoded;
            })) {
            return;
        }
        Folder folder;
        folder.path = encoded;
        folder.scanOnStart = true;
        if (isNetworkFolder(path)) {
            folder.rescanMinutes = 60;
        }
        addRow(folder);
        m_table->setCurrentItem(m_table->topLevelItem(m_table->topLevelItemCount() - 1));
        Q_EMIT changed();
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        const int row = selectedRow();
        if (row >= 0) {
            m_folders.removeAt(row);
            delete m_table->takeTopLevelItem(row);
            showSelected();
            Q_EMIT changed();
        }
    });
    connect(rescanNow, &QPushButton::clicked, this, [this] {
        const int row = selectedRow();
        if (row >= 0) {
            Search::Instant::rescan(pathOf(m_folders[row]));
        }
    });
    auto addExclude = [this](const QString &exclude) {
        if (!exclude.isEmpty() && m_excludes->findItems(exclude, Qt::MatchExactly).isEmpty()) {
            m_excludes->addItem(exclude);
            Q_EMIT changed();
        }
    };
    connect(excludeFolder, &QPushButton::clicked, this, [this, addExclude] {
        addExclude(QFileDialog::getExistingDirectory(this, i18nc("@title:window", "Exclude Folder"), QDir::homePath()));
    });
    connect(excludeName, &QPushButton::clicked, this, [this, addExclude] {
        addExclude(QInputDialog::getText(this, i18nc("@title:window", "Exclude Name"), i18nc("@label:textbox", "Name or pattern:")));
    });
    connect(excludeRemove, &QPushButton::clicked, this, [this] {
        if (m_excludes->currentItem()) {
            delete m_excludes->currentItem();
            Q_EMIT changed();
        }
    });

    auto timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &SearchSettingsPage::updateCounts);
    timer->start(1000);

    load();
}

void SearchSettingsPage::load()
{
    m_table->clear();
    m_folders.clear();
    for (const Folder &folder : Search::Instant::folders()) {
        addRow(folder);
    }
    m_excludes->clear();
    m_excludes->addItems(Search::Instant::excludes());
    m_isLoading = true;
    m_history->setChecked(SearchSettings::historyEnabled());
    m_historyAlways->setChecked(SearchSettings::historyAlwaysSuggest());
    m_historyForget->setChecked(SearchSettings::historyMaxDays() > 0);
    m_historyDays->setValue(SearchSettings::historyMaxDays() > 0 ? SearchSettings::historyMaxDays() : 90);
    m_historySize->setValue(SearchSettings::historySize());
    m_historyAlways->setEnabled(SearchSettings::historyEnabled());
    m_historyForget->setEnabled(SearchSettings::historyEnabled());
    m_historyDays->setEnabled(SearchSettings::historyEnabled() && m_historyForget->isChecked());
    m_historySize->setEnabled(SearchSettings::historyEnabled());
    m_typeMemory[std::clamp(SearchSettings::rememberTypeFilter(), 0, 2)]->setChecked(true);
    m_locationMemory[std::clamp(SearchSettings::rememberLocation(), 0, 2)]->setChecked(true);
    m_isLoading = false;
    if (m_table->topLevelItemCount() > 0) {
        m_table->setCurrentItem(m_table->topLevelItem(0));
    }
    showSelected();
    updateCounts();
}

void SearchSettingsPage::addRow(const Folder &folder)
{
    m_isLoading = true;
    m_folders.append(folder);
    auto item = new QTreeWidgetItem(m_table);
    item->setCheckState(0, folder.active ? Qt::Checked : Qt::Unchecked);
    item->setText(1, pathOf(folder));
    item->setText(2, QStringLiteral("—"));
    m_isLoading = false;
}

int SearchSettingsPage::selectedRow() const
{
    const auto selected = m_table->selectedItems();
    return selected.isEmpty() ? -1 : m_table->indexOfTopLevelItem(selected.first());
}

void SearchSettingsPage::showSelected()
{
    const int row = selectedRow();
    m_options->setEnabled(row >= 0);
    const Folder folder = row >= 0 ? m_folders[row] : Folder();

    m_isLoading = true;
    m_title->setText(row >= 0 ? i18nc("@title:group %1 is a folder", "For %1", pathOf(folder)) : QString());
    m_monitor->setChecked(folder.monitor);
    m_scanOnStart->setChecked(folder.scanOnStart);
    m_oneFileSystem->setChecked(folder.oneFileSystem);
    m_rescan->setChecked(folder.rescanMinutes > 0);
    m_hours->setValue(folder.rescanMinutes > 0 ? folder.rescanMinutes / 60 : 1);
    m_minutes->setValue(folder.rescanMinutes % 60);
    m_hours->setEnabled(folder.rescanMinutes > 0);
    m_minutes->setEnabled(folder.rescanMinutes > 0);
    m_networkNote->setVisible(row >= 0 && isNetworkFolder(pathOf(folder)));
    m_isLoading = false;
}

void SearchSettingsPage::storeSelected()
{
    const int row = selectedRow();
    if (m_isLoading || row < 0) {
        return;
    }
    Folder &folder = m_folders[row];
    folder.monitor = m_monitor->isChecked();
    folder.scanOnStart = m_scanOnStart->isChecked();
    folder.oneFileSystem = m_oneFileSystem->isChecked();
    folder.rescanMinutes = m_rescan->isChecked() ? std::max(1, m_hours->value() * 60 + m_minutes->value()) : 0;
    m_hours->setEnabled(m_rescan->isChecked());
    m_minutes->setEnabled(m_rescan->isChecked());
    Q_EMIT changed();
}

void SearchSettingsPage::updateCounts()
{
    for (int row = 0; row < m_folders.size(); ++row) {
        const auto status = Search::Instant::status(pathOf(m_folders[row]));
        QString text = status.files < 0 ? QStringLiteral("—") : locale().toString(status.files);
        if (status.scanning) {
            text = status.files < 0 ? i18nc("@item:intable", "Scanning…")
                                    : i18nc("@item:intable %1 is the number of files found so far", "Scanning… %1", locale().toString(status.files));
        }
        m_table->topLevelItem(row)->setText(2, text);
        if (row == m_table->indexOfTopLevelItem(m_table->currentItem())) {
            m_lastScan->setText(status.scanning ? i18nc("@info", "Scanning now")
                                    : status.lastScan == 0
                                    ? i18nc("@info", "Not scanned yet")
                                    : i18nc("@info %1 is date and time",
                                            "Last scanned: %1",
                                            OrcaDate::chosen() ? OrcaDate::iso(QDateTime::fromSecsSinceEpoch(status.lastScan))
                                                               : locale().toString(QDateTime::fromSecsSinceEpoch(status.lastScan), QLocale::ShortFormat)));
        }
    }
}

void SearchSettingsPage::applySettings()
{
    QStringList excludes;
    for (int i = 0; i < m_excludes->count(); ++i) {
        excludes.append(m_excludes->item(i)->text());
    }
    Search::Instant::save(m_folders, excludes);
    SearchSettings::setHistoryEnabled(m_history->isChecked());
    SearchSettings::setHistoryAlwaysSuggest(m_historyAlways->isChecked());
    SearchSettings::setHistoryMaxDays(m_historyForget->isChecked() ? m_historyDays->value() : 0);
    SearchSettings::setHistorySize(m_historySize->value());
    for (int i = 0; i < 3; ++i) {
        if (m_locationMemory[i]->isChecked()) {
            SearchSettings::setRememberLocation(i);
        }
        if (m_typeMemory[i]->isChecked()) {
            SearchSettings::setRememberTypeFilter(i);
        }
    }
    SearchSettings::self()->save();
}

void SearchSettingsPage::restoreDefaults()
{
    m_table->clear();
    m_folders.clear();
    m_excludes->clear();
    showSelected();
    m_history->setChecked(false);
    m_historyAlways->setChecked(false);
    m_historyForget->setChecked(false);
    m_historySize->setValue(500);
    m_typeMemory[0]->setChecked(true);
    m_locationMemory[0]->setChecked(true);
    Q_EMIT changed();
}

void SearchSettingsPage::openDialog(QWidget *parent)
{
    auto dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(i18nc("@title:window", "Search"));
    auto layout = new QVBoxLayout(dialog);
    auto page = new SearchSettingsPage(dialog);
    layout->addWidget(page);
    auto buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Apply |
        QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults);
    layout->addWidget(buttons);
    connect(buttons->button(QDialogButtonBox::RestoreDefaults),
            &QPushButton::clicked, page, &SearchSettingsPage::restoreDefaults);
    connect(buttons->button(QDialogButtonBox::Ok), &QPushButton::clicked, dialog, [page, dialog] {
        page->applySettings();
        dialog->accept();
    });
    connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, page, &SearchSettingsPage::applySettings);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    dialog->resize(dialog->fontMetrics().averageCharWidth() * 110, dialog->fontMetrics().height() * 30);
    dialog->show();
}
