/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "historydialog.h"

#include "searchhistory.h"

#include "orcadate.h"

#include <KLocalizedString>

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QShortcut>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

using namespace Search;

namespace
{
/** The columns sort by number and by time, not by how those are written. */
class HistoryItem : public QTreeWidgetItem
{
public:
    using QTreeWidgetItem::QTreeWidgetItem;

    bool operator<(const QTreeWidgetItem &other) const override
    {
        const int column = treeWidget()->sortColumn();
        if (column == 0) {
            return text(0).localeAwareCompare(other.text(0)) < 0;
        }
        return data(column, Qt::UserRole).toLongLong() < other.data(column, Qt::UserRole).toLongLong();
    }
};
}

HistoryDialog::HistoryDialog(QWidget *parent, bool canSearch)
    : QDialog(parent)
{
    setWindowTitle(i18nc("@title:window", "Search History"));

    m_filter = new QLineEdit;
    m_filter->setPlaceholderText(i18nc("@info:placeholder", "Filter…"));
    m_filter->setClearButtonEnabled(true);

    m_list = new QTreeWidget;
    m_list->setHeaderLabels({i18nc("@title:column", "Search"), i18nc("@title:column", "Times used"), i18nc("@title:column", "Last used")});
    m_list->setRootIsDecorated(false);
    m_list->setUniformRowHeights(true);
    m_list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_list->header()->setStretchLastSection(false);
    m_list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_list->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_list->sortByColumn(2, Qt::DescendingOrder);
    m_list->setSortingEnabled(true);

    auto buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    if (canSearch) {
        m_search = buttons->addButton(i18nc("@action:button", "Search"), QDialogButtonBox::ActionRole);
        m_search->setIcon(QIcon::fromTheme(QStringLiteral("search")));
        connect(m_search, &QPushButton::clicked, this, &HistoryDialog::search);
    }
    m_edit = buttons->addButton(i18nc("@action:button", "Edit"), QDialogButtonBox::ActionRole);
    m_edit->setIcon(QIcon::fromTheme(QStringLiteral("document-edit")));
    m_remove = buttons->addButton(i18nc("@action:button", "Remove"), QDialogButtonBox::ActionRole);
    m_remove->setIcon(QIcon::fromTheme(QStringLiteral("edit-delete")));
    // Enter in the filter box must not press one of these
    for (auto button : buttons->buttons()) {
        static_cast<QPushButton *>(button)->setAutoDefault(false);
    }
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto layout = new QVBoxLayout(this);
    layout->addWidget(m_filter);
    layout->addWidget(m_list);
    layout->addWidget(buttons);

    connect(m_filter, &QLineEdit::textChanged, this, &HistoryDialog::fill);
    connect(m_list, &QTreeWidget::itemSelectionChanged, this, &HistoryDialog::updateButtons);
    connect(m_list, &QTreeWidget::itemActivated, this, [this] {
        if (m_search) {
            search();
        }
    });
    connect(m_edit, &QPushButton::clicked, this, [this] {
        if (auto item = m_list->currentItem()) {
            m_list->editItem(item, 0);
        }
    });
    connect(m_remove, &QPushButton::clicked, this, [this] {
        const auto selected = m_list->selectedItems();
        for (auto item : selected) {
            History::remove(item->data(0, Qt::UserRole).toString());
        }
        fill();
    });
    auto removeKey = new QShortcut(QKeySequence::Delete, m_list);
    removeKey->setContext(Qt::WidgetShortcut);
    connect(removeKey, &QShortcut::activated, m_remove, &QPushButton::click);
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    connect(m_list, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item) {
        if (m_filling) {
            return;
        }
        History::rename(item->data(0, Qt::UserRole).toString(), item->text(0));
        // Not while the editor is still being put away
        QTimer::singleShot(0, this, &HistoryDialog::fill);
    });

    fill();
    resize(fontMetrics().height() * 36, fontMetrics().height() * 24);
}

void HistoryDialog::fill()
{
    m_filling = true;
    m_list->setSortingEnabled(false);
    m_list->clear();
    const QList<History::Entry> entries = History::list();
    for (const History::Entry &entry : entries) {
        if (!entry.term.contains(m_filter->text(), Qt::CaseInsensitive)) {
            continue;
        }
        auto item = new HistoryItem(m_list,
                                    {entry.term,
                                     locale().toString(entry.count),
                                     OrcaDate::chosen() ? OrcaDate::iso(entry.lastUsed) : locale().toString(entry.lastUsed, QLocale::ShortFormat)});
        item->setData(0, Qt::UserRole, entry.term);
        item->setData(1, Qt::UserRole, entry.count);
        item->setData(2, Qt::UserRole, entry.lastUsed.toSecsSinceEpoch());
        item->setFlags(item->flags() | Qt::ItemIsEditable);
    }
    m_list->setSortingEnabled(true);
    m_filling = false;
    updateButtons();
}

void HistoryDialog::updateButtons()
{
    const auto selected = m_list->selectedItems().size();
    if (m_search) {
        m_search->setEnabled(selected == 1);
    }
    m_edit->setEnabled(selected == 1);
    m_remove->setEnabled(selected > 0);
}

void HistoryDialog::search()
{
    const auto selected = m_list->selectedItems();
    if (selected.size() == 1) {
        const QString term = selected.first()->text(0);
        accept();
        Q_EMIT searchRequested(term);
    }
}

#include "moc_historydialog.cpp"
