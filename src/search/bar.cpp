/*
    SPDX-FileCopyrightText: 2010 Peter Penz <peter.penz19@gmail.com>
    SPDX-FileCopyrightText: 2025 Felix Ernst <felixernst@kde.org>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "bar.h"
#include "global.h"
#include "instant/instantsearch.h"

#include "barsecondrowflowlayout.h"
#include "chip.h"
#include "dolphin_searchsettings.h"
#include "dolphinplacesmodelsingleton.h"
#include "popup.h"
#include "searchhistory.h"
#include "widgetmenu.h"

#include "config-dolphin.h"
#include <KLocalizedString>

#include <QAbstractItemView>
#include <QApplication>
#include <QCompleter>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QScrollArea>
#include <QStringListModel>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QToolButton>

using namespace Search;

namespace
{
/**
 * @see Bar::IsSearchConfigured().
 */
bool isSearchConfigured(const std::shared_ptr<const DolphinQuery> &searchConfiguration)
{
    // A type or date alone is enough for a search in the file lists, for example to list all
    // videos in a folder
    return !searchConfiguration->searchTerm().isEmpty()
        || (searchConfiguration->hasFilters() && searchConfiguration->searchThrough() == SearchThrough::FileNames
            && (searchConfiguration->fileType() != KFileMetaData::Type::Empty || searchConfiguration->modifiedSinceDate().isValid()))
        || (searchConfiguration->searchTool() != SearchTool::Filenamesearch
            && (searchConfiguration->fileType() != KFileMetaData::Type::Empty || searchConfiguration->modifiedSinceDate().isValid()
                || searchConfiguration->minimumRating() > 0 || !searchConfiguration->requiredTags().isEmpty()));
};
}

namespace
{
/** A past search, with a cross for forgetting it. */
class HistoryDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    static QRect crossRect(const QRect &row)
    {
        return QRect(row.right() - row.height(), row.top(), row.height(), row.height());
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyledItemDelegate::paint(painter, option, index);
        const int size = option.fontMetrics.height() * 3 / 4;
        QRect icon(0, 0, size, size);
        icon.moveCenter(crossRect(option.rect).center());
        QIcon::fromTheme(QStringLiteral("window-close-symbolic"), QIcon::fromTheme(QStringLiteral("dialog-close"))).paint(painter, icon);
    }

protected:
    void initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const override
    {
        QStyledItemDelegate::initStyleOption(option, index);
        option->textElideMode = Qt::ElideMiddle;
    }
};

/** Where the file type filter of this pane is kept in SearchSettings::rememberedTypes(). */
/** Where the choice of this bar is kept: \a memory 2 means each pane has its own. */
int rememberedSlot(const QWidget *bar, int memory)
{
    if (memory != 2 || !bar->parentWidget()) {
        return 0;
    }
    return std::clamp(bar->parentWidget()->property("orcaPane").toInt(), 0, 3);
}

void rememberLocation(const QWidget *bar, const QString &location)
{
    const int memory = SearchSettings::rememberLocation();
    if (memory == 0) {
        return;
    }
    QStringList locations = SearchSettings::rememberedLocations();
    const int slot = rememberedSlot(bar, memory);
    while (locations.size() <= slot) {
        locations.append(QString());
    }
    locations[slot] = location;
    SearchSettings::setRememberedLocations(locations);
    SearchSettings::self()->save();
}
}

