/*
 * SPDX-FileCopyrightText: 2006 Peter Penz (peter.penz@gmx.at) and Cvetoslav Ludmiloff
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "dolphincontextmenu.h"
#include "keepmenuopen.h"

#include "customactions/customactions.h"

#include "dolphin_contextmenusettings.h"
#include "dolphin_generalsettings.h"
#include "dolphinmainwindow.h"
#include "dolphinnewfilemenu.h"
#include "dolphinplacesmodelsingleton.h"
#include "dolphinremoveaction.h"
#include "dolphinviewcontainer.h"
#include "global.h"
#include "kitemviews/private/folderlabels.h"
#include "search/dolphinquery.h"
#include "settings/dolphinsettingsdialog.h"
#include "trash/dolphintrash.h"
#include "views/dolphinview.h"

#include <KActionCollection>
#include <KCoreDirLister>
#include <KDirNotify>
#include <KFileItemListProperties>
#include <KFileMetaData/UserMetaData>
#include <KHamburgerMenu>
#include <KIO/EmptyTrashJob>
#include <KIO/JobUiDelegate>
#include <KIO/Paste>
#include <KIO/RestoreJob>
#include <KJobWidgets>
#include <KLocalizedString>
#include <KNewFileMenu>
#include <KStandardAction>
#include <QActionGroup>
#include <QFileInfo>
#include <QInputDialog>
#include <QMenu>
#include <QPainter>

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QKeyEvent>

DolphinContextMenu::DolphinContextMenu(DolphinMainWindow *parent,
                                       const KFileItem &fileInfo,
                                       const KFileItemList &selectedItems,
                                       const QUrl &baseUrl,
                                       KFileItemActions *fileItemActions)
    : QMenu(parent)
    , m_mainWindow(parent)
    , m_fileInfo(fileInfo)
    , m_baseUrl(baseUrl)
    , m_baseFileItem(nullptr)
    , m_selectedItems(selectedItems)
    , m_selectedItemsProperties(nullptr)
    , m_context(NoContext)
    , m_copyToMenu(parent)
    , m_removeAction(nullptr)
    , m_fileItemActions(fileItemActions)
{
    KeepMenuOpen::mark(this);
    QApplication::instance()->installEventFilter(this);

    addAllActions();
}

DolphinContextMenu::~DolphinContextMenu()
{
    delete m_baseFileItem;
    m_baseFileItem = nullptr;
    delete m_selectedItemsProperties;
    m_selectedItemsProperties = nullptr;
}

void DolphinContextMenu::addAllActions()
{
    static_cast<KHamburgerMenu *>(m_mainWindow->actionCollection()->action(QStringLiteral("hamburger_menu")))->addToMenu(this);

    // get the context information
    const auto scheme = m_baseUrl.scheme();
    if (scheme == QLatin1String("trash")) {
        m_context |= TrashContext;
    } else if (scheme.contains(QLatin1String("search"))) {
        const auto query = Search::DolphinQuery(m_baseUrl, QUrl());
        const bool allItemsInTrash = std::all_of(m_selectedItems.cbegin(), m_selectedItems.cend(), [](const KFileItem &item) {
            return item.url().scheme() == QLatin1String("trash");
        });
        // With nothing selected "all of them" would be true of any search
        if (query.searchPath().scheme() == QLatin1String("trash") || (!m_selectedItems.isEmpty() && allItemsInTrash)) {
            m_context |= TrashContext;
        } else {
            m_context |= SearchContext;
        }
    } else if (scheme.contains(QLatin1String("timeline"))) {
        m_context |= TimelineContext;
    } else if (scheme == QStringLiteral("recentlyused")) {
        m_context |= RecentlyUsedContext;
    } else if (scheme == QStringLiteral("snapshot")) {
        const auto snapshotMode = m_baseUrl.path().section(QChar('/'), 0, 0, QString::SectionSkipEmpty);
        if (snapshotMode == QLatin1String("file")) {
            m_context = FileSnapshotsContext;
        }
    }

    if (!m_fileInfo.isNull() && !m_selectedItems.isEmpty()) {
        m_context |= ItemContext;
        // TODO: handle other use cases like devices + desktop files
    }

    // open the corresponding popup for the context
    if (m_context & TrashContext) {
        if (m_context & ItemContext) {
            addTrashItemContextMenu();
        } else {
            addTrashContextMenu();
        }
    } else if (m_context & ItemContext) {
        addItemContextMenu();
    } else if (m_context & SearchContext) {
        addSearchViewportContextMenu();
    } else {
        addViewportContextMenu();
    }
}

bool DolphinContextMenu::eventFilter(QObject *object, QEvent *event)
{
    Q_UNUSED(object)

    if (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) {
        QKeyEvent *keyEvent = static_cast<QKeyEvent *>(event);

        if (m_removeAction && keyEvent->key() == Qt::Key_Shift) {
            if (event->type() == QEvent::KeyPress) {
                m_removeAction->update(DolphinRemoveAction::ShiftState::Pressed);
            } else {
                m_removeAction->update(DolphinRemoveAction::ShiftState::Released);
            }
        }
    }

    return false;
}

void DolphinContextMenu::addTrashContextMenu()
{
    // Insert 'Sort By' and 'View Mode'
    if (ContextMenuSettings::showSortBy()) {
        addAction(m_mainWindow->actionCollection()->action(QStringLiteral("sort")));
    }
    if (ContextMenuSettings::showViewMode()) {
        addAction(m_mainWindow->actionCollection()->action(QStringLiteral("view_mode")));
    }

    if (ContextMenuSettings::showSortBy() || ContextMenuSettings::showViewMode()) {
        addSeparator();
    }

    Q_ASSERT(m_context & TrashContext);

    QAction *emptyTrashAction = addAction(QIcon::fromTheme(QStringLiteral("edit-delete")), i18nc("@action:inmenu", "Empty Trash"), this, [this]() {
        Trash::empty(m_mainWindow);
    });
    emptyTrashAction->setEnabled(!Trash::isEmpty());

    connect(&Trash::instance(), &Trash::emptinessChanged, this, [emptyTrashAction](bool isEmpty) {
        emptyTrashAction->setEnabled(!isEmpty);
    });

    addSeparator();

    auto *configureTrashAction = new QAction(QIcon::fromTheme(QStringLiteral("configure")), i18nc("@action:inmenu", "Configure Trash…"), this);
    connect(configureTrashAction, &QAction::triggered, this, &DolphinContextMenu::configureTrash);
    addAction(configureTrashAction);
}

void DolphinContextMenu::configureTrash()
{
    DolphinSettingsDialog *settingsDialog = new DolphinSettingsDialog(m_baseUrl, m_mainWindow);
    settingsDialog->setCurrentPage(settingsDialog->trashSettings);
    settingsDialog->setAttribute(Qt::WA_DeleteOnClose);
    settingsDialog->show();
}

void DolphinContextMenu::addTrashItemContextMenu()
{
    Q_ASSERT(m_context & TrashContext);
    Q_ASSERT(m_context & ItemContext);

    addAction(QIcon::fromTheme(QStringLiteral("edit-reset")),
              i18ncp("@action:inmenu Restore the selected files that are in the trash to the place they lived at the moment they were trashed. Minimize the "
                     "length of this string if possible.",
                     "Restore to Former Location",
                     "Restore to Former Locations",
                     m_selectedItems.count()),
              this,
              [this]() {
                  QList<QUrl> selectedUrls;
                  selectedUrls.reserve(m_selectedItems.count());
                  for (const KFileItem &item : std::as_const(m_selectedItems)) {
                      selectedUrls.append(item.url());
                  }

                  KIO::RestoreJob *job = KIO::restoreFromTrash(selectedUrls);
                  KJobWidgets::setWindow(job, m_mainWindow);
                  job->uiDelegate()->setAutoErrorHandlingEnabled(true);
              });

    addSeparator();

    addAction(m_mainWindow->actionCollection()->action(KStandardAction::name(KStandardAction::Cut)));
    addAction(m_mainWindow->actionCollection()->action(KStandardAction::name(KStandardAction::Copy)));

    addSeparator();

    QAction *deleteAction = m_mainWindow->actionCollection()->action(KStandardAction::name(KStandardAction::DeleteFile));
    addAction(deleteAction);

    addSeparator();

    addAction(m_mainWindow->actionCollection()->action(QStringLiteral("properties")));
}

void DolphinContextMenu::addDirectoryItemContextMenu()
{
    // insert 'Open in new window' and 'Open in new tab' entries
    const KFileItemListProperties &selectedItemsProps = selectedItemsProperties();
    if (ContextMenuSettings::showOpenInNewTab()) {
        addAction(m_mainWindow->actionCollection()->action(QStringLiteral("open_in_new_tab")));
    }
    if (ContextMenuSettings::showOpenInNewWindow()) {
        addAction(m_mainWindow->actionCollection()->action(QStringLiteral("open_in_new_window")));
    }

    if (ContextMenuSettings::showOpenInSplitView()) {
        addAction(m_mainWindow->actionCollection()->action(QStringLiteral("open_in_split_view")));
    }

    // Insert 'Open With' entries
    addOpenWithActions();

    // set up 'Create New' menu
    QAction *newDirAction = m_mainWindow->actionCollection()->action(QStringLiteral("create_subdir"));
    QAction *newFileAction = m_mainWindow->actionCollection()->action(QStringLiteral("create_file"));
    // Do not parent this to the menu, it has to outlive it. It is deleted manually below once a file has been created.
    DolphinNewFileMenu *newFileMenu = new DolphinNewFileMenu(newDirAction, newFileAction, m_mainWindow);
    newFileMenu->checkUpToDate();
    newFileMenu->setWorkingDirectory(m_fileInfo.url());
    newFileMenu->setEnabled(selectedItemsProps.supportsWriting());
    connect(newFileMenu, &DolphinNewFileMenu::fileCreated, newFileMenu, &DolphinNewFileMenu::deleteLater);
    connect(newFileMenu, &DolphinNewFileMenu::fileCreationRejected, newFileMenu, &DolphinNewFileMenu::deleteLater);
    connect(newFileMenu, &DolphinNewFileMenu::directoryCreated, newFileMenu, [newFileMenu, mainWindow = m_mainWindow](const QUrl &newDirectory) {
        mainWindow->activeViewContainer()->view()->expandToUrl(newDirectory);
        newFileMenu->deleteLater();
    });
    connect(newFileMenu, &DolphinNewFileMenu::directoryCreationRejected, newFileMenu, &DolphinNewFileMenu::deleteLater);
    connect(newFileMenu, &DolphinNewFileMenu::folderRequested, m_mainWindow, [newFileMenu, mainWindow = m_mainWindow](const QUrl &parent) {
        mainWindow->createDirectory(parent);
        newFileMenu->deleteLater();
    });

    QMenu *menu = newFileMenu->menu();
    menu->setTitle(i18nc("@title:menu Create new folder, file, link, etc.", "Create New"));
    menu->setIcon(QIcon::fromTheme(QStringLiteral("list-add")));
    addMenu(menu);

    addSeparator();
}

void DolphinContextMenu::addOpenParentFolderActions()
{
    addAction(QIcon::fromTheme(QStringLiteral("document-open-folder")), i18nc("@action:inmenu", "Open Path"), [this]() {
        const QUrl url = m_fileInfo.targetUrl();
        const QUrl parentUrl = KIO::upUrl(url);
        m_mainWindow->changeUrl(parentUrl);
        m_mainWindow->activeViewContainer()->view()->markUrlsAsSelected({url});
        m_mainWindow->activeViewContainer()->view()->markUrlAsCurrent(url);
    });

    addAction(QIcon::fromTheme(QStringLiteral("tab-new")), i18nc("@action:inmenu", "Open Path in New Tab"), [this]() {
        const QUrl url = m_fileInfo.targetUrl();
        const QUrl parentUrl = KIO::upUrl(url);
        DolphinTabPage *tabPage = m_mainWindow->openNewTab(parentUrl);
        tabPage->activeViewContainer()->view()->markUrlsAsSelected({url});
        tabPage->activeViewContainer()->view()->markUrlAsCurrent(url);
    });

    addAction(QIcon::fromTheme(QStringLiteral("window-new")), i18nc("@action:inmenu", "Open Path in New Window"), [this]() {
        Dolphin::openNewWindow({m_fileInfo.targetUrl()}, m_mainWindow, Dolphin::OpenNewWindowFlag::Select);
    });
}

void DolphinContextMenu::addItemContextMenu()
{
    Q_ASSERT(!m_fileInfo.isNull());

    const KFileItemListProperties &selectedItemsProps = selectedItemsProperties();
    // This is updated live in DolphinMainWindow::slotSelectionChanged but there can
    // be situations where there are no selected items.
    m_fileItemActions->setItemListProperties(selectedItemsProps);

    if (m_selectedItems.count() == 1) {
        // single files
        if (m_fileInfo.isDir()) {
            addDirectoryItemContextMenu();
        } else if (m_context & TimelineContext || m_context & SearchContext || m_context & RecentlyUsedContext || m_context & FileSnapshotsContext) {
            addOpenWithActions();

            addOpenParentFolderActions();

            addSeparator();
        } else {
            // Insert 'Open With" entries
            addOpenWithActions();
        }
        if (m_fileInfo.isLink()) {
            addAction(m_mainWindow->actionCollection()->action(QStringLiteral("show_target")));
            addSeparator();
        }
    } else {
        // multiple files
        bool selectionHasOnlyDirs = true;
        for (const auto &item : std::as_const(m_selectedItems)) {
            const QUrl &url = DolphinView::openItemAsFolderUrl(item);
            if (url.isEmpty()) {
                selectionHasOnlyDirs = false;
                break;
            }
        }

        if (selectionHasOnlyDirs && ContextMenuSettings::showOpenInNewTab()) {
            // insert 'Open in new tab' entry
            addAction(m_mainWindow->actionCollection()->action(QStringLiteral("open_in_new_tabs")));
        }
        // Insert 'Open With" entries
        addOpenWithActions();
    }

    insertDefaultItemActions(selectedItemsProps);

    addFolderLabelActions();
    addMultipleTagActions();

    addAdditionalActions(selectedItemsProps);

    // insert 'Copy To' and 'Move To' sub menus
    if (ContextMenuSettings::showCopyMoveMenu()) {
        m_copyToMenu.setUrls(m_selectedItems.urlList());
        m_copyToMenu.setReadOnly(!selectedItemsProps.supportsWriting());
        m_copyToMenu.setAutoErrorHandlingEnabled(true);
        m_copyToMenu.addActionsTo(this);
    }

    if (m_mainWindow->isSplitViewEnabledInCurrentTab()) {
        if (ContextMenuSettings::showCopyToOtherSplitView()) {
            addAction(m_mainWindow->actionCollection()->action(QStringLiteral("copy_to_inactive_split_view")));
        }

        if (ContextMenuSettings::showMoveToOtherSplitView()) {
            addAction(m_mainWindow->actionCollection()->action(QStringLiteral("move_to_inactive_split_view")));
        }
    }

    // Removing has a place of its own, away from what is clicked often
    addSeparator();
    insertRemoveActions(selectedItemsProps);

    // insert 'Properties...' entry
    addSeparator();
    QAction *propertiesAction = m_mainWindow->actionCollection()->action(QStringLiteral("properties"));
    addAction(propertiesAction);
}

void DolphinContextMenu::addViewportContextMenu()
{
    const KFileItemListProperties baseUrlProperties(KFileItemList() << baseFileItem());
    m_fileItemActions->setItemListProperties(baseUrlProperties);

    // Set up and insert 'Create New' menu
    KNewFileMenu *newFileMenu = m_mainWindow->newFileMenu();
    newFileMenu->checkUpToDate();
    newFileMenu->setWorkingDirectory(m_baseUrl);
    addMenu(newFileMenu->menu());

    // Show "open with" menu items even if the dir is empty, because there are legitimate
    // use cases for this, such as opening an empty dir in Kate or VSCode or something
    addOpenWithActions();

    QAction *pasteAction = createPasteAction();
    if (pasteAction) {
        addAction(pasteAction);
    }

    // Insert 'Add to Places' entry if it's not already in the places panel
    if (ContextMenuSettings::showAddToPlaces() && !placeExists(m_mainWindow->activeViewContainer()->url())) {
        addAction(m_mainWindow->actionCollection()->action(QStringLiteral("add_to_places")));
    }
    addSeparator();

    if (ContextMenuSettings::showCalculateFolderSizes()) {
        addAction(m_mainWindow->actionCollection()->action(QStringLiteral("calculate_folder_sizes")));
    }

    // Insert 'Sort By' and 'View Mode'
    if (ContextMenuSettings::showSortBy()) {
        addAction(m_mainWindow->actionCollection()->action(QStringLiteral("sort")));
    }
    if (ContextMenuSettings::showViewMode()) {
        addAction(m_mainWindow->actionCollection()->action(QStringLiteral("view_mode")));
    }
    if (ContextMenuSettings::showSortBy() || ContextMenuSettings::showViewMode()) {
        addSeparator();
    }

    addAdditionalActions(baseUrlProperties);

    addSeparator();

    QAction *propertiesAction = m_mainWindow->actionCollection()->action(QStringLiteral("properties"));
    addAction(propertiesAction);
}

// Search results are not a folder: nothing can be created or pasted there.
void DolphinContextMenu::addSearchViewportContextMenu()
{
    // 'Add to Places' keeps the search for later
    if (ContextMenuSettings::showAddToPlaces() && !placeExists(m_mainWindow->activeViewContainer()->url())) {
        addAction(m_mainWindow->actionCollection()->action(QStringLiteral("add_to_places")));
        addSeparator();
    }
    if (ContextMenuSettings::showCalculateFolderSizes()) {
        addAction(m_mainWindow->actionCollection()->action(QStringLiteral("calculate_folder_sizes")));
    }
    if (ContextMenuSettings::showSortBy()) {
        addAction(m_mainWindow->actionCollection()->action(QStringLiteral("sort")));
    }
    if (ContextMenuSettings::showViewMode()) {
        addAction(m_mainWindow->actionCollection()->action(QStringLiteral("view_mode")));
    }
}

void DolphinContextMenu::insertDefaultItemActions(const KFileItemListProperties &properties)
{
    const KActionCollection *collection = m_mainWindow->actionCollection();

    // Insert 'Cut', 'Copy', 'Copy Location' and 'Paste'
    addAction(collection->action(KStandardAction::name(KStandardAction::Cut)));
    addAction(collection->action(KStandardAction::name(KStandardAction::Copy)));
    if (ContextMenuSettings::showCopyLocation()) {
        QAction *copyPathAction = collection->action(QStringLiteral("copy_location"));
        copyPathAction->setEnabled(m_selectedItems.size() == 1);
        addAction(copyPathAction);
    }
    QAction *pasteAction = createPasteAction();
    if (pasteAction) {
        addAction(pasteAction);
    }

    // Insert 'Duplicate Here'
    if (ContextMenuSettings::showDuplicateHere()) {
        addAction(m_mainWindow->actionCollection()->action(QStringLiteral("duplicate")));
    }

    // Insert 'Rename'
    addAction(collection->action(KStandardAction::name(KStandardAction::RenameFile)));

    if (ContextMenuSettings::showCalculateFolderSizes() && std::any_of(m_selectedItems.cbegin(), m_selectedItems.cend(), [](const KFileItem &item) {
            return item.isDir();
        })) {
        addAction(collection->action(QStringLiteral("calculate_folder_sizes")));
    }

    // Insert 'Add to Places' entry if appropriate
    if (ContextMenuSettings::showAddToPlaces() && m_selectedItems.count() == 1 && m_fileInfo.isDir() && !placeExists(m_fileInfo.url())) {
        addAction(m_mainWindow->actionCollection()->action(QStringLiteral("add_to_places")));
    }

    addSeparator();
}

void DolphinContextMenu::insertRemoveActions(const KFileItemListProperties &properties)
{
    // Insert 'Move to Trash' and/or 'Delete'
    const bool showDeleteAction = (KSharedConfig::openConfig()->group(QStringLiteral("KDE")).readEntry("ShowDeleteCommand", false) || !properties.isLocal());
    const bool showMoveToTrashAction = (properties.isLocal() && properties.supportsMoving());

    if (showDeleteAction && showMoveToTrashAction) {
        delete m_removeAction;
        m_removeAction = nullptr;
        addAction(m_mainWindow->actionCollection()->action(KStandardAction::name(KStandardAction::MoveToTrash)));
        addAction(m_mainWindow->actionCollection()->action(KStandardAction::name(KStandardAction::DeleteFile)));
    } else if (showDeleteAction && !showMoveToTrashAction) {
        addAction(m_mainWindow->actionCollection()->action(KStandardAction::name(KStandardAction::DeleteFile)));
    } else {
        if (!m_removeAction) {
            m_removeAction = new DolphinRemoveAction(this, m_mainWindow->actionCollection());
        }
        addAction(m_removeAction);
        m_removeAction->update();
    }
}

bool DolphinContextMenu::placeExists(const QUrl &url) const
{
    const KFilePlacesModel *placesModel = DolphinPlacesModelSingleton::instance().placesModel();

    QModelIndex url_index = placesModel->closestItem(url);
    return url_index.isValid() && placesModel->url(url_index).matches(url, QUrl::StripTrailingSlash);
}

QAction *DolphinContextMenu::createPasteAction()
{
    QAction *action = nullptr;
    KFileItem destItem;
    if (!m_fileInfo.isNull() && m_selectedItems.count() <= 1) {
        destItem = m_fileInfo;
    } else {
        destItem = baseFileItem();
    }

    if (!destItem.isNull() && destItem.isDir()) {
        const QMimeData *mimeData = QApplication::clipboard()->mimeData();
        bool canPaste;
        const QString text = KIO::pasteActionText(mimeData, &canPaste, destItem);
        if (canPaste) {
            if (destItem == m_fileInfo) {
                // if paste destination is a selected folder
                action = new QAction(QIcon::fromTheme(QStringLiteral("edit-paste")), text, this);
                connect(action, &QAction::triggered, m_mainWindow, &DolphinMainWindow::pasteIntoFolder);
            } else {
                action = m_mainWindow->actionCollection()->action(KStandardAction::name(KStandardAction::Paste));
            }
        }
    }

    return action;
}

KFileItemListProperties &DolphinContextMenu::selectedItemsProperties() const
{
    if (!m_selectedItemsProperties) {
        m_selectedItemsProperties = new KFileItemListProperties(m_selectedItems);
    }
    return *m_selectedItemsProperties;
}

KFileItem DolphinContextMenu::baseFileItem()
{
    if (!m_baseFileItem) {
        const DolphinView *view = m_mainWindow->activeViewContainer()->view();
        KFileItem baseItem = view->rootItem();
        if (baseItem.isNull() || baseItem.url() != m_baseUrl) {
            m_baseFileItem = new KFileItem(m_baseUrl);
        } else {
            m_baseFileItem = new KFileItem(baseItem);
        }
    }
    return *m_baseFileItem;
}

void DolphinContextMenu::addOpenWithActions()
{
    // insert 'Open With...' action or sub menu
    m_fileItemActions->insertOpenWithActionsTo(nullptr, this, QStringList{qApp->desktopFileName()});

    // For a single file, hint in "Open with" menu that middle-clicking would open it in the secondary app,
    // and shift + middle-clicking would open it in the third associated app.
    // (Unless those actions would open it as a folder in a new tab (e.g. archives).)
    const QUrl &url = DolphinView::openItemAsFolderUrl(m_fileInfo, GeneralSettings::browseThroughArchives());
    if (m_selectedItems.count() == 1 && url.isEmpty()) {
        if (QAction *openWithSubMenu = findChild<QAction *>(QStringLiteral("openWith_submenu"))) {
            Q_ASSERT(openWithSubMenu->menu());
            Q_ASSERT(!openWithSubMenu->menu()->isEmpty());

            auto *secondaryApp = openWithSubMenu->menu()->actions().first();
            // Add it like a keyboard shortcut, Qt uses \t as a separator.
            if (!secondaryApp->text().contains(QLatin1Char('\t'))) {
                secondaryApp->setText(secondaryApp->text() + QLatin1Char('\t')
                                      + i18nc("@action:inmenu Shortcut, middle click to trigger menu item, keep short", "Middle Click"));
            }

            // To add a hint for the third app, check if it is defined.
            // Note: Apart from apps, the submenu contains an empty action (separator) and "Other application" action (in this order).
            // Thus, add the hint only when there are four actions - two apps + two of the above.
            if (openWithSubMenu->menu()->actions().size() >= 4) {
                auto *thirdApp = *(openWithSubMenu->menu()->actions().begin() + 1);
                Q_ASSERT(!thirdApp->isSeparator());
                if (!thirdApp->text().contains(QLatin1Char('\t'))) {
                    thirdApp->setText(thirdApp->text() + QLatin1Char('\t')
                                      + i18nc("@action:inmenu Shortcut, shift + middle click to trigger menu item, keep short", "Shift+Middle Click"));
                }
            }
        }
    }
}

/** The icon of the Folder Status menu: a rosette, which no icon theme has in color. */
static QIcon rosetteIcon()
{
    QIcon icon;
    for (const int size : {16, 22, 32, 44, 64}) {
        QPixmap pixmap(size, size);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.scale(size / 22.0, size / 22.0);
        painter.setBrush(QColor(0xda, 0x44, 0x53)); // the two ribbons
        painter.drawPolygon(QPolygonF({{7, 12}, {4, 20}, {7.5, 18.8}, {9.5, 21}, {11.5, 13}}));
        painter.drawPolygon(QPolygonF({{15, 12}, {18, 20}, {14.5, 18.8}, {12.5, 21}, {10.5, 13}}));
        painter.setBrush(QColor(0x3d, 0xae, 0xe9));
        painter.drawEllipse(QPointF(11, 9), 7.5, 7.5);
        painter.setBrush(Qt::white);
        painter.drawEllipse(QPointF(11, 9), 3.6, 3.6);
        painter.end();
        icon.addPixmap(pixmap);
    }
    return icon;
}

