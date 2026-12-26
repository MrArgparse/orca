/*
    This file is part of the KDE project
    SPDX-FileCopyrightText: 2024 Felix Ernst <felixernst@kde.org>

    SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
*/

#include "popup.h"
#include "settings/search/searchsettingspage.h"
#include <QPushButton>

#include "config-dolphin.h"
#include "dolphinpackageinstaller.h"
#include "global.h"
#include "instant/fileindex.h"
#include "instant/instantsearch.h"
#include "selectors/dateselector.h"
#include "selectors/filetypeselector.h"
#include "selectors/minimumratingselector.h"
#include "selectors/tagsselector.h"

#include <KContextualHelpButton>
#include <KDialogJobUiDelegate>
#include <KIO/ApplicationLauncherJob>
#include <KIO/CommandLauncherJob>
#include <KLocalizedString>
#include <KService>

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#ifdef Q_OS_WIN
#include <QDesktopServices>
#endif
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QRadioButton>
#include <QStandardPaths>
#include <QToolButton>
#include <QVBoxLayout>

using namespace Search;

QString Search::balooUiName()
{
    // i18n: Localized name for the Baloo search tool for use in user interfaces.
    return i18n("File Indexing");
};

Popup::Popup(std::shared_ptr<const DolphinQuery> dolphinQuery, QWidget *parent)
    : WidgetMenu{parent}
    , UpdatableStateInterface{std::move(dolphinQuery)}
{
}