Bar::Bar(const std::shared_ptr<const DolphinQuery> &dolphinQuery, QWidget *parent)
    : AnimatedHeightWidget(parent)
    , UpdatableStateInterface{dolphinQuery}
{
    QWidget *contentsContainer = prepareContentsContainer();

    // Create search box
    m_searchTermEditor = new QLineEdit(contentsContainer);
    m_searchTermEditor->setClearButtonEnabled(true);
    connect(m_searchTermEditor, &QLineEdit::returnPressed, this, &Bar::slotReturnPressed);
    connect(m_searchTermEditor, &QLineEdit::textEdited, this, &Bar::slotSearchTermEdited);
    setFocusProxy(m_searchTermEditor);

    // The list of past searches under the search box
    m_historyModel = new QStringListModel(this);
    m_history = new QCompleter(m_historyModel, this);
    m_history->setWidget(m_searchTermEditor);
    m_history->setCaseSensitivity(Qt::CaseInsensitive);
    m_history->setFilterMode(Qt::MatchContains);
    m_history->setMaxVisibleItems(10);
    m_history->popup()->setItemDelegate(new HistoryDelegate(m_history->popup()));
    // Filters installed last are asked first, so these come before the completer's own
    m_history->popup()->installEventFilter(this);
    m_history->popup()->viewport()->installEventFilter(this);
    connect(m_history, qOverload<const QString &>(&QCompleter::activated), this, &Bar::searchFor);

    // Ctrl+Space and the arrow in the box ask for past searches
    m_searchTermEditor->installEventFilter(this);
    m_historyAction = new QAction(this);
    m_historyAction->setIcon(QIcon::fromTheme(QStringLiteral("go-down-symbolic"), QIcon::fromTheme(QStringLiteral("arrow-down"))));
    m_historyAction->setText(i18nc("action:button", "Past searches (Ctrl+Space)"));
    connect(m_historyAction, &QAction::triggered, this, [this] {
        m_searchTermEditor->setFocus();
        askForHistory();
    });

    // Add "Save search" button inside search box
    m_saveSearchAction = new QAction(this);
    m_saveSearchAction->setIcon(QIcon::fromTheme(QStringLiteral("document-save-symbolic")));
    m_saveSearchAction->setText(i18nc("action:button", "Save this search to quickly access it again in the future"));
    m_searchTermEditor->addAction(m_historyAction, QLineEdit::TrailingPosition);
    // Switched on or off in the settings: the arrow follows at once
    connect(SearchSettings::self(), &SearchSettings::configChanged, this, &Bar::updateHistoryButton);
    m_searchTermEditor->addAction(m_saveSearchAction, QLineEdit::TrailingPosition);
    connect(m_saveSearchAction, &QAction::triggered, this, &Bar::slotSaveSearch);

    // Filter button
    auto filterButton = new QToolButton(contentsContainer);
    filterButton->setIcon(QIcon::fromTheme(QStringLiteral("view-filter")));
    filterButton->setText(i18nc("@action:button for changing search options", "Filter"));
    filterButton->setAutoRaise(true);
    filterButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    filterButton->setPopupMode(QToolButton::InstantPopup);
    filterButton->setAttribute(Qt::WA_CustomWhatsThis);
    m_popup = new Popup{m_searchConfiguration, this};
    connect(m_popup, &QMenu::aboutToShow, this, [this]() {
        m_popup->updateStateToMatch(m_searchConfiguration);
    });
    connect(m_popup, &Popup::configurationChanged, this, &Bar::slotConfigurationChanged);
    connect(m_popup, &Popup::showMessage, this, &Bar::showMessage);
    connect(m_popup, &Popup::showInstallationProgress, this, &Bar::showInstallationProgress);
    filterButton->setMenu(m_popup);

    // Create close button
    QToolButton *closeButton = new QToolButton(contentsContainer);
    closeButton->setAutoRaise(true);
    closeButton->setIcon(QIcon::fromTheme(QStringLiteral("dialog-close")));
    closeButton->setToolTip(i18nc("@info:tooltip", "Quit searching"));
    connect(closeButton, &QToolButton::clicked, this, [this]() {
        setVisible(false, WithAnimation);
    });

    // Apply layout for the search input row
    QHBoxLayout *firstRowLayout = new QHBoxLayout{};
    firstRowLayout->setContentsMargins(0, 0, 0, 0);
    firstRowLayout->addWidget(m_searchTermEditor);
    firstRowLayout->addWidget(filterButton);
    firstRowLayout->addWidget(closeButton);

    // Create "From Here" and "Your files" buttons
    m_fromHereButton = new QToolButton(contentsContainer);
    m_fromHereButton->setText(i18nc("action:button search from here", "Here"));
    m_fromHereButton->setAutoRaise(true);
    m_fromHereButton->setCheckable(true);
    connect(m_fromHereButton, &QToolButton::clicked, this, [this]() {
        if (m_searchConfiguration->searchLocations() == SearchLocations::FromHere) {
            return; // Already selected.
        }
        rememberLocation(this, QStringLiteral("FromHere"));
        DolphinQuery searchConfigurationCopy = *m_searchConfiguration;
        searchConfigurationCopy.setSearchLocations(SearchLocations::FromHere);
        slotConfigurationChanged(searchConfigurationCopy);
    });

    m_indexedButton = new QToolButton(contentsContainer);
    m_indexedButton->setText(i18nc("action:button search all indexed folders", "Indexed Folders"));
    m_indexedButton->setAutoRaise(true);
    m_indexedButton->setCheckable(true);
    connect(m_indexedButton, &QToolButton::clicked, this, [this]() {
        if (m_searchConfiguration->searchLocations() == SearchLocations::IndexedFolders) {
            m_indexedButton->setChecked(true); // Already selected.
            return;
        }
        rememberLocation(this, QStringLiteral("Indexed"));
        DolphinQuery searchConfigurationCopy = *m_searchConfiguration;
        searchConfigurationCopy.setSearchLocations(SearchLocations::IndexedFolders);
        slotConfigurationChanged(searchConfigurationCopy);
    });

    m_everywhereButton = new QToolButton(contentsContainer);
    m_everywhereButton->setText(i18nc("action:button search everywhere", "Everywhere"));
    m_everywhereButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_everywhereButton->setAutoRaise(true);
    m_everywhereButton->setCheckable(true);
    connect(m_everywhereButton, &QToolButton::clicked, this, [this]() {
        if (m_searchConfiguration->searchLocations() == SearchLocations::Everywhere) {
            return; // Already selected.
        }
        rememberLocation(this, QStringLiteral("Disk"));
        DolphinQuery searchConfigurationCopy = *m_searchConfiguration;
        searchConfigurationCopy.setSearchLocations(SearchLocations::Everywhere);
        slotConfigurationChanged(searchConfigurationCopy);
    });

    // Apply layout for the location buttons and chips row
    m_secondRowLayout = new BarSecondRowFlowLayout{nullptr};
    m_secondRowLayout->setSpacing(Dolphin::LAYOUT_SPACING_SMALL);
    connect(m_secondRowLayout, &BarSecondRowFlowLayout::heightHintChanged, this, [this]() {
        if (isEnabled()) {
            AnimatedHeightWidget::setVisible(true, WithAnimation);
        }
        // If this Search::Bar is not enabled we can safely assume that this widget is currently in an animation to hide itself and we do nothing.
    });
    m_secondRowLayout->addWidget(m_fromHereButton);
    m_secondRowLayout->addWidget(m_indexedButton);
    m_secondRowLayout->addWidget(m_everywhereButton);

    m_topLayout = new QVBoxLayout(contentsContainer);
    m_topLayout->setContentsMargins(Dolphin::LAYOUT_SPACING_SMALL, Dolphin::LAYOUT_SPACING_SMALL, Dolphin::LAYOUT_SPACING_SMALL, Dolphin::LAYOUT_SPACING_SMALL);
    m_topLayout->setSpacing(Dolphin::LAYOUT_SPACING_SMALL);
    m_topLayout->addLayout(firstRowLayout);
    m_topLayout->addLayout(m_secondRowLayout);

    setWhatsThis(xi18nc(
        "@info:whatsthis search bar",
        "<para>This helps you find files and folders.<list><item>Enter a <emphasis>search term</emphasis> in the input field.</item><item>Decide where to "
        "search by pressing the location buttons below the search field. “Here” refers to the location that was open prior to starting a search, so navigating "
        "to a different location first can narrow down the search.</item><item>Press the “%1” button to further refine the manner of searching or the "
        "results.</item><item>Press the “Save” icon to add the current search configuration to the <emphasis>Places panel</emphasis>.</item></list></para>",
        filterButton->text()));

    // The searching should be started automatically after the user did not change
    // the text for a while
    m_startSearchTimer = new QTimer(this);
    m_startSearchTimer->setSingleShot(true);
    m_startSearchTimer->setInterval(500);
    connect(m_startSearchTimer, &QTimer::timeout, this, &Bar::commitCurrentConfiguration);

    updateStateToMatch(dolphinQuery);
}