/**
 * Small folder icons are drawn as outlines, which shows little of the color and next to nothing
 * for black on a dark theme. Show the solid, large one instead.
 */
static QIcon menuIcon(const QString &id)
{
    const QIcon icon = FolderLabels::icon(FolderLabels::decorationIcon(id));
    if (!FolderLabels::colors().contains(id)) {
        return icon;
    }
    const QPixmap large = icon.pixmap(QSize(64, 64), 1.0);
    QIcon solid;
    for (const int size : {16, 22, 32, 44, 64}) {
        solid.addPixmap(large.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    return solid;
}

void DolphinContextMenu::addFolderLabelActions()
{
    QList<QUrl> folders;
    for (const KFileItem &item : std::as_const(m_selectedItems)) {
        if (!item.isDir() || item.url().scheme() == QLatin1String("trash")) {
            return;
        }
        folders << item.url();
    }
    if (folders.isEmpty()) {
        return;
    }

    FolderLabels *labels = FolderLabels::instance();
    // What all the selected folders have in common gets a check mark.
    const auto common = [this](const auto &get) {
        const QString first = get(m_selectedItems.first());
        for (const KFileItem &item : std::as_const(m_selectedItems)) {
            if (get(item) != first) {
                return QString();
            }
        }
        return first;
    };
    const auto fill = [&](const QString &title, const QIcon &icon, const QStringList &ids, const QString &current, const QString &removeText, auto set) {
        QMenu *menu = addMenu(icon, title);
        // Radio buttons: one choice at a time, and clicking the current one doesn't look like undoing it.
        auto group = new QActionGroup(menu);
        for (const QString &id : ids) {
            QAction *action = menu->addAction(menuIcon(id), FolderLabels::displayName(id).replace(QLatin1Char('&'), QLatin1String("&&")));
            action->setCheckable(true);
            group->addAction(action);
            action->setChecked(id == current);
            connect(action, &QAction::triggered, labels, [labels, folders, id, set] {
                (labels->*set)(folders, id);
            });
        }
        menu->addSeparator();
        QAction *remove = menu->addAction(QIcon::fromTheme(QStringLiteral("edit-clear")), removeText);
        connect(remove, &QAction::triggered, labels, [labels, folders, set] {
            (labels->*set)(folders, QString());
        });
    };

    fill(i18nc("@title:menu", "Folder Color"),
         QIcon::fromTheme(QStringLiteral("folder")),
         FolderLabels::colors(),
         common([labels](const KFileItem &item) {
             return labels->color(item);
         }),
         i18nc("@action:inmenu", "Default Color"),
         &FolderLabels::setColor);
    fill(i18nc("@title:menu", "Folder Status"),
         rosetteIcon(),
         FolderLabels::statuses(),
         common([labels](const KFileItem &item) {
             return labels->status(item.url());
         }),
         i18nc("@action:inmenu", "Remove Status"),
         &FolderLabels::setStatus);
}

void DolphinContextMenu::addMultipleTagActions() {
  if (m_selectedItems.count() < 2) {
    return;
  }
  QStringList paths;
  QList<QUrl> urls;
  for (const KFileItem &item : std::as_const(m_selectedItems)) {
    const QString path = item.localPath();
    if (path.isEmpty() || item.url().scheme() == QLatin1String("trash") ||
        !QFileInfo(path).isWritable() ||
        !KFileMetaData::UserMetaData(path).isSupported()) {
      return;
    }
    paths << path;
    urls << item.url();
  }

  // Adds or removes one tag, leaving each item's other tags alone.
  const auto apply = [paths, urls](const QString &tag, bool add) {
    for (const QString &path : paths) {
      KFileMetaData::UserMetaData data(path);
      QStringList tags = data.tags();
      if (add && !tags.contains(tag)) {
        tags << tag;
      } else if (!add) {
        tags.removeAll(tag);
      }
      data.setTags(tags);
    }
    org::kde::KDirNotify::emitFilesChanged(urls);
  };

  QMenu *menu = addMenu(QIcon::fromTheme(QStringLiteral("tag")),
                        i18nc("@title:menu", "Assign Tags"));
  QAction *separator = menu->addSeparator();
  QAction *newTag = menu->addAction(QIcon::fromTheme(QStringLiteral("tag-new")),
                                    i18nc("@action:inmenu", "New Tag…"));
  connect(newTag, &QAction::triggered, m_mainWindow,
          [window = m_mainWindow, apply] {
            const QString tag =
                QInputDialog::getText(window, i18nc("@title:window", "New Tag"),
                                      i18nc("@label:textbox", "Tag:"))
                    .trimmed();
            if (!tag.isEmpty()) {
              apply(tag, true);
            }
          });

  // How many of the selected items have each tag.
  auto counts = std::make_shared<QMap<QString, int>>();
  for (const QString &path : std::as_const(paths)) {
    const QStringList tags = KFileMetaData::UserMetaData(path).tags();
    for (const QString &tag : tags) {
      ++(*counts)[tag];
    }
  }
  const int total = paths.size();
  // Lists the tags on the items, and every other known one as it arrives.
  const auto add = [menu, separator, apply, counts, total](const QString &tag) {
    const auto actions = menu->actions();
    QAction *before = separator;
    for (QAction *action : actions) {
      if (action == separator) {
        break;
      }
      if (action->data().toString() == tag) {
        return;
      }
      if (action->data().toString().compare(tag, Qt::CaseInsensitive) > 0) {
        before = action;
        break;
      }
    }
    const int have = counts->value(tag);
    QString text = tag;
    text.replace(QLatin1Char('&'), QLatin1String("&&"));
    if (have > 0 && have < total) {
      text = i18nc(
          "@action:inmenu a tag and how many of the selected items have it",
          "%1 (%2 of %3)", text, have, total);
    }
    auto action = new QAction(text, menu);
    action->setData(tag);
    action->setCheckable(true);
    action->setChecked(have == total);
    QObject::connect(action, &QAction::triggered, menu, [apply, tag, action](bool checked) {
        apply(tag, checked);
        // All or none of the items have it now, so a count no longer holds
        action->setText(QString(tag).replace(QLatin1Char('&'), QLatin1String("&&")));
    });
    menu->insertAction(before, action);
  };
  for (auto it = counts->cbegin(); it != counts->cend(); ++it) {
    add(it.key());
  }

  auto lister = new KCoreDirLister(menu);
  connect(lister, &KCoreDirLister::itemsAdded, menu,
          [add](const QUrl &, const KFileItemList &items) {
            for (const KFileItem &item : items) {
              add(item.name());
            }
          });
  lister->openUrl(QUrl(QStringLiteral("tags:/")));
}

void DolphinContextMenu::addAdditionalActions(const KFileItemListProperties &props)
{
  QAction *const separator = addSeparator();

  QList<QAction *> additionalActions;
  if (props.isLocal() && props.isDirectory() &&
      ContextMenuSettings::showOpenTerminal()) {
    additionalActions << m_mainWindow->actionCollection()->action(
        QStringLiteral("open_terminal_here"));
    }
    m_fileItemActions->addActionsTo(this, KFileItemActions::MenuActionSource::All, additionalActions);

    // "Assign Tags" for a single item comes from a plugin, among the entries
    // just added. It goes where the one for several items is.
    if (m_selectedItems.count() == 1) {
      const auto added = actions().mid(actions().indexOf(separator) + 1);
      for (QAction *action : added) {
        if (action->menu() && action->icon().name() == QLatin1String("tag")) {
          removeAction(action);
          insertAction(separator, action);
        }
      }
    }

    // Among the other actions of its kind
    if (m_mainWindow->customActions()) {
        m_mainWindow->customActions()->addToMenu(this, m_fileInfo.isNull() ? KFileItemList() : m_selectedItems);
    }

    const DolphinView *view = m_mainWindow->activeViewContainer()->view();
    const QList<QAction *> versionControlActions = view->versionControlActions(m_selectedItems);
    if (!versionControlActions.isEmpty()) {
        addSeparator();
        addActions(versionControlActions);
        addSeparator();
    }
}

#include "moc_dolphincontextmenu.cpp"
