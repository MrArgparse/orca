/*
 * SPDX-FileCopyrightText: 2006 Peter Penz (peter.penz@gmx.at) and Patrice Tremblay
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "folderstabssettingspage.h"
#include "dolphinmainwindow.h"
#include "dolphinviewcontainer.h"
#include "global.h"

#include <KActionCollection>
#include <KLocalizedString>
#include <KMessageBox>
#include <KProtocolManager>
#include <KXmlGuiWindow>

#ifndef IS_KCM
#include <QApplication>
#endif
#include "layouts/layouts.h"
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSpacerItem>

FoldersTabsSettingsPage::FoldersTabsSettingsPage(QWidget *parent)
    : SettingsPageBase(parent)
    , m_homeUrlBoxLayoutContainer(nullptr)
    , m_buttonBoxLayoutContainer(nullptr)
    , m_homeUrlRadioButton(nullptr)
    , m_homeUrl(nullptr)
    , m_rememberOpenedTabsRadioButton(nullptr)
    , m_alwaysShowTabBar(nullptr)
    , m_showCloseButtonOnTabs(nullptr)
    , m_openNewTabAfterLastTab(nullptr)
    , m_openNewTabAfterCurrentTab(nullptr)
    , m_splitView(nullptr)
    , m_filterBar(nullptr)
    , m_showFullPathInTitlebar(nullptr)
    , m_closeToTray(nullptr)
    , m_alwaysShowTrayIcon(nullptr)
    , m_queueTransfers(nullptr)
    , m_openExternallyCalledFolderInNewTab(nullptr)
    , m_closeSplitComboBox(nullptr)
{
    QFormLayout *topLayout = new QFormLayout(this);
    topLayout->setFormAlignment(Qt::AlignHCenter);
    const auto addSpacer = [topLayout] {
      topLayout->addItem(new QSpacerItem(0, Dolphin::VERTICAL_SPACER_HEIGHT,
                                         QSizePolicy::Fixed,
                                         QSizePolicy::Fixed));
    };

    // Show on startup
    m_rememberOpenedTabsRadioButton = new QRadioButton(i18nc("@option:radio Show on startup", "Folders, tabs, and window state from last time"), this);

    // create 'Home URL' editor
    m_homeUrlBoxLayoutContainer = new QWidget(this);
    m_homeUrlRadioButton = new QRadioButton(m_homeUrlBoxLayoutContainer);
    m_homeUrlRadioButton->setAccessibleName(i18nc("@option:radio", "Show home location on startup"));
    QHBoxLayout *homeUrlBoxLayout = new QHBoxLayout(m_homeUrlBoxLayoutContainer);
    homeUrlBoxLayout->setContentsMargins(0, 0, 0, 0);
    homeUrlBoxLayout->setSizeConstraint(QLayout::SetFixedSize);

    m_homeUrl = new QLineEdit();
    m_homeUrl->setClearButtonEnabled(true);
    // i18n: For entering the absolute path to a user-specified home folder. Default: /home/userName/
    m_homeUrl->setPlaceholderText(i18nc("@info:placeholder", "Enter home location path"));
    homeUrlBoxLayout->addWidget(m_homeUrl, 0, topLayout->formAlignment());
    m_homeUrl->setMinimumWidth(m_homeUrl->fontMetrics().horizontalAdvance(m_homeUrl->placeholderText()) * 2);

    QPushButton *selectHomeUrlButton = new QPushButton(QIcon::fromTheme(QStringLiteral("folder-open")), QString());
    homeUrlBoxLayout->addWidget(selectHomeUrlButton);

#ifndef QT_NO_ACCESSIBILITY
    selectHomeUrlButton->setAccessibleName(i18nc("@action:button", "Select Home Location"));
#endif

    connect(selectHomeUrlButton, &QPushButton::clicked, this, &FoldersTabsSettingsPage::selectHomeUrl);

    m_buttonBoxLayoutContainer = new QWidget(this);
    QHBoxLayout *buttonBoxLayout = new QHBoxLayout(m_buttonBoxLayoutContainer);
    buttonBoxLayout->setContentsMargins(0, 0, 0, 0);

#ifndef IS_KCM
    QPushButton *useCurrentButton = new QPushButton(i18nc("@action:button", "Use Current Location"));
    buttonBoxLayout->addWidget(useCurrentButton);
    connect(useCurrentButton, &QPushButton::clicked, this, &FoldersTabsSettingsPage::useCurrentLocation);
#endif
    QPushButton *useDefaultButton = new QPushButton(i18nc("@action:button", "Use Default Location"));
    buttonBoxLayout->addWidget(useDefaultButton);
    connect(useDefaultButton, &QPushButton::clicked, this, &FoldersTabsSettingsPage::useDefaultLocation);

    QButtonGroup *initialViewGroup = new QButtonGroup(this);
    initialViewGroup->addButton(m_rememberOpenedTabsRadioButton);
    initialViewGroup->addButton(m_homeUrlRadioButton);

    auto layoutRow = new QHBoxLayout;
    m_layoutRadioButton = new QRadioButton(i18nc("@option:radio Show on startup", "A saved layout:"), this);
    m_layout = new QComboBox(this);
    layoutRow->addWidget(m_layoutRadioButton);
    layoutRow->addWidget(m_layout, 1);
    initialViewGroup->addButton(m_layoutRadioButton);
    const QList<Layout> layouts = Layout::load();
    for (const Layout &layout : layouts) {
        m_layout->addItem(layout.name, layout.id);
    }
    if (layouts.isEmpty()) {
        m_layout->addItem(i18nc("@item:inlistbox", "None saved yet"));
        m_layoutRadioButton->setEnabled(false);
        m_layout->setEnabled(false);
    }

    topLayout->addRow(i18nc("@label:textbox", "Show on startup:"), m_rememberOpenedTabsRadioButton);

    QGridLayout *startInLocationLayout = new QGridLayout();
    startInLocationLayout->setHorizontalSpacing(0);
    startInLocationLayout->setContentsMargins(0, 0, 0, 0);
    startInLocationLayout->addWidget(m_homeUrlRadioButton, 0, 0);
    startInLocationLayout->addWidget(m_homeUrlBoxLayoutContainer, 0, 1);
    startInLocationLayout->addWidget(m_buttonBoxLayoutContainer, 1, 1);

    topLayout->addRow(QString(), startInLocationLayout);
    topLayout->addRow(QString(), layoutRow);

    topLayout->addItem(new QSpacerItem(0, Dolphin::VERTICAL_SPACER_HEIGHT, QSizePolicy::Fixed, QSizePolicy::Fixed));
    // Opening Folders
    auto *openingFoldersLabel = new QLabel{i18nc("@label:checkbox", "Opening Folders:")};
    m_openExternallyCalledFolderInNewTab = new QCheckBox(i18nc("@option:check Opening Folders", "Keep a single Orca window, opening new folders in tabs"));
    openingFoldersLabel->setAccessibleName(m_openExternallyCalledFolderInNewTab->text());
    topLayout->addRow(openingFoldersLabel, m_openExternallyCalledFolderInNewTab);
    // Window
    auto *windowLabel = new QLabel{i18nc("@label:checkbox", "Window:")};
    m_showFullPathInTitlebar = new QCheckBox(i18nc("@option:check Startup Settings", "Show full path in title bar"));
    windowLabel->setAccessibleName(m_showFullPathInTitlebar->text());
    topLayout->addRow(windowLabel, m_showFullPathInTitlebar);
    m_closeToTray = new QCheckBox(i18nc("@option:check Window Settings", "Closing the window keeps Orca running in the system tray"));
    m_closeToTray->setToolTip(i18nc("@info:tooltip", "Changes to indexed folders go on being noticed. Quit from the tray icon, or with Ctrl+Q."));
    topLayout->addRow(QString(), m_closeToTray);
    m_alwaysShowTrayIcon = new QCheckBox(i18nc("@option:check Window Settings", "Always show the tray icon"));
    topLayout->addRow(QString(), m_alwaysShowTrayIcon);
    m_trayIconStyle = new QComboBox;
    m_trayIconStyle->addItem(i18nc("@item:inlistbox Tray icon", "Colored"));
    m_trayIconStyle->addItem(i18nc("@item:inlistbox Tray icon", "Plasma style"));
    m_trayIconStyle->addItem(i18nc("@item:inlistbox Tray icon", "Plasma style with wave"));
    topLayout->addRow(i18nc("@label:listbox", "Tray icon:"), m_trayIconStyle);

    addSpacer();
    m_queueTransfers = new QCheckBox(i18nc("@option:check", "Queue copies and moves that share a drive or server"));
    topLayout->addRow(i18nc("@label", "Transfers:"), m_queueTransfers);

    addSpacer();
    m_tabSearch = new QCheckBox(i18nc("@option:check Window Settings", "Search box above vertical tabs"));
    topLayout->addRow(i18nc("@title:group", "Panels:"), m_tabSearch);
    m_showPanelHeaders = new QCheckBox(i18nc("@option:check Window Settings", "Show panel headers"));
    m_showPanelHeaders->setToolTip(
        i18nc("@info:tooltip",
              "Includes the Tabs header. Without headers, panels cannot be dragged or closed with the mouse. Use the Panels menu or the shortcuts."));
    topLayout->addRow(QString(), m_showPanelHeaders);
    m_panelSizeGuides =
        new QCheckBox(i18nc("@option:check Window Settings",
                            "Show guides when panel sizes line up"));
    topLayout->addRow(QString(), m_panelSizeGuides);
    auto resetPanelSizes =
        new QPushButton(i18nc("@action:button", "Reset Panel Sizes"));
    resetPanelSizes->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    topLayout->addRow(QString(), resetPanelSizes);
    // Done at once, on the window the dialog belongs to
    connect(resetPanelSizes, &QPushButton::clicked, this, [this] {
      if (auto window =
              qobject_cast<KXmlGuiWindow *>(this->window()->parentWidget())) {
        if (QAction *action = window->actionCollection()->action(
                QStringLiteral("reset_panel_sizes"))) {
          action->trigger();
        }
      }
    });

    addSpacer();
    m_filterBar = new QCheckBox(i18nc("@option:check Window Startup Settings", "Show filter bar"));
    topLayout->addRow(i18nc("@title:group", "View:"), m_filterBar);

    addSpacer();

    // Tabs properties
    m_alwaysShowTabBar = new QCheckBox(i18nc("@option:check", "Always show tab bar"));
    topLayout->addRow(i18nc("@title:group", "Tab bar:"), m_alwaysShowTabBar);
    m_showCloseButtonOnTabs = new QCheckBox(i18nc("@option:check", "Show close button on tabs"));
    topLayout->addRow(QString(), m_showCloseButtonOnTabs);

    addSpacer();
    m_tabStyleAutoWidth = new QRadioButton(i18nc("@option:radio size as in tab width", "Tab width adapts to folder name"));
    m_tabStyleFixed = new QRadioButton(i18nc("@option:radio size as in tab width", "Tabs all have the same fixed width"));
    m_tabStyleFullWidth = new QRadioButton(i18nc("@option:radio width as in tab width", "Tabs span the available width"));
    QButtonGroup *tabStyleGroup = new QButtonGroup(this);
    tabStyleGroup->addButton(m_tabStyleAutoWidth);
    tabStyleGroup->addButton(m_tabStyleFixed);
    tabStyleGroup->addButton(m_tabStyleFullWidth);
    topLayout->addRow(i18nc("@label:checkbox", "Tab width:"),
                      m_tabStyleAutoWidth);
    topLayout->addRow(QString(), m_tabStyleFixed);
    topLayout->addRow(QString(), m_tabStyleFullWidth);

    addSpacer();
    m_openNewTabAfterCurrentTab = new QRadioButton(i18nc("option:radio", "After current tab"));
    m_openNewTabAfterLastTab = new QRadioButton(i18nc("option:radio", "At end of tab bar"));
    QButtonGroup *tabsBehaviorGroup = new QButtonGroup(this);
    tabsBehaviorGroup->addButton(m_openNewTabAfterCurrentTab);
    tabsBehaviorGroup->addButton(m_openNewTabAfterLastTab);
    topLayout->addRow(i18nc("@title:group", "Open new tabs: "), m_openNewTabAfterCurrentTab);
    topLayout->addRow(QString(), m_openNewTabAfterLastTab);

    // The + button of the tabs of a pane
    m_newTabOpensFolder = new QCheckBox(i18nc("@option:check", "Open this folder instead of the current one:"));
    topLayout->addRow(i18nc("@title:group", "New tab button: "), m_newTabOpensFolder);
    auto newTabFolderRow = new QWidget;
    auto newTabFolderLayout = new QHBoxLayout(newTabFolderRow);
    newTabFolderLayout->setContentsMargins(0, 0, 0, 0);
    m_newTabFolder = new QLineEdit;
    m_newTabFolder->setClearButtonEnabled(true);
    auto browse = new QPushButton(QIcon::fromTheme(QStringLiteral("folder-open")), QString());
    browse->setToolTip(i18nc("@info:tooltip", "Choose a folder"));
    browse->setAccessibleName(browse->toolTip());
    newTabFolderLayout->addWidget(m_newTabFolder);
    newTabFolderLayout->addWidget(browse);
    topLayout->addRow(QString(), newTabFolderRow);
    newTabFolderRow->setEnabled(false);
    connect(m_newTabOpensFolder, &QCheckBox::toggled, newTabFolderRow, &QWidget::setEnabled);
    connect(browse, &QPushButton::clicked, this, [this] {
        const QUrl start = QUrl::fromUserInput(m_newTabFolder->text(), QString(), QUrl::AssumeLocalFile);
        const QUrl url = QFileDialog::getExistingDirectoryUrl(this, QString(), start);
        if (!url.isEmpty()) {
            m_newTabFolder->setText(url.toDisplayString(QUrl::PreferLocalFile));
        }
    });
    m_duplicateOnDoubleClick = new QCheckBox(i18nc("@option:check", "Double-clicking a tab duplicates it"));
    topLayout->addRow(QString(), m_duplicateOnDoubleClick);

    topLayout->addItem(new QSpacerItem(0, Dolphin::VERTICAL_SPACER_HEIGHT, QSizePolicy::Fixed, QSizePolicy::Fixed));

    // Close split view properties
    QLabel *closeSplitViewLabel{new QLabel(i18nc("@info", "When closing a split view"))};
    m_closeSplitComboBox = new QComboBox(this);
    m_closeSplitComboBox->addItems({i18n("Close the active pane"), i18n("Close the inactive pane"), i18n("Close the right pane")});
    QHBoxLayout *closeSplitViewHLayout{new QHBoxLayout()};
    QWidget *closeSplitViewWidget{new QWidget()};
    closeSplitViewWidget->setLayout(closeSplitViewHLayout);
    closeSplitViewHLayout->addWidget(closeSplitViewLabel);
    closeSplitViewHLayout->setContentsMargins(0, 0, 0, 0);
    closeSplitViewHLayout->addWidget(m_closeSplitComboBox);
    QLabel *splitViewLabel{new QLabel(i18nc("@title:group", "Split view: "))};
    splitViewLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::MinimumExpanding);
    topLayout->addRow(splitViewLabel, closeSplitViewWidget);

    // 'Begin in split view mode'
    m_splitView = new QCheckBox(i18nc("@option:check Startup Settings", "Open new windows in split view mode"));
    topLayout->addRow(QString(), m_splitView);

    loadSettings();

    updateInitialViewOptions();

    connect(m_homeUrl, &QLineEdit::textChanged, this, &FoldersTabsSettingsPage::slotSettingsChanged);
    connect(m_rememberOpenedTabsRadioButton, &QRadioButton::toggled, this, &FoldersTabsSettingsPage::slotSettingsChanged);
    connect(m_homeUrlRadioButton, &QRadioButton::toggled, this, &FoldersTabsSettingsPage::slotSettingsChanged);
    connect(m_layoutRadioButton, &QRadioButton::toggled, this, &FoldersTabsSettingsPage::slotSettingsChanged);
    connect(m_layout, &QComboBox::currentIndexChanged, this, &FoldersTabsSettingsPage::changed);

    connect(m_splitView, &QCheckBox::toggled, this, &FoldersTabsSettingsPage::slotSettingsChanged);
    connect(m_filterBar, &QCheckBox::toggled, this, &FoldersTabsSettingsPage::slotSettingsChanged);

    connect(m_openExternallyCalledFolderInNewTab, &QCheckBox::toggled, this, &FoldersTabsSettingsPage::slotSettingsChanged);
    connect(m_showFullPathInTitlebar, &QCheckBox::toggled, this, &FoldersTabsSettingsPage::slotSettingsChanged);
    connect(m_closeToTray, &QCheckBox::toggled, this, &FoldersTabsSettingsPage::slotSettingsChanged);
    connect(m_alwaysShowTrayIcon, &QCheckBox::toggled, this, &FoldersTabsSettingsPage::slotSettingsChanged);
    connect(m_trayIconStyle, &QComboBox::currentIndexChanged, this, &FoldersTabsSettingsPage::slotSettingsChanged);
    connect(m_queueTransfers, &QCheckBox::toggled, this, &FoldersTabsSettingsPage::changed);
    connect(m_tabSearch, &QCheckBox::toggled, this, &FoldersTabsSettingsPage::changed);
    connect(m_showPanelHeaders, &QCheckBox::toggled, this, &FoldersTabsSettingsPage::changed);
    connect(m_panelSizeGuides, &QCheckBox::toggled, this,
            &FoldersTabsSettingsPage::changed);
    connect(m_newTabOpensFolder, &QCheckBox::toggled, this, &FoldersTabsSettingsPage::changed);
    connect(m_newTabFolder, &QLineEdit::textChanged, this, &FoldersTabsSettingsPage::changed);
    connect(m_duplicateOnDoubleClick, &QCheckBox::toggled, this, &FoldersTabsSettingsPage::changed);

    connect(m_closeSplitComboBox, qOverload<int>(&QComboBox::currentIndexChanged), this, &FoldersTabsSettingsPage::changed);

    connect(m_alwaysShowTabBar, &QCheckBox::toggled, this, &FoldersTabsSettingsPage::changed);
    connect(m_showCloseButtonOnTabs, &QCheckBox::toggled, this, &FoldersTabsSettingsPage::changed);

    connect(m_openNewTabAfterCurrentTab, &QRadioButton::toggled, this, &FoldersTabsSettingsPage::changed);
    connect(m_openNewTabAfterLastTab, &QRadioButton::toggled, this, &FoldersTabsSettingsPage::changed);

    connect(m_tabStyleAutoWidth, &QRadioButton::toggled, this, &FoldersTabsSettingsPage::slotSettingsChanged);
    connect(m_tabStyleFixed, &QRadioButton::toggled, this, &FoldersTabsSettingsPage::slotSettingsChanged);
    connect(m_tabStyleFullWidth, &QRadioButton::toggled, this, &FoldersTabsSettingsPage::slotSettingsChanged);
}

FoldersTabsSettingsPage::~FoldersTabsSettingsPage() = default;

void FoldersTabsSettingsPage::applySettings()
{
    GeneralSettings *settings = GeneralSettings::self();

    settings->setCloseSplitViewChoice(m_closeSplitComboBox->currentIndex());

    const QUrl url(QUrl::fromUserInput(m_homeUrl->text(), QString(), QUrl::AssumeLocalFile));
    if (url.isValid() && KProtocolManager::supportsListing(url)) {
        KIO::StatJob *job = KIO::stat(url, KIO::StatJob::SourceSide, KIO::StatDetail::StatBasic, KIO::JobFlag::HideProgressInfo);
        connect(job, &KJob::result, this, [this, settings, url](KJob *job) {
            if (job->error() == 0 && qobject_cast<KIO::StatJob *>(job)->statResult().isDir()) {
                settings->setHomeUrl(url.toDisplayString(QUrl::PreferLocalFile));
            } else {
                showSetDefaultDirectoryError();
            }
        });
    } else {
        showSetDefaultDirectoryError();
    }

    // Remove saved state if "remember open tabs" has been turned off
    if (!m_rememberOpenedTabsRadioButton->isChecked()) {
        KConfigGroup windowState{KSharedConfig::openConfig(QStringLiteral("orca-filesrc")), QStringLiteral("WindowState")};
        if (windowState.exists()) {
            windowState.deleteGroup();
        }
    }

    settings->setRememberOpenedTabs(m_rememberOpenedTabsRadioButton->isChecked());
    Layout::setOpenAtStartup(m_layoutRadioButton->isChecked());
    if (m_layoutRadioButton->isChecked()) {
        Layout::setDefaultId(m_layout->currentData().toString());
    }
    settings->setSplitView(m_splitView->isChecked());
    settings->setFilterBar(m_filterBar->isChecked());
    settings->setOpenExternallyCalledFolderInNewTab(m_openExternallyCalledFolderInNewTab->isChecked());
    settings->setShowFullPathInTitlebar(m_showFullPathInTitlebar->isChecked());
    settings->setCloseToTray(m_closeToTray->isChecked());
    settings->setAlwaysShowTrayIcon(m_alwaysShowTrayIcon->isChecked());
    settings->setTrayIconStyle(m_trayIconStyle->currentIndex());
    settings->setQueueTransfers(m_queueTransfers->isChecked());
    settings->setTabSearch(m_tabSearch->isChecked());
    settings->setShowPanelHeaders(m_showPanelHeaders->isChecked());
    settings->setPanelSizeGuides(m_panelSizeGuides->isChecked());
    settings->setNewTabOpensFolder(m_newTabOpensFolder->isChecked());
    settings->setNewTabFolder(m_newTabFolder->text());
    settings->setDuplicateTabOnDoubleClick(m_duplicateOnDoubleClick->isChecked());

    settings->setAlwaysShowTabBar(m_alwaysShowTabBar->isChecked());
    settings->setShowCloseButtonOnTabs(m_showCloseButtonOnTabs->isChecked());

    settings->setOpenNewTabAfterLastTab(m_openNewTabAfterLastTab->isChecked());

    if (m_tabStyleFixed->isChecked()) {
        settings->setTabStyle(GeneralSettings::EnumTabStyle::FixedSize);
    } else if (m_tabStyleFullWidth->isChecked()) {
        settings->setTabStyle(GeneralSettings::EnumTabStyle::FullWidth);
    } else {
        settings->setTabStyle(GeneralSettings::EnumTabStyle::AutoSize);
    }

    settings->save();
}

void FoldersTabsSettingsPage::restoreDefaults()
{
    GeneralSettings *settings = GeneralSettings::self();
    settings->useDefaults(true);
    loadSettings();
    settings->useDefaults(false);
}

void FoldersTabsSettingsPage::slotSettingsChanged()
{
    // Provide a hint that the startup settings have been changed. This allows the views
    // to apply the startup settings only if they have been explicitly changed by the user
    // (see bug #254947).
    GeneralSettings::setModifiedStartupSettings(true);

    // Enable and disable home URL controls appropriately
    updateInitialViewOptions();
    Q_EMIT changed();
}

void FoldersTabsSettingsPage::updateInitialViewOptions()
{
    m_homeUrlBoxLayoutContainer->setEnabled(m_homeUrlRadioButton->isChecked());
    m_buttonBoxLayoutContainer->setEnabled(m_homeUrlRadioButton->isChecked());
}

void FoldersTabsSettingsPage::selectHomeUrl()
{
    const QUrl homeUrl(QUrl::fromUserInput(m_homeUrl->text(), QString(), QUrl::AssumeLocalFile));
    QUrl url = QFileDialog::getExistingDirectoryUrl(this, QString(), homeUrl);
    if (!url.isEmpty()) {
        m_homeUrl->setText(url.toDisplayString(QUrl::PreferLocalFile));
        slotSettingsChanged();
    }
}

void FoldersTabsSettingsPage::useCurrentLocation()
{
#ifndef IS_KCM
    DolphinMainWindow *mainWindow = nullptr;
    const auto topLevelsWidgets = QApplication::topLevelWidgets();
    for (const auto widget : topLevelsWidgets) {
        mainWindow = qobject_cast<DolphinMainWindow *>(widget);
        if (mainWindow) {
            break;
        }
    }

    if (mainWindow) {
        m_url = mainWindow->activeViewContainer()->url();
    }
#endif
    m_homeUrl->setText(m_url.toDisplayString(QUrl::PreferLocalFile));
}

void FoldersTabsSettingsPage::useDefaultLocation()
{
    m_homeUrl->setText(QDir::homePath());
}

void FoldersTabsSettingsPage::loadSettings()
{
    const QUrl url(Dolphin::homeUrl());
    m_homeUrl->setText(url.toDisplayString(QUrl::PreferLocalFile));
    m_rememberOpenedTabsRadioButton->setChecked(GeneralSettings::rememberOpenedTabs());
    const bool layoutAtStartup = !GeneralSettings::rememberOpenedTabs() && Layout::openAtStartup() && m_layoutRadioButton->isEnabled();
    m_homeUrlRadioButton->setChecked(!GeneralSettings::rememberOpenedTabs() && !layoutAtStartup);
    m_layoutRadioButton->setChecked(layoutAtStartup);
    m_layout->setCurrentIndex(qMax(0, m_layout->findData(Layout::defaultId())));
    m_splitView->setChecked(GeneralSettings::splitView());
    m_filterBar->setChecked(GeneralSettings::filterBar());
    m_showFullPathInTitlebar->setChecked(GeneralSettings::showFullPathInTitlebar());
    m_closeToTray->setChecked(GeneralSettings::closeToTray());
    m_alwaysShowTrayIcon->setChecked(GeneralSettings::alwaysShowTrayIcon());
    m_trayIconStyle->setCurrentIndex(GeneralSettings::trayIconStyle());
    m_queueTransfers->setChecked(GeneralSettings::queueTransfers());
    m_tabSearch->setChecked(GeneralSettings::tabSearch());
    m_showPanelHeaders->setChecked(GeneralSettings::showPanelHeaders());
    m_panelSizeGuides->setChecked(GeneralSettings::panelSizeGuides());
    m_newTabOpensFolder->setChecked(GeneralSettings::newTabOpensFolder());
    m_newTabFolder->setText(GeneralSettings::newTabFolder());
    m_duplicateOnDoubleClick->setChecked(GeneralSettings::duplicateTabOnDoubleClick());
    m_openExternallyCalledFolderInNewTab->setChecked(GeneralSettings::openExternallyCalledFolderInNewTab());

    m_closeSplitComboBox->setCurrentIndex(GeneralSettings::closeSplitViewChoice());

    m_alwaysShowTabBar->setChecked(GeneralSettings::alwaysShowTabBar());
    m_showCloseButtonOnTabs->setChecked(GeneralSettings::showCloseButtonOnTabs());

    m_openNewTabAfterLastTab->setChecked(GeneralSettings::openNewTabAfterLastTab());
    m_openNewTabAfterCurrentTab->setChecked(!m_openNewTabAfterLastTab->isChecked());

    m_tabStyleAutoWidth->setChecked(GeneralSettings::tabStyle() == GeneralSettings::EnumTabStyle::AutoSize);
    m_tabStyleFixed->setChecked(GeneralSettings::tabStyle() == GeneralSettings::EnumTabStyle::FixedSize);
    m_tabStyleFullWidth->setChecked(GeneralSettings::tabStyle() == GeneralSettings::EnumTabStyle::FullWidth);
}

void FoldersTabsSettingsPage::showSetDefaultDirectoryError()
{
    KMessageBox::error(this, i18nc("@info", "The location for the home folder is invalid or does not exist, it will not be applied."));
}

#include "moc_folderstabssettingspage.cpp"