QString Bar::text() const
{
    return m_searchTermEditor->text();
}

void Bar::setSearchPath(const QUrl &url)
{
    if (url == m_searchConfiguration->searchPath()) {
        return;
    }

    DolphinQuery searchConfigurationCopy = *m_searchConfiguration;
    searchConfigurationCopy.setSearchPath(url);
    updateStateToMatch(std::make_shared<const DolphinQuery>(std::move(searchConfigurationCopy)));
}

void Bar::selectAll()
{
    m_searchTermEditor->setFocus();
    m_searchTermEditor->selectAll();
}

void Bar::restoreKeptTerm()
{
    if (m_keptTerm.isEmpty() || !m_searchTermEditor->text().isEmpty()) {
        return;
    }
    DolphinQuery searchConfigurationCopy = *m_searchConfiguration;
    searchConfigurationCopy.setSearchTerm(m_keptTerm);
    updateStateToMatch(std::make_shared<const DolphinQuery>(searchConfigurationCopy));
    // Reading through files takes long, so that waits for Enter
    if (searchConfigurationCopy.searchThrough() != SearchThrough::FileContents) {
        commitCurrentConfiguration();
    }
}

void Bar::setVisible(bool visible, Animated animated, HideBehavior hideBehavior)
{
    if (!visible) {
        if (isVisible() && isEnabled()) { // not while it is already closing
            m_keptTerm = m_searchTermEditor->text();
        }
        m_history->popup()->hide();
        m_startSearchTimer->stop();
        // A tab locked on search results stays on them
        if (hideBehavior == HideBehavior::RestoreUrl && !(parentWidget() && parentWidget()->property("orcaKeepsSearch").toBool())) {
            if (parentWidget()) {
                parentWidget()->setProperty("orcaSearchLeftTo", m_searchConfiguration->searchPath());
            }
            Q_EMIT urlChangeRequested(m_searchConfiguration->searchPath());
        }
        if (isAncestorOf(QApplication::focusWidget())) {
            Q_EMIT focusViewRequest();
        }
    }
    if (visible) {
        SearchSettings::self()->load();
        updateHistoryButton();
        Instant::prepare(m_searchConfiguration->searchPath()); // Scanning starts before anything is typed
    }
    AnimatedHeightWidget::setVisible(visible, animated);
    Q_EMIT visibilityChanged(visible);
}

