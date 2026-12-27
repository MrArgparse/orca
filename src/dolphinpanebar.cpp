/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "dolphinpanebar.h"

#include "customactions/customactions.h"

#include "dolphinmainwindow.h"
#include "dolphintabpage.h"
#include "dolphinurlnavigator.h"
#include "dolphinviewcontainer.h"
#include "trash/dolphintrash.h"

#include <KActionCollection>
#include <KActionSelector>
#include <KConfigGroup>
#include <KIO/ApplicationLauncherJob>
#include <KIO/CommandLauncherJob>
#include <KLocalizedString>
#include <KNotificationJobUiDelegate>
#include <KService>
#include <KSharedConfig>

#include <QApplication>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QIconEngine>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace
{
const QString Location = QStringLiteral("url");
const QString Separator = QStringLiteral("|");
constexpr int MinimumLocationWidth = 160;

KConfigGroup configGroup()
{
    return KSharedConfig::openStateConfig()->group(QStringLiteral("PaneToolbar"));
}

QList<DolphinPaneBar *> &allBars()
{
    static QList<DolphinPaneBar *> bars;
    return bars;
}

/** Drawn when asked for, so that the colors are those of the current theme. */
class SymbolEngine : public QIconEngine
{
public:
    explicit SymbolEngine(DolphinPaneBar::Symbol symbol)
        : m_symbol(symbol)
    {
    }

    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State) override
    {
        using Symbol = DolphinPaneBar::Symbol;
        const qreal unit = std::min(rect.width(), rect.height()) / 16.0;
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->translate(QRectF(rect).center() - QPointF(8 * unit, 8 * unit));
        painter->scale(unit, unit);

        const QPalette palette = QApplication::palette();
        const QColor color = palette.color(mode == QIcon::Disabled ? QPalette::Disabled : QPalette::Active, QPalette::WindowText);
        QPen pen(color, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);

        const QRectF frame(1.5, 2.5, 13, 11);
        switch (m_symbol) {
        case Symbol::OnePane:
        case Symbol::SideBySide:
        case Symbol::Stacked:
        case Symbol::FourPanes:
            painter->drawRoundedRect(frame, 1, 1);
            if (m_symbol == Symbol::SideBySide || m_symbol == Symbol::FourPanes) {
                painter->drawLine(QPointF(8, frame.top()), QPointF(8, frame.bottom()));
            }
            if (m_symbol == Symbol::Stacked || m_symbol == Symbol::FourPanes) {
                painter->drawLine(QPointF(frame.left(), 8), QPointF(frame.right(), 8));
            }
            break;
        case Symbol::SwapTopBottom:
            painter->translate(16, 0);
            painter->rotate(90);
            [[fallthrough]];
        case Symbol::SwapLeftRight: // two arrows pointing opposite ways
            painter->drawPolyline(QPolygonF{{2, 5}, {13.5, 5}});
            painter->drawPolyline(QPolygonF{{11, 2.5}, {13.5, 5}, {11, 7.5}});
            painter->drawPolyline(QPolygonF{{14, 11}, {2.5, 11}});
            painter->drawPolyline(QPolygonF{{5, 8.5}, {2.5, 11}, {5, 13.5}});
            break;
        case Symbol::ClosePane: // the red button of the tabs
            painter->setPen(Qt::NoPen);
            painter->setBrush(mode == QIcon::Disabled ? color : QColor(0xda, 0x44, 0x53));
            painter->drawEllipse(QRectF(1.5, 1.5, 13, 13));
            painter->setPen(QPen(Qt::white, 1.4, Qt::SolidLine, Qt::RoundCap));
            painter->drawLine(QPointF(5.5, 5.5), QPointF(10.5, 10.5));
            painter->drawLine(QPointF(10.5, 5.5), QPointF(5.5, 10.5));
            break;
        }
        painter->restore();
    }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
    {
        QPixmap pixmap(size);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        paint(&painter, QRect(QPoint(), size), mode, state);
        return pixmap;
    }

    QIconEngine *clone() const override
    {
        return new SymbolEngine(m_symbol);
    }

private:
    const DolphinPaneBar::Symbol m_symbol;
};
}

QIcon DolphinPaneBar::icon(Symbol symbol)
{
    return QIcon(new SymbolEngine(symbol));
}