QWidget *Popup::init()
{
    auto containerWidget = new QWidget{this};
    containerWidget->setContentsMargins(Dolphin::VERTICAL_SPACER_HEIGHT,
                                        Dolphin::VERTICAL_SPACER_HEIGHT,
                                        Dolphin::VERTICAL_SPACER_HEIGHT, // Using the same value for every spacing in this containerWidget looks nice.
                                        Dolphin::VERTICAL_SPACER_HEIGHT);
    auto verticalMainLayout = new QVBoxLayout{containerWidget};
    verticalMainLayout->setSpacing((2 * Dolphin::VERTICAL_SPACER_HEIGHT) / 3); // A bit less spacing between rows than when adding an explicit spacer.

    /// Add UI to switch between only searching in file names or also in contents.
    auto searchInLabel = new QLabel{i18nc("@title:group", "Search in:"), containerWidget};
    searchInLabel->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard | Qt::LinksAccessibleByKeyboard);
    verticalMainLayout->addWidget(searchInLabel);

    m_searchInFileNamesRadioButton = new QRadioButton{i18nc("@option:radio Search in:", "File names"), containerWidget};
    connect(m_searchInFileNamesRadioButton, &QAbstractButton::clicked, this, [this]() {
        if (m_searchConfiguration->searchThrough() == SearchThrough::FileNames) {
            return; // Already selected.
        }
        SearchSettings::setWhat(QStringLiteral("FileNames"));
        SearchSettings::self()->save();
        DolphinQuery searchConfigurationCopy = *m_searchConfiguration;
        searchConfigurationCopy.setSearchThrough(SearchThrough::FileNames);
        Q_EMIT configurationChanged(searchConfigurationCopy);
    });
    verticalMainLayout->addWidget(m_searchInFileNamesRadioButton);

    m_searchInFileContentsRadioButton = new QRadioButton{containerWidget};
    connect(m_searchInFileContentsRadioButton, &QAbstractButton::clicked, this, [this]() {
        if (m_searchConfiguration->searchThrough() == SearchThrough::FileContents) {
            return; // Already selected.
        }
        SearchSettings::setWhat(QStringLiteral("FileContents"));
        SearchSettings::self()->save();
        DolphinQuery searchConfigurationCopy = *m_searchConfiguration;
        searchConfigurationCopy.setSearchThrough(SearchThrough::FileContents);
        Q_EMIT configurationChanged(searchConfigurationCopy);
    });

    auto searchInButtonGroup = new QButtonGroup{this};
    searchInButtonGroup->addButton(m_searchInFileNamesRadioButton);
    searchInButtonGroup->addButton(m_searchInFileContentsRadioButton);

    /// Filters, the folders which are indexed, and help for content searches.
    verticalMainLayout->addSpacing(Dolphin::VERTICAL_SPACER_HEIGHT);

    m_contentsHelpButton = new KContextualHelpButton(xi18nc("@info about searching in file contents",
                                                            "<para>Searching in file contents reads the files, so press "
                                                            "<shortcut>Enter</shortcut> to start it. "
                                                            "<application>ripgrep</application> "
                                                            "makes it faster and <application>ripgrep-all</application> "
                                                            "also looks into file types such as pdf, docx and the subtitles "
                                                            "of videos, "
                                                            "if they are installed.</para>"),
                                                     m_searchInFileContentsRadioButton,
                                                     containerWidget);
    auto contentsRowLayout = new QHBoxLayout;
    contentsRowLayout->addWidget(m_searchInFileContentsRadioButton);
    contentsRowLayout->addWidget(m_contentsHelpButton);
    contentsRowLayout->addStretch(); // for left-alignment
    verticalMainLayout->insertLayout(2, contentsRowLayout);

    m_selectorsLayoutWidget = new QWidget{containerWidget};
    auto selectorsLayout = new QVBoxLayout{m_selectorsLayoutWidget};
    selectorsLayout->setContentsMargins(0, 0, 0, 0);
    selectorsLayout->setSpacing(verticalMainLayout->spacing());

    const std::pair<FileIndex::MatchOption, QString> matchOptions[] = {
        {FileIndex::MatchCase, i18nc("@option:check", "Match case")},
        {FileIndex::WholeWords, i18nc("@option:check", "Match whole words")},
        {FileIndex::MatchPath, i18nc("@option:check", "Match path")},
        {FileIndex::Regex, i18nc("@option:check", "Regular expression")},
    };
    for (const auto &[option, label] : matchOptions) {
        auto checkBox = new QCheckBox{label, containerWidget};
        checkBox->setProperty("matchOption", uint(option));
        connect(checkBox, &QAbstractButton::clicked, this, [this, option](bool checked) {
            const unsigned options = checked ? Instant::matchOptions() | option : Instant::matchOptions() & ~unsigned(option);
            Instant::setMatchOptions(options);
            DolphinQuery searchConfigurationCopy = *m_searchConfiguration;
            searchConfigurationCopy.setMatchOptions(options);
            Q_EMIT configurationChanged(searchConfigurationCopy);
        });
        selectorsLayout->addWidget(checkBox);
        m_matchCheckBoxes.append(checkBox);
    }
    selectorsLayout->addSpacing(Dolphin::VERTICAL_SPACER_HEIGHT);

    selectorsLayout->addWidget(new QLabel{i18nc("@title:group for filtering files based on their type", "File Type:"), containerWidget});
    m_typeSelector = new FileTypeSelector{m_searchConfiguration, containerWidget};
    connect(m_typeSelector, &FileTypeSelector::configurationChanged, this, &Popup::configurationChanged);
    selectorsLayout->addWidget(m_typeSelector);

    selectorsLayout->addWidget(new QLabel{i18nc("@title:group for filtering files by modified date", "Modified since:"), containerWidget});
    m_dateSelector = new DateSelector{m_searchConfiguration, containerWidget};
    connect(m_dateSelector, &DateSelector::configurationChanged, this, &Popup::configurationChanged);
    selectorsLayout->addWidget(m_dateSelector);
    verticalMainLayout->addWidget(m_selectorsLayoutWidget);

    verticalMainLayout->addSpacing(Dolphin::VERTICAL_SPACER_HEIGHT);
    auto foldersButton = new QPushButton{QIcon::fromTheme(QStringLiteral("configure")), i18nc("@action:button", "Indexed Folders…"), containerWidget};
    connect(foldersButton, &QPushButton::clicked, this, [this]() {
        close();
        SearchSettingsPage::openDialog(QApplication::activeWindow());
    });
    verticalMainLayout->addWidget(foldersButton);

    return containerWidget;
}

void Popup::updateState(const std::shared_ptr<const DolphinQuery> &dolphinQuery)
{
    m_searchInFileNamesRadioButton->setChecked(dolphinQuery->searchThrough() == SearchThrough::FileNames);
    m_searchInFileContentsRadioButton->setChecked(dolphinQuery->searchThrough() == SearchThrough::FileContents);

    const bool isContents = dolphinQuery->searchThrough() == SearchThrough::FileContents;
    m_searchInFileContentsRadioButton->setText(i18nc("@option:radio Search in:", "File contents (slower)"));
    m_contentsHelpButton->setVisible(isContents);

    // Type and date apply wherever Orca can check them; how names match only to searches for names
    const bool fromList = dolphinQuery->hasFilters();
    m_selectorsLayoutWidget->setVisible(fromList);
    for (QCheckBox *checkBox : std::as_const(m_matchCheckBoxes)) {
        checkBox->setVisible(!isContents);
    }
    if (fromList) {
        m_typeSelector->updateStateToMatch(dolphinQuery);
        m_dateSelector->updateStateToMatch(dolphinQuery);
        for (QCheckBox *checkBox : std::as_const(m_matchCheckBoxes)) {
            checkBox->setChecked(dolphinQuery->matchOptions() & checkBox->property("matchOption").toUInt());
        }
    }
    resizeToFitContents();
}