void Bar::updateState(const std::shared_ptr<const DolphinQuery> &dolphinQuery)
{
    // Left alone while it already says the same: every search started while typing comes through
    // here, and writing the text again drops the selection, what Ctrl+Z could take back and a
    // character still being composed.
    if (m_searchTermEditor->text() != dolphinQuery->searchTerm()) {
        const int cursorPosition = m_searchTermEditor->cursorPosition();
        m_searchTermEditor->setText(dolphinQuery->searchTerm());
        m_searchTermEditor->setCursorPosition(qMin(cursorPosition, dolphinQuery->searchTerm().length()));
    }
    // When the Popup is closed users might not know whether they are searching in file names or contents. This can be problematic when users do not find a
    // file and then assume it doesn't exist. We consider searching for names matching the search term the default and only show a generic "Search…" text as
    // the placeholder then. But when names are not searched we change the placeholder message to make this clear.
    m_searchTermEditor->setPlaceholderText(dolphinQuery->searchTool() == SearchTool::Filenamesearch
                                                   && dolphinQuery->searchThrough() == SearchThrough::FileContents
                                               ? i18nc("@info:placeholder", "Search in file contents…")
                                               : i18n("Search…"));
    m_saveSearchAction->setEnabled(::isSearchConfigured(dolphinQuery));
    const bool baloo = dolphinQuery->searchTool() != SearchTool::Filenamesearch; // only for tags and ratings
    const bool indexed = dolphinQuery->searchLocations() == SearchLocations::IndexedFolders;
    m_fromHereButton->setChecked(dolphinQuery->searchLocations() == SearchLocations::FromHere);
    m_indexedButton->setChecked(indexed && !baloo);
    m_everywhereButton->setChecked(dolphinQuery->searchLocations() == SearchLocations::Everywhere || (indexed && baloo));
    m_indexedButton->setEnabled(!baloo && Instant::covers(QUrl()));

    if (m_popup && m_popup->isVisible()) {
        // The user actually sees the popup, so update it now! Normally the popup is only updated when Popup::aboutToShow() is emitted.
        m_popup->updateStateToMatch(dolphinQuery);
    }

    /// Update tooltip
    const QUrl cleanedUrl = dolphinQuery->searchPath().adjusted(QUrl::RemoveUserInfo | QUrl::StripTrailingSlash);
    m_fromHereButton->setToolTip(
        xi18nc("@info:tooltip", "Limit the search to <filename>%1</filename> and its subfolders.", cleanedUrl.toString(QUrl::PreferLocalFile)));
    m_indexedButton->setToolTip(m_indexedButton->isEnabled() ? i18nc("@info:tooltip", "Search all indexed folders at once, using their file lists.")
                                                             : i18nc("@info:tooltip", "No folders are indexed. Folders can be added in the settings."));
    m_everywhereButton->setToolTip(
        !baloo
            // i18n: The "Everywhere" button makes Orca search all files in "/" recursively.
            ? i18nc("@info:tooltip", "Search all directories from the root up, including mounted drives and network shares. This reads the disk and is slow.")
            // i18n: Tooltip for "Everywhere" button as opposed to searching for files in specific folders.
            : xi18nc(
                  "@info:tooltip",
                  "Search all indexed locations.<nl/><nl/>Configure which locations are indexed in <interface>System Settings|Workspace|Search</interface>."));

    auto updateChip = [this, &dolphinQuery]<typename Selector>(bool shouldExist, Chip<Selector> *chip) -> Chip<Selector> * {
        if (shouldExist) {
            if (!chip) {
                chip = new Chip<Selector>{dolphinQuery, nullptr};
                chip->hide();
                chip->setMaximumHeight(m_fromHereButton->height());
                connect(chip, &ChipBase::configurationChanged, this, &Bar::slotConfigurationChanged);
                m_secondRowLayout->addWidget(chip); // Transfers ownership
                chip->show(); // Only showing the chip after it was added to the correct layout avoids a bug which shows the chip at the top of the bar.
            } else {
                chip->updateStateToMatch(dolphinQuery);
            }
            return chip;
        }
        if (chip) {
            chip->deleteLater();
        }
        return nullptr;
    };

    m_fileTypeSelectorChip =
        updateChip.template operator()<FileTypeSelector>(dolphinQuery->searchTool() != SearchTool::Filenamesearch || dolphinQuery->hasFilters(),
                                                         m_fileTypeSelectorChip);
    if (m_fileTypeSelectorChip) {
        // The file type is chosen here and nowhere else, so the box stays without one
        m_fileTypeSelectorChip->setRemovable(dolphinQuery->fileType() != KFileMetaData::Type::Empty);
    }
    m_modifiedSinceDateSelectorChip =
        updateChip.template operator()<DateSelector>(
            dolphinQuery->searchTool() != SearchTool::Filenamesearch ||
                dolphinQuery->hasFilters(),
            m_modifiedSinceDateSelectorChip);
    if (m_modifiedSinceDateSelectorChip) {
      // Like the file type, the date is chosen here and nowhere else
      m_modifiedSinceDateSelectorChip->setRemovable(
          dolphinQuery->modifiedSinceDate().isValid());
    }
    m_minimumRatingSelectorChip =
        updateChip.template operator()<MinimumRatingSelector>(dolphinQuery->searchTool() != SearchTool::Filenamesearch && dolphinQuery->minimumRating() > 0,
                                                              m_minimumRatingSelectorChip);
    m_requiredTagsSelectorChip =
        updateChip.template operator()<TagsSelector>(dolphinQuery->searchTool() != SearchTool::Filenamesearch && dolphinQuery->requiredTags().count(),
                                                     m_requiredTagsSelectorChip);
}