QStringList DolphinPaneBar::availableItems()
{
    QStringList available{QStringLiteral("icons"),
                          QStringLiteral("compact"),
                          QStringLiteral("details"),
                          QStringLiteral("go_back"),
                          QStringLiteral("go_forward"),
                          QStringLiteral("go_up"),
                          QStringLiteral("go_home"),
                          QStringLiteral("view_redisplay"),
                          QStringLiteral("swap_panes_horizontally"),
                          QStringLiteral("swap_panes_vertically"),
                          Location,
                          QStringLiteral("toggle_search"),
                          QStringLiteral("show_filter_bar"),
                          QStringLiteral("show_hidden_files"),
                          QStringLiteral("show_preview"),
                          QStringLiteral("view_settings"),
                          QStringLiteral("create_dir"),
                          QStringLiteral("calculate_folder_sizes"),
                          KStandardAction::name(KStandardAction::RenameFile),
                          QStringLiteral("edit_cut"),
                          QStringLiteral("edit_copy"),
                          QStringLiteral("edit_paste"),
                          QStringLiteral("close_pane"),
                          Separator};
    // The custom actions ticked for a toolbar
    const QList<CustomAction> custom = CustomAction::load();
    for (const CustomAction &action : custom) {
        if (action.toolbarListed) {
            available.insert(available.size() - 1, action.actionName());
        }
    }
    return available;
}

QStringList DolphinPaneBar::defaultItems()
{
    return {QStringLiteral("icons"),
            QStringLiteral("compact"),
            QStringLiteral("details"),
            Separator,
            QStringLiteral("go_back"),
            QStringLiteral("go_forward"),
            QStringLiteral("go_up"),
            Separator,
            QStringLiteral("swap_panes_horizontally"),
            QStringLiteral("swap_panes_vertically"),
            Location,
            QStringLiteral("toggle_search"),
            Separator,
            QStringLiteral("close_pane")};
}

QStringList DolphinPaneBar::items()
{
    QStringList items = configGroup().readEntry("Items", defaultItems());
    if (!items.contains(Location)) {
        items.append(Location); // a pane can not do without
    }
    // A custom action which was deleted or unticked since
    const QStringList available = availableItems();
    items.removeIf([&available](const QString &name) {
        return name.startsWith(QLatin1String("custom_")) && !available.contains(name);
    });
    return items;
}

void DolphinPaneBar::setItems(const QStringList &items)
{
    KConfigGroup group = configGroup();
    group.writeEntry("Items", items);
    group.sync();
    for (DolphinPaneBar *bar : std::as_const(allBars())) {
        bar->build();
    }
}

