/*
 * SPDX-FileCopyrightText: 2014 Emmanuel Pescosta <emmanuelpescosta099@gmail.com>
 * SPDX-FileCopyrightText: 2020 Felix Ernst <felixernst@kde.org>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "dolphintabpage.h"

#include "dolphin_generalsettings.h"
#include "dolphinviewcontainer.h"

#include <QGridLayout>
#include <QHash>
#include <QStyle>

namespace
{
void resetSplitterSizes(QSplitter *splitter)
{
    // Equal, oversized requests are scaled down to equal parts. Zeros would share the
    // space in proportion to each view's minimum size, which can differ.
    splitter->setSizes(QList<int>(splitter->count(), 100000));
}
}

DolphinTabPage::DolphinTabPage(const QUrl &primaryUrl, const QUrl &secondaryUrl, QWidget *parent)
    : QWidget(parent)
    , m_active(true)
{
    QGridLayout *layout = new QGridLayout(this);
    layout->setSpacing(0);
    layout->setContentsMargins(0, 0, 0, 0);

    m_splitter = new DolphinTabPageSplitter(Qt::Horizontal, this);
    m_splitter->setChildrenCollapsible(false);
    layout->addWidget(m_splitter, 0, 0);
    for (auto &column : m_columns) {
        column = new DolphinTabPageSplitter(Qt::Vertical, m_splitter);
        column->setChildrenCollapsible(false);
        m_splitter->addWidget(column);
    }

    addPane(0, primaryUrl);
    if (secondaryUrl.isValid() || GeneralSettings::splitView()) {
        // Provide a second pane, if the given secondary url is valid or if the
        // startup settings are set this way (use the url of the first one).
        addPane(1, secondaryUrl.isValid() ? secondaryUrl : primaryUrl);
    }
    arrange(true);
    connect(m_panes[0]->view(), &DolphinView::urlChanged, this, &DolphinTabPage::activeViewUrlChanged);
    m_panes[0]->setActive(true);
}

QSplitter *DolphinTabPage::paneSplitter() const { return m_splitter; }

bool DolphinTabPage::splitViewEnabled() const
{
    return viewContainers().size() > 1;
}

QList<DolphinViewContainer *> DolphinTabPage::viewContainers() const
{
    QList<DolphinViewContainer *> containers;
    for (const auto &pane : m_panes) {
        if (pane) {
            containers.append(pane);
        }
    }
    return containers;
}

DolphinViewContainer *DolphinTabPage::paneAt(int position) const
{
    return position >= 0 && position < PaneCount ? m_panes[position] : nullptr;
}

int DolphinTabPage::positionOf(const QWidget *container) const
{
    for (int i = 0; i < PaneCount; ++i) {
        if (m_panes[i] && m_panes[i] == container) {
            return i;
        }
    }
    return -1;
}

DolphinViewContainer *DolphinTabPage::primaryViewContainer() const
{
    return viewContainers().value(0);
}

DolphinViewContainer *DolphinTabPage::activeViewContainer() const
{
    return m_panes[m_activePane];
}

DolphinViewContainer *DolphinTabPage::inactiveViewContainer() const
{
    if (m_previousPane != m_activePane && m_panes[m_previousPane]) {
        return m_panes[m_previousPane];
    }
    for (int i = 0; i < PaneCount; ++i) {
        if (i != m_activePane && m_panes[i]) {
            return m_panes[i];
        }
    }
    return nullptr;
}

DolphinViewContainer *DolphinTabPage::addPane(int position, const QUrl &url)
{
    m_panes[position] = createViewContainer(url);
    m_columns[position % 2]->addWidget(m_panes[position]);
    m_panes[position]->show();
    return m_panes[position];
}

void DolphinTabPage::arrange(bool resetSizes)
{
    for (int i = 0; i < PaneCount; ++i) {
        if (m_panes[i]) {
            m_panes[i]->setProperty("orcaPane", i); // the search bar remembers filters per pane
        }
    }
    for (int column = 0; column < 2; ++column) {
        int index = 0;
        for (int position = column; position < PaneCount; position += 2) {
            if (m_panes[position]) {
                if (m_columns[column]->indexOf(m_panes[position]) != index) {
                    m_columns[column]->insertWidget(index, m_panes[position]);
                }
                m_panes[position]->show();
                ++index;
            }
        }
        m_columns[column]->setVisible(index > 0);
    }
    if (resetSizes) {
        resetSplitterSizes(m_splitter);
        for (auto column : m_columns) {
            resetSplitterSizes(column);
        }
    }
}

void DolphinTabPage::makeActive(int position)
{
    if (!m_panes[position]) {
        return;
    }
    const DolphinView *oldView = m_panes[m_activePane] ? m_panes[m_activePane]->view() : nullptr;
    if (position != m_activePane) {
        m_previousPane = m_activePane;
        m_activePane = position;
        if (m_panes[m_previousPane]) {
            m_panes[m_previousPane]->setActive(false);
        }
    }
    const DolphinView *newView = m_panes[position]->view();
    if (newView == oldView) {
        return;
    }
    if (oldView) {
        disconnect(oldView, &DolphinView::urlChanged, this, &DolphinTabPage::activeViewUrlChanged);
    }
    connect(newView, &DolphinView::urlChanged, this, &DolphinTabPage::activeViewUrlChanged);
    Q_EMIT activeViewChanged(m_panes[position]);
    Q_EMIT activeViewUrlChanged(m_panes[position]->url());
}

void DolphinTabPage::removePane(int position)
{
    DolphinViewContainer *pane = m_panes[position];
    if (!pane) {
        return;
    }
    // Something else has to be active before the pane goes
    if (position == m_activePane) {
        const int next = positionOf(inactiveViewContainer());
        if (next < 0) {
            return; // the last one stays
        }
        makeActive(next);
        m_panes[next]->setActive(true);
    }
    m_panes[position] = nullptr;
    pane->blockSignals(true);
    pane->view()->blockSignals(true);
    pane->setParent(nullptr);
    pane->close();
    pane->deleteLater();
    if (m_previousPane == position) {
        m_previousPane = m_activePane;
    }
}

int DolphinTabPage::positionToKeep() const
{
    using Choice = GeneralSettings::EnumCloseSplitViewChoice;
    switch (GeneralSettings::closeSplitViewChoice()) {
    case Choice::ActiveView: // is the one which closes
        return positionOf(inactiveViewContainer());
    case Choice::InactiveView:
        return m_activePane;
    default: // the right one closes
        return positionOf(primaryViewContainer());
    }
}

void DolphinTabPage::setSplitViewEnabled(bool enabled, Animated animated, const QUrl &secondaryUrl)
{
    Q_UNUSED(animated)
    if (splitViewEnabled() == enabled) {
        return;
    }
    if (enabled) {
        setLayoutMode(SideBySide, secondaryUrl);
        return;
    }
    const int keep = positionToKeep();
    for (int i = 0; i < PaneCount; ++i) {
        if (i != keep) {
            removePane(i);
        }
    }
    // The pane which is left takes the first place
    if (keep != 0) {
        m_panes[0] = m_panes[keep];
        m_panes[keep] = nullptr;
        m_activePane = m_previousPane = 0;
    }
    arrange(true);
    m_panes[0]->setActive(true);
    m_panes[0]->slotSplitTabDisabled();
    Q_EMIT panesChanged();
}

DolphinTabPage::Layout DolphinTabPage::layoutMode() const
{
    const bool right = m_panes[1] || m_panes[3];
    const bool left = m_panes[0] || m_panes[2];
    const bool stacked = (m_panes[0] && m_panes[2]) || (m_panes[1] && m_panes[3]);
    if (!stacked) {
        return left && right ? SideBySide : Single;
    }
    return left && right ? Four : Stacked;
}

void DolphinTabPage::setLayoutMode(Layout layout, const QUrl &newUrl)
{
    QList<int> places;
    switch (layout) {
    case Single:
        places = {0};
        break;
    case SideBySide:
        places = {0, 1};
        break;
    case Stacked:
        places = {0, 2};
        break;
    case Four:
        places = {0, 1, 2, 3};
        break;
    }
    const QUrl url = newUrl.isValid() ? newUrl : activeViewContainer()->url();

    // Too many panes: the active one stays, and as many of the others as fit, in their order
    DolphinViewContainer *const current = activeViewContainer();
    for (int i = PaneCount - 1; i >= 0 && viewContainers().size() > places.size(); --i) {
        if (m_panes[i] && m_panes[i] != current) {
            removePane(i);
        }
    }

    const QList<DolphinViewContainer *> panes = viewContainers();
    DolphinViewContainer *const previous = inactiveViewContainer();
    QHash<DolphinViewContainer *, int> placesBefore;
    for (DolphinViewContainer *pane : panes) {
        placesBefore.insert(pane, positionOf(pane));
    }
    for (auto &pane : m_panes) {
        pane = nullptr;
    }
    // Panes stay where they are if the new layout has their place
    QList<DolphinViewContainer *> homeless;
    for (DolphinViewContainer *pane : panes) {
        const int position = placesBefore.value(pane, -1);
        if (places.contains(position) && !m_panes[position]) {
            m_panes[position] = pane;
        } else {
            homeless.append(pane);
        }
    }
    DolphinViewContainer *added = nullptr;
    for (int position : std::as_const(places)) {
        if (!m_panes[position]) {
            if (!homeless.isEmpty()) {
                m_panes[position] = homeless.takeFirst();
            } else {
                DolphinViewContainer *pane = addPane(position, url);
                added = added ? added : pane;
            }
        }
    }
    m_activePane = positionOf(current);
    m_previousPane = std::max(0, positionOf(previous));
    arrange(true);
    if (added) {
        makeActive(positionOf(added));
        added->setActive(true);
    } else if (current) {
        current->setActive(true);
    }
    if (!splitViewEnabled()) {
        activeViewContainer()->slotSplitTabDisabled();
    }
    Q_EMIT panesChanged();
}

void DolphinTabPage::closePane(DolphinViewContainer *container)
{
    const int position = positionOf(container);
    if (position < 0 || !splitViewEnabled()) {
        return;
    }
    removePane(position);
    if (viewContainers().size() == 1 && !m_panes[0]) {
        const int left = positionOf(primaryViewContainer());
        m_panes[0] = m_panes[left];
        m_panes[left] = nullptr;
        m_activePane = m_previousPane = 0;
    }
    // One column with one pane on each row left over shows as that: no sizes to keep
    arrange(true);
    activeViewContainer()->setActive(true);
    if (!splitViewEnabled()) {
        activeViewContainer()->slotSplitTabDisabled();
    }
    Q_EMIT panesChanged();
}

bool DolphinTabPage::canSwap(Qt::Orientation direction, const DolphinViewContainer *pane) const
{
    const int position = positionOf(pane);
    if (position < 0) {
        return false;
    }
    if (direction == Qt::Vertical) {
        return m_panes[position ^ 2];
    }
    const int otherColumn = (position % 2) ^ 1;
    return m_panes[otherColumn] || m_panes[otherColumn + 2];
}

void DolphinTabPage::swapPanes(Qt::Orientation direction)
{
    DolphinViewContainer *const current = activeViewContainer();
    DolphinViewContainer *const previous = inactiveViewContainer();
    if (!canSwap(direction, current)) {
        return;
    }
    const int position = positionOf(current);
    if (direction == Qt::Vertical) {
        std::swap(m_panes[position], m_panes[position ^ 2]);
    } else if (!m_panes[position ^ 2]) {
        // A pane with its column to itself: the columns change places
        std::swap(m_panes[0], m_panes[1]);
        std::swap(m_panes[2], m_panes[3]);
    } else {
        // The pane beside it, or else the tall one which is all there is on the other side
        std::swap(m_panes[position], m_panes[m_panes[position ^ 1] ? position ^ 1 : position ^ 3]);
    }
    m_activePane = positionOf(current);
    m_previousPane = std::max(0, positionOf(previous));

    // The sizes belong to the places, so the panes trade them as well
    const QList<int> widths = m_splitter->sizes();
    const QList<int> heights[2] = {m_columns[0]->sizes(), m_columns[1]->sizes()};
    arrange(false);
    m_splitter->setSizes(widths);
    for (int column = 0; column < 2; ++column) {
        const int count = m_columns[column]->count();
        m_columns[column]->setSizes(heights[column].size() == count ? heights[column] : heights[1 - column]);
    }
    current->setActive(true);
    Q_EMIT panesChanged();
}

KFileItemList DolphinTabPage::selectedItems() const
{
    KFileItemList items;
    for (DolphinViewContainer *pane : viewContainers()) {
        items += pane->view()->selectedItems();
    }
    return items;
}

int DolphinTabPage::selectedItemsCount() const
{
    int count = 0;
    for (DolphinViewContainer *pane : viewContainers()) {
        count += pane->view()->selectedItemsCount();
    }
    return count;
}

void DolphinTabPage::markUrlsAsSelected(const QList<QUrl> &urls)
{
    for (DolphinViewContainer *pane : viewContainers()) {
        pane->view()->markUrlsAsSelected(urls);
    }
}

void DolphinTabPage::markUrlAsCurrent(const QUrl &url)
{
    for (DolphinViewContainer *pane : viewContainers()) {
        pane->view()->markUrlAsCurrent(url);
    }
}

void DolphinTabPage::refreshViews()
{
    for (DolphinViewContainer *pane : viewContainers()) {
        pane->readSettings();
    }
}

QList<QList<int>> DolphinTabPage::paneSizes() const
{
    return {m_splitter->sizes(), m_columns[0]->sizes(), m_columns[1]->sizes()};
}

void DolphinTabPage::setPaneSizes(const QList<QList<int>> &sizes)
{
    if (sizes.size() != 3) {
        return;
    }
    DolphinTabPageSplitter *splitters[] = {m_splitter, m_columns[0], m_columns[1]};
    for (int i = 0; i < 3; ++i) {
        if (sizes.at(i).size() == splitters[i]->count()) {
            splitters[i]->setSizes(sizes.at(i));
        }
    }
}

QByteArray DolphinTabPage::saveState() const
{
    QByteArray state;
    QDataStream stream(&state, QIODevice::WriteOnly);

    stream << quint32(5); // Tab state version

    quint8 places = 0;
    for (int i = 0; i < PaneCount; ++i) {
        places |= m_panes[i] ? 1 << i : 0;
    }
    stream << places;
    for (DolphinViewContainer *pane : viewContainers()) {
        // The session keeps the folders of the first two panes only
        stream << pane->url();
        stream << pane->urlNavigatorInternalWithHistory()->isUrlEditable();
        pane->view()->saveState(stream);
    }
    stream << quint8(m_activePane);
    stream << m_splitter->saveState() << m_columns[0]->saveState() << m_columns[1]->saveState();
    stream << m_customLabel;

    return state;
}

void DolphinTabPage::restoreState(const QByteArray &state)
{
    if (state.isEmpty()) {
        return;
    }

    QByteArray sd = state;
    QDataStream stream(&sd, QIODevice::ReadOnly);

    // Read the version number of the tab state and check if the version is supported.
    quint32 version = 0;
    stream >> version;
    if (version < 4 || version > 5) {
        // The version of the tab state isn't supported, we can't restore it.
        return;
    }

    quint8 places = 1;
    if (version == 4) { // one or two panes
        bool isSplit = false;
        stream >> isSplit;
        places = isSplit ? 3 : 1;
    } else {
        stream >> places;
    }
    // A state which is shorter than it was written is what a session file that could not
    // hold it all gives back.
    if (stream.status() != QDataStream::Ok || places == 0 || places > 15) {
        return;
    }
    const QUrl url = activeViewContainer()->url();
    for (int i = 0; i < PaneCount; ++i) {
        if ((places & (1 << i)) && !m_panes[i]) {
            addPane(i, url);
        }
    }
    m_activePane = 0;
    while (!m_panes[m_activePane]) {
        ++m_activePane;
    }
    for (int i = 0; i < PaneCount; ++i) {
        if (!(places & (1 << i))) {
            removePane(i);
        }
    }
    arrange(true);

    for (DolphinViewContainer *pane : viewContainers()) {
        if (version >= 5) {
            QUrl paneUrl;
            stream >> paneUrl;
            if (stream.status() != QDataStream::Ok) {
                return;
            }
            if (paneUrl != pane->url()) {
                pane->setUrl(paneUrl);
            }
        }
        bool isEditable = false;
        stream >> isEditable;
        pane->urlNavigatorInternalWithHistory()->setUrlEditable(isEditable);
        pane->restoreViewState(stream);
    }

    int active = 0;
    if (version == 4) {
        bool primaryActive = true;
        stream >> primaryActive;
        active = primaryActive || !m_panes[1] ? 0 : 1;
    } else {
        quint8 position = 0;
        stream >> position;
        active = position;
    }
    if (stream.status() != QDataStream::Ok) {
        return;
    }
    if (paneAt(active)) {
        for (DolphinViewContainer *pane : viewContainers()) {
            pane->setActive(false);
        }
        m_activePane = active;
        paneAt(active)->setActive(true);
    }
    Q_EMIT panesChanged();

    // Panes start out equal, so the sizes which follow are not used
    QByteArray sizes;
    stream >> sizes;
    if (version == 5) {
        stream >> sizes >> sizes;
    } else {
        int lastPosition = 0;
        stream >> lastPosition;
    }
    if (stream.status() == QDataStream::Ok && !stream.atEnd()) {
        QString tabTitle;
        stream >> tabTitle;
        if (stream.status() == QDataStream::Ok) {
            setCustomLabel(tabTitle);
        }
    }
}

void DolphinTabPage::setActive(bool active)
{
    if (active) {
        m_active = active;
    } else {
        // we should bypass changing active view in split mode
        m_active = !splitViewEnabled();
    }
    if (active) {
        for (DolphinViewContainer *pane : viewContainers()) {
            if (pane != activeViewContainer()) {
                pane->setActive(false);
            }
        }
    }
    activeViewContainer()->setActive(active);
}

void DolphinTabPage::setCustomLabel(const QString &label)
{
    m_customLabel = label;
}

QString DolphinTabPage::customLabel() const
{
    return m_customLabel;
}

void DolphinTabPage::slotViewActivated()
{
    // Switch to the pane of the view that emitted activated(). m_activePane might be for another tab.
    if (!m_active) {
        return;
    }
    for (int i = 0; i < PaneCount; ++i) {
        if (m_panes[i] && m_panes[i]->view() == sender()) {
            makeActive(i);
        }
    }
}

void DolphinTabPage::slotViewUrlRedirection(const QUrl &oldUrl, const QUrl &newUrl)
{
    Q_UNUSED(oldUrl)
    Q_EMIT activeViewUrlChanged(newUrl);
}

void DolphinTabPage::switchActiveView()
{
    // Goes around the panes: along the top row, then the bottom one
    for (int step = 1; step < PaneCount; ++step) {
        if (auto pane = m_panes[(m_activePane + step) % PaneCount]) {
            pane->setActive(true);
            return;
        }
    }
}

void DolphinTabPage::connectToContainerView(DolphinViewContainer *container) const
{
    const DolphinView *view = container->view();
    connect(view, &DolphinView::activated, this, &DolphinTabPage::slotViewActivated);
    connect(view, &DolphinView::toggleActiveViewRequested, this, &DolphinTabPage::switchActiveView);
    connect(view, &DolphinView::redirection, this, &DolphinTabPage::slotViewUrlRedirection);
}

DolphinViewContainer *DolphinTabPage::createViewContainer(const QUrl &url)
{
    DolphinViewContainer *container = new DolphinViewContainer(url, m_splitter);
    container->setActive(false);
    connectToContainerView(container);

    connect(container, &DolphinViewContainer::viewReplaced, this, [this, container] {
        connectToContainerView(container);
        if (container == activeViewContainer()) {
            // The connection that makes the tab and window titles follow this container was
            // made to the view it held until now, and went away with it.
            connect(container->view(), &DolphinView::urlChanged, this, &DolphinTabPage::activeViewUrlChanged);
            Q_EMIT activeViewUrlChanged(container->url());
        }
    });

    return container;
}

DolphinTabPageSplitterHandle::DolphinTabPageSplitterHandle(Qt::Orientation orientation, QSplitter *parent)
    : QSplitterHandle(orientation, parent)
    , m_mouseReleaseWasReceived(false)
{
}

bool DolphinTabPageSplitterHandle::event(QEvent *event)
{
    switch (event->type()) {
    case QEvent::MouseButtonPress:
        m_mouseReleaseWasReceived = false;
        break;
    case QEvent::MouseButtonRelease:
        if (m_mouseReleaseWasReceived) {
            resetSplitterSizes(splitter());
        }
        m_mouseReleaseWasReceived = !m_mouseReleaseWasReceived;
        break;
    case QEvent::MouseButtonDblClick:
        m_mouseReleaseWasReceived = false;
        resetSplitterSizes(splitter());
        break;
    default:
        break;
    }

    return QSplitterHandle::event(event);
}

DolphinTabPageSplitter::DolphinTabPageSplitter(Qt::Orientation orientation, QWidget *parent)
    : QSplitter(orientation, parent)
{
}

QSplitterHandle *DolphinTabPageSplitter::createHandle()
{
    return new DolphinTabPageSplitterHandle(orientation(), this);
}

#include "moc_dolphintabpage.cpp"