void Bar::keyPressEvent(QKeyEvent *event)
{
    QWidget::keyPressEvent(event);
    if (event->key() == Qt::Key_Escape) {
        setVisible(false, WithAnimation);
    }
}

void Bar::keyReleaseEvent(QKeyEvent *event)
{
    QWidget::keyReleaseEvent(event);
    if (event->key() == Qt::Key_Down) {
        Q_EMIT focusViewRequest();
    }
}

void Bar::slotConfigurationChanged(const DolphinQuery &searchConfiguration)
{
    if (searchConfiguration.fileType() != m_searchConfiguration->fileType()) {
        m_typeWasRemembered = false; // chosen by hand now
        if (SearchSettings::rememberTypeFilter() != 0) {
            QStringList types = SearchSettings::rememberedTypes();
            const int slot = rememberedSlot(this, SearchSettings::rememberTypeFilter());
            while (types.size() <= slot) {
                types.append(QString());
            }
            types[slot] = fileTypeName(searchConfiguration.fileType());
            SearchSettings::setRememberedTypes(types);
            SearchSettings::self()->save();
        }
    }
    Q_ASSERT_X(*m_searchConfiguration != searchConfiguration, "Bar::updateState()", "Redundantly updating to a state that is identical to the previous state.");
    updateStateToMatch(std::make_shared<const DolphinQuery>(searchConfiguration));

    commitCurrentConfiguration();
}