DolphinPaneBar::DolphinPaneBar(DolphinViewContainer *container)
    : QWidget(container)
    , m_container(container)
    , m_navigator(new DolphinUrlNavigator(this))
    , m_layout(new QHBoxLayout(this))
{
    m_layout->setContentsMargins(4, 2, 4, 2);
    m_layout->setSpacing(1);

    m_overflow = new QToolButton(this);
    m_overflow->setText(QStringLiteral("»"));
    m_overflow->setAutoRaise(true);
    m_overflow->setPopupMode(QToolButton::InstantPopup);
    m_overflow->setMenu(new QMenu(m_overflow));
    m_overflow->setToolTip(i18nc("@info:tooltip", "More buttons"));
    connect(m_overflow->menu(), &QMenu::aboutToShow, this, [this] {
        QMenu *menu = m_overflow->menu();
        menu->clear();
        for (const Item &item : std::as_const(m_items)) {
            QAction *action = windowAction(item.name);
            if (action && item.wanted && item.widget->isHidden()) {
                auto entry = menu->addAction(action->icon(), action->text().remove(QLatin1Char('&')));
                connect(entry, &QAction::triggered, this, [this, name = item.name] {
                    trigger(name);
                });
            }
        }
    });

    m_emptyTrash = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-delete")), i18nc("@action:button", "Empty Trash"), this);
    m_emptyTrash->setFlat(true);
    m_emptyTrash->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Ignored);
    connect(m_emptyTrash, &QPushButton::clicked, this, [this] {
        Trash::empty(window());
    });

    m_addNetworkFolder = new QPushButton(QIcon::fromTheme(QStringLiteral("folder-add")), i18nc("@action:button", "Add Network Folder"), this);
    m_addNetworkFolder->setFlat(true);
    m_addNetworkFolder->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Ignored);
    connect(m_addNetworkFolder, &QPushButton::clicked, this, [this] {
        auto job = new KIO::ApplicationLauncherJob(KService::serviceByDesktopName(QStringLiteral("org.kde.knetattach")), this);
        job->setUiDelegate(new KNotificationJobUiDelegate(KJobUiDelegate::AutoErrorHandlingEnabled));
        job->start();
    });

    m_kdeConnect = new QPushButton(QIcon::fromTheme(QStringLiteral("kdeconnect")), i18nc("@action:button", "Open KDE Connect"), this);
    m_kdeConnect->setFlat(true);
    m_kdeConnect->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Ignored);
    connect(m_kdeConnect, &QPushButton::clicked, this, [this] {
        QStringList args;
        if (const QString device = m_navigator->locationUrl().host(); !device.isEmpty()) {
            args << QStringLiteral("--device") << device;
        }
        auto job = new KIO::CommandLauncherJob(QStringLiteral("kdeconnect-app"), args, this);
        job->setDesktopName(QStringLiteral("org.kde.kdeconnect.app"));
        job->setUiDelegate(new KNotificationJobUiDelegate(KJobUiDelegate::AutoErrorHandlingEnabled));
        job->start();
    });

    // Invite typing a server address on the network page
    connect(m_navigator, &KUrlNavigator::urlChanged, this, [this] {
        if (m_navigator->locationUrl().scheme() == QLatin1String("remote")) {
            m_navigator->setUrlEditable(true);
            m_navigator->clearText();
            m_navigator->setPlaceholderText(i18n("Enter server URL (e.g. smb://[ip address])"));
        } else {
            m_navigator->setPlaceholderText(QString());
        }
    });

    build();
    allBars().append(this);
    connect(this, &QObject::destroyed, [this] {
        allBars().removeAll(this);
    });

    auto timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &DolphinPaneBar::refresh);
    timer->start(150);
}

void DolphinPaneBar::build()
{
    for (const Item &item : std::as_const(m_items)) {
        if (item.widget != m_navigator) {
            item.widget->deleteLater();
        }
    }
    m_items.clear();
    while (QLayoutItem *item = m_layout->takeAt(0)) {
        delete item;
    }

    m_built = items();
    for (const QString &name : std::as_const(m_built)) {
        if (name == Location) {
            m_layout->addSpacing(4);
            m_layout->addWidget(m_navigator, 1);
            m_layout->addWidget(m_emptyTrash);
            m_layout->addWidget(m_addNetworkFolder);
            m_layout->addWidget(m_kdeConnect);
            m_layout->addSpacing(4);
            m_items.append({name, m_navigator});
        } else if (name == Separator) {
            auto spacer = new QWidget(this);
            spacer->setFixedWidth(8);
            m_layout->addWidget(spacer);
            m_items.append({name, spacer});
        } else {
            auto button = new QToolButton(this);
            button->setAutoRaise(true);
            button->setFocusPolicy(Qt::NoFocus);
            button->setObjectName(name);
            connect(button, &QToolButton::clicked, this, [this, name] {
                trigger(name);
            });
            m_layout->addWidget(button);
            m_items.append({name, button});
        }
    }
    // Before the close button, which keeps its corner
    const int close = m_built.indexOf(QStringLiteral("close_pane"));
    QWidget *closeButton = close < 0 ? nullptr : m_items.at(close).widget;
    m_layout->insertWidget(closeButton ? m_layout->indexOf(closeButton) : m_layout->count(), m_overflow);
    refresh();
}

QAction *DolphinPaneBar::windowAction(const QString &name) const
{
    auto mainWindow = qobject_cast<DolphinMainWindow *>(window());
    return mainWindow ? mainWindow->actionCollection()->action(name) : nullptr;
}

void DolphinPaneBar::trigger(const QString &name)
{
    auto mainWindow = qobject_cast<DolphinMainWindow *>(window());
    if (!mainWindow) {
        return;
    }
    if (name == QLatin1String("close_pane")) {
        mainWindow->closePane(m_container);
        return;
    }

    m_container->setActive(true);
    auto history = m_container->urlNavigatorInternalWithHistory();
    if (name == QLatin1String("go_back")) {
        history->goBack();
    } else if (name == QLatin1String("go_forward")) {
        history->goForward();
    } else if (QAction *action = windowAction(name)) {
        if (action->menu() && name == QLatin1String("view_settings")) {
            action->menu()->popup(QCursor::pos());
        } else {
            action->trigger();
        }
    }
    refresh();
}