void Bar::applyRememberedLocation()
{
    SearchSettings::self()->load();
    const int memory = SearchSettings::rememberLocation();
    if (memory == 0) {
        return;
    }
    const QString name = SearchSettings::rememberedLocations().value(rememberedSlot(this, memory));
    SearchLocations location = SearchLocations::FromHere;
    if (name == QLatin1String("Indexed") && Instant::covers(QUrl())) {
        location = SearchLocations::IndexedFolders;
    } else if (name == QLatin1String("Disk")) {
        location = SearchLocations::Everywhere;
    }
    if (location == m_searchConfiguration->searchLocations()) {
        return;
    }
    DolphinQuery searchConfigurationCopy = *m_searchConfiguration;
    searchConfigurationCopy.setSearchLocations(location);
    updateStateToMatch(std::make_shared<const DolphinQuery>(std::move(searchConfigurationCopy)));
}

bool Bar::listsEverything() const
{
    return m_searchConfiguration->searchTool() == SearchTool::Filenamesearch && m_searchConfiguration->searchThrough() == SearchThrough::FileNames
        && m_searchConfiguration->searchLocations() == SearchLocations::IndexedFolders && Instant::covers(QUrl());
}

void Bar::open()
{
    restoreKeptTerm();
    if (listsEverything() && m_searchTermEditor->text().isEmpty()) {
        commitCurrentConfiguration();
    }
}

void Bar::applyRememberedType()
{
    m_typeWasRemembered = false;
    SearchSettings::self()->load();
    if (SearchSettings::rememberTypeFilter() == 0) {
        return;
    }
    const auto type = fileTypeFromName(SearchSettings::rememberedTypes().value(rememberedSlot(this, SearchSettings::rememberTypeFilter())));
    if (type == KFileMetaData::Type::Empty) {
        return;
    }
    DolphinQuery searchConfigurationCopy = *m_searchConfiguration;
    searchConfigurationCopy.setFileType(type);
    m_typeWasRemembered = true;
    updateStateToMatch(std::make_shared<const DolphinQuery>(std::move(searchConfigurationCopy)));
}

void Bar::rememberSearch()
{
    History::add(m_searchTermEditor->text());
    updateHistoryButton();
}

void Bar::updateHistoryButton()
{
    // Never a button which would do nothing: gone with the history off or empty
    m_historyAction->setVisible(SearchSettings::historyEnabled() && !History::entries().isEmpty());
}