void DolphinPaneBar::refresh()
{
    if (!qobject_cast<DolphinMainWindow *>(window())) {
        return;
    }
    DolphinTabPage *page = nullptr;
    for (QWidget *parent = parentWidget(); parent && !page; parent = parent->parentWidget()) {
        page = qobject_cast<DolphinTabPage *>(parent);
    }
    const auto history = m_container->urlNavigatorInternalWithHistory();
    const auto view = m_container->view();
    bool changed = false;

    for (Item &item : m_items) {
        auto button = qobject_cast<QToolButton *>(item.widget);
        if (!button) {
            continue;
        }
        QAction *action = windowAction(item.name);
        if (!action) {
            continue;
        }
        if (button->icon().cacheKey() != action->icon().cacheKey()) {
            button->setIcon(action->icon());
            button->setToolTip(action->text().remove(QLatin1Char('&')));
        }

        bool wanted = true;
        bool enabled = true;
        bool checked = false;
        if (item.name == QLatin1String("go_back")) {
            enabled = history->historyIndex() + 1 < history->historySize();
        } else if (item.name == QLatin1String("go_forward")) {
            enabled = history->historyIndex() > 0;
        } else if (item.name == QLatin1String("go_up")) {
            enabled = m_container->url().adjusted(QUrl::StripTrailingSlash).path().size() > 1;
        } else if (item.name == QLatin1String("icons")) {
            checked = view->viewMode() == DolphinView::IconsView;
        } else if (item.name == QLatin1String("compact")) {
            checked = view->viewMode() == DolphinView::CompactView;
        } else if (item.name == QLatin1String("details")) {
            checked = view->viewMode() == DolphinView::DetailsView;
        } else if (item.name == QLatin1String("toggle_search")) {
            checked = m_container->isSearchBarVisible();
        } else if (item.name == QLatin1String("show_hidden_files")) {
            checked = view->hiddenFilesShown();
        } else if (item.name == QLatin1String("swap_panes_horizontally")) {
            wanted = page && page->canSwap(Qt::Horizontal, m_container);
        } else if (item.name == QLatin1String("swap_panes_vertically")) {
            wanted = page && page->canSwap(Qt::Vertical, m_container);
        } else if (item.name == QLatin1String("close_pane")) {
            wanted = page && page->splitViewEnabled();
        } else if (m_container->isActive()) {
            // The window's actions describe the active pane
            enabled = action->isEnabled();
            checked = action->isChecked();
        }
        button->setEnabled(enabled);
        button->setCheckable(checked);
        button->setChecked(checked);
        changed = changed || item.wanted != wanted;
        item.wanted = wanted;
    }

    const QUrl url = m_navigator->locationUrl();
    const bool isTrash = url.scheme() == QLatin1String("trash");
    const bool isRemote = url.scheme() == QLatin1String("remote");
    changed = changed || isTrash == m_emptyTrash->isHidden() || isRemote == m_addNetworkFolder->isHidden();
    m_emptyTrash->setVisible(isTrash);
    m_emptyTrash->setEnabled(isTrash && !Trash::isEmpty());
    m_addNetworkFolder->setVisible(isRemote);
    const bool isKdeConnect = url.scheme() == QLatin1String("kdeconnect");
    changed = changed || isKdeConnect == m_kdeConnect->isHidden();
    m_kdeConnect->setVisible(isKdeConnect);

    if (changed) {
        updateOverflow();
    }
}