void Bar::askForHistory()
{
    SearchSettings::self()->load();
    updateHistoryButton();
    showHistory(m_searchTermEditor->text());
    if (!m_history->popup()->isVisible()) {
        showHistory(QString()); // nothing matches what is typed: all of them
    }
}

void Bar::showHistory(const QString &text)
{
    SearchSettings::self()->load(); // may have been changed in another window, which is another program
    updateHistoryButton();
    if (!SearchSettings::historyEnabled()) {
        m_history->popup()->hide();
        return;
    }
    QStringList entries = History::entries();
    entries.removeAll(text); // what is typed already is no suggestion
    m_historyModel->setStringList(entries);
    m_history->setCompletionPrefix(text);
    if (m_history->completionCount() == 0) {
        m_history->popup()->hide();
        return;
    }
    m_history->complete();
    m_history->popup()->setCurrentIndex(QModelIndex()); // Enter keeps searching for what was typed
}

void Bar::completeFromHistory()
{
    SearchSettings::self()->load();
    const QString text = m_searchTermEditor->text();
    if (SearchSettings::historyEnabled() && !text.isEmpty()) {
        QStringList matches = History::entries().filter(text, Qt::CaseInsensitive);
        matches.removeAll(text);
        if (matches.size() == 1) {
            m_history->popup()->hide();
            m_searchTermEditor->setText(matches.first());
            slotSearchTermEdited(matches.first());
            m_history->popup()->hide();
            return;
        }
    }
    showHistory(text);
}

void Bar::searchFor(const QString &term)
{
    m_history->popup()->hide();
    m_searchTermEditor->setText(term);
    slotSearchTermEdited(term);
    m_history->popup()->hide();
    slotReturnPressed();
}

bool Bar::eventFilter(QObject *watched, QEvent *event)
{
    QAbstractItemView *popup = m_history ? m_history->popup() : nullptr;
    // Like the address bar of a web browser: a click into the box selects everything, the next one
    // puts the cursor, and dragging selects what is dragged over
    if (watched == m_searchTermEditor) {
        if (event->type() == QEvent::FocusIn) {
            m_clickedIntoBox = static_cast<QFocusEvent *>(event)->reason() == Qt::MouseFocusReason;
            SearchSettings::self()->load(); // may have been changed in another window
            updateHistoryButton();
        } else if (event->type() == QEvent::MouseButtonRelease && std::exchange(m_clickedIntoBox, false)
                   && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton && !m_searchTermEditor->hasSelectedText()) {
            // After the box has placed its cursor
            QTimer::singleShot(0, m_searchTermEditor, &QLineEdit::selectAll);
        }
    }
    if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) {
        auto key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Space && key->modifiers() == Qt::ControlModifier && (watched == m_searchTermEditor || watched == popup)) {
            if (event->type() == QEvent::KeyPress) {
                completeFromHistory();
            }
            event->accept();
            return true;
        }
    }
    // Down in the box opens the past searches, as in a browser. With none to show it goes to the
    // files, as before.
    if (watched == m_searchTermEditor && (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease)) {
        auto key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Down && !(key->modifiers() & ~Qt::KeypadModifier)) {
            if (event->type() == QEvent::KeyPress) {
                askForHistory();
                if (!m_history->popup()->isVisible()) {
                    Q_EMIT focusViewRequest();
                }
            }
            return true;
        }
    }
    if (popup && watched == popup && event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent *>(event)->key();
        const QModelIndex current = popup->currentIndex();
        const bool chosen = current.isValid() && popup->selectionModel()->isSelected(current);
        if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            if (chosen) {
                searchFor(current.data().toString());
            } else {
                popup->hide();
                slotReturnPressed();
            }
            return true;
        }
        if (key == Qt::Key_Escape) {
            popup->hide();
            return true;
        }
        if (key == Qt::Key_Delete && chosen) {
            History::remove(current.data().toString());
            showHistory(m_searchTermEditor->text());
            return true;
        }
    } else if (popup && watched == popup->viewport() && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease)) {
        const QPoint position = static_cast<QMouseEvent *>(event)->position().toPoint();
        const QModelIndex index = popup->indexAt(position);
        if (index.isValid() && HistoryDelegate::crossRect(popup->visualRect(index)).contains(position)) {
            if (event->type() == QEvent::MouseButtonRelease) {
                History::remove(index.data().toString());
                showHistory(m_searchTermEditor->text());
            }
            return true;
        }
    }
    return AnimatedHeightWidget::eventFilter(watched, event);
}