void DolphinPaneBar::updateOverflow()
{
    // Buttons which do not fit go into the menu, starting at the end. Closing stays reachable.
    const int buttonWidth = m_overflow->sizeHint().width() + m_layout->spacing();
    int needed = MinimumLocationWidth + 16;
    for (const Item &item : std::as_const(m_items)) {
        if (item.wanted && item.widget != m_navigator) {
            needed += item.widget->sizeHint().width() > 0 ? item.widget->sizeHint().width() + m_layout->spacing() : 9;
        }
    }
    const bool overflows = needed > width();
    if (overflows) {
        needed += buttonWidth;
    }

    // What has another way to be reached goes first: the view modes and swapping are in the
    // menus. Navigating and searching stay as long as they can.
    auto rank = [](const QString &name) {
        if (name == Separator) {
            return 0;
        }
        if (name == QLatin1String("icons") || name == QLatin1String("compact") || name == QLatin1String("details") || name == QLatin1String("create_dir")
            || name.startsWith(QLatin1String("edit_"))) {
            return 1;
        }
        if (name.startsWith(QLatin1String("swap_"))) {
            return 2;
        }
        if (name == QLatin1String("go_back") || name == QLatin1String("go_up") || name == QLatin1String("toggle_search")) {
            return 4;
        }
        return 3;
    };
    QList<bool> visible;
    for (const Item &item : std::as_const(m_items)) {
        visible.append(item.wanted);
    }
    for (int round = 0; round <= 4; ++round) {
        for (int i = m_items.size() - 1; i >= 0 && needed > width(); --i) {
            const Item &item = m_items.at(i);
            if (item.widget != m_navigator && visible[i] && item.name != QLatin1String("close_pane") && rank(item.name) == round) {
                visible[i] = false;
                needed -= item.name == Separator ? 9 : item.widget->sizeHint().width() + m_layout->spacing();
            }
        }
    }
    for (int i = 0; i < m_items.size(); ++i) {
        if (m_items.at(i).widget != m_navigator) {
            m_items.at(i).widget->setVisible(visible[i]);
        }
    }
    m_overflow->setVisible(overflows);
}

void DolphinPaneBar::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    updateOverflow();
}

void DolphinPaneBar::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    refresh();
    updateOverflow();
}

void DolphinPaneBar::contextMenuEvent(QContextMenuEvent *event)
{
    QMenu menu(this);
    menu.addAction(QIcon::fromTheme(QStringLiteral("configure-toolbars")), i18nc("@action:inmenu", "Configure Pane Toolbar…"), this, [this] {
        configure(window());
    });
    menu.exec(event->globalPos());
}

void DolphinPaneBar::configure(QWidget *parent)
{
    auto mainWindow = qobject_cast<DolphinMainWindow *>(parent);
    if (!mainWindow) {
        return;
    }
    QDialog dialog(parent);
    dialog.setWindowTitle(i18nc("@title:window", "Configure Pane Toolbar"));
    auto layout = new QVBoxLayout(&dialog);
    auto selector = new KActionSelector(&dialog);
    selector->setAvailableLabel(i18nc("@label:listbox", "Available:"));
    selector->setSelectedLabel(i18nc("@label:listbox", "On every pane:"));
    layout->addWidget(selector);

    auto entry = [mainWindow](const QString &name) {
        auto item = new QListWidgetItem;
        item->setData(Qt::UserRole, name);
        if (name == Location) {
            item->setText(i18nc("@item:inlistbox", "Location bar"));
        } else if (name == Separator) {
            item->setText(i18nc("@item:inlistbox", "--- space ---"));
        } else if (QAction *action = mainWindow->actionCollection()->action(name)) {
            item->setText(action->text().remove(QLatin1Char('&')));
            item->setIcon(action->icon());
        } else {
            item->setText(name);
        }
        return item;
    };
    auto fill = [&](const QStringList &chosen) {
        selector->availableListWidget()->clear();
        selector->selectedListWidget()->clear();
        for (const QString &name : chosen) {
            selector->selectedListWidget()->addItem(entry(name));
        }
        for (const QString &name : availableItems()) {
            if (name == Separator || !chosen.contains(name)) {
                selector->availableListWidget()->addItem(entry(name));
            }
        }
    };
    fill(items());

    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, &dialog, [&fill] {
        fill(defaultItems());
    });
    dialog.resize(560, 420);
    if (dialog.exec() == QDialog::Accepted) {
        QStringList chosen;
        for (int i = 0; i < selector->selectedListWidget()->count(); ++i) {
            chosen.append(selector->selectedListWidget()->item(i)->data(Qt::UserRole).toString());
        }
        setItems(chosen);
        if (mainWindow->customActions()) {
            mainWindow->customActions()->followToolbars();
        }
    }
}

#include "moc_dolphinpanebar.cpp"