void Bar::slotSearchTermEdited(const QString &text)
{
    DolphinQuery searchConfigurationCopy = *m_searchConfiguration;
    searchConfigurationCopy.setSearchTerm(text);
    updateStateToMatch(std::make_shared<const DolphinQuery>(searchConfigurationCopy));
    // A list which is open follows what is typed; otherwise one only opens by itself if asked to
    if (m_history->popup()->isVisible() || (SearchSettings::historyAlwaysSuggest() && !text.isEmpty())) {
        showHistory(text);
    }

    if (searchConfigurationCopy.searchThrough() == SearchThrough::FileContents && !text.isEmpty()) {
        m_startSearchTimer->stop(); // Reading through files takes long, so it waits for Enter
    } else {
        // The file lists answer as you type. Other searches read the disk or ask Baloo, so they
        // wait for a pause, as in Dolphin.
        m_startSearchTimer->setInterval(searchConfigurationCopy.usesFileList() ? 120 : 500);
        m_startSearchTimer->start();
    }
}

void Bar::slotReturnPressed()
{
    m_history->popup()->hide();
    rememberSearch();
    commitCurrentConfiguration();
    Q_EMIT focusViewRequest();
}

void Bar::commitCurrentConfiguration()
{
    m_startSearchTimer->stop();
    // We return early and avoid searching when the user has not given any information we can search for. They might for example have deleted the search term.
    // In that case we want to show the files of the normal location again.
    if (!isSearchConfigured() && !listsEverything()) {
        if (parentWidget()) {
            parentWidget()->setProperty("orcaSearchLeftTo", m_searchConfiguration->searchPath());
        }
        Q_EMIT urlChangeRequested(m_searchConfiguration->searchPath());
        return;
    }
    Q_EMIT urlChangeRequested(m_searchConfiguration->toUrl());
}

void Bar::slotSaveSearch()
{
    Q_ASSERT_X(isSearchConfigured(),
               "Search::Bar::slotSaveSearch()",
               "Search::Bar::isSearchConfigured() considers this search invalid, so the user should not be able to save this search. The button to save should "
               "be disabled.");
    const QUrl searchUrl = m_searchConfiguration->toUrl();
    Q_ASSERT(searchUrl.isValid() && isSupportedSearchScheme(searchUrl.scheme()));
    DolphinPlacesModelSingleton::instance().placesModel()->addPlace(m_searchConfiguration->title(), searchUrl, QStringLiteral("folder-saved-search-symbolic"));
}

bool Bar::isSearchConfigured() const
{
    // Everything indexed, with nothing typed, counts while it is what the view shows
    if (listsEverything() && parentWidget() && parentWidget()->property("orcaShowsSearch").toBool()) {
        return true;
    }
    if (m_typeWasRemembered && m_searchConfiguration->searchTerm().isEmpty() && !m_searchConfiguration->modifiedSinceDate().isValid()) {
        return false; // the search waits for something to be typed
    }
    return ::isSearchConfigured(m_searchConfiguration);
}

QString Bar::queryTitle() const
{
    return m_searchConfiguration->title();
}

int Bar::preferredHeight() const
{
    // The second row's place and size come from the widgets' geometry, which there is none of
    // before the first layout: the bar then stayed cut off below its first row.
    const int rowY = m_topLayout->contentsMargins().top() + m_topLayout->itemAt(0)->sizeHint().height() + m_topLayout->spacing();
    const int rowHeight = std::max(m_secondRowLayout->sizeHint().height(), m_everywhereButton->sizeHint().height());
    return std::max(m_secondRowLayout->geometry().y(), rowY) + rowHeight + Dolphin::LAYOUT_SPACING_SMALL;
}
