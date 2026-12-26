/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "layoutsdialog.h"

#include "dolphin_generalsettings.h"

#include <KLocalizedString>

#include <QButtonGroup>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QListWidget>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

LayoutsDialog::LayoutsDialog(std::function<Layout()> current, QWidget *parent)
    : QDialog(parent)
    , m_layouts(Layout::load())
{
    setWindowTitle(i18nc("@title:window", "Manage Layouts"));

    auto layout = new QVBoxLayout(this);
    auto row = new QHBoxLayout;
    layout->addLayout(row);
    m_list = new QListWidget;
    row->addWidget(m_list);
    auto column = new QVBoxLayout;
    row->addLayout(column);
    QList<QPushButton *> onSelected;
    auto button = [column, &onSelected](const QString &text) {
        auto result = new QPushButton(text);
        result->setAutoDefault(false);
        column->addWidget(result);
        onSelected.append(result);
        return result;
    };
    auto setDefault = button(i18nc("@action:button", "Set as Default"));
    auto replace = button(i18nc("@action:button", "Replace with Current"));
    auto rename = button(i18nc("@action:button", "Rename…"));
    auto remove = button(i18nc("@action:button", "Delete"));
    column->addStretch();

    auto form = new QFormLayout;
    layout->addLayout(form);
    m_lastTime = new QRadioButton(i18nc("@option:radio", "Open what was open last time"));
    m_default = new QRadioButton(i18nc("@option:radio", "Open the default layout"));
    form->addRow(i18nc("@label", "When Orca starts:"), m_lastTime);
    form->addRow(QString(), m_default);
    // Neither is checked if it starts in the home folder, which is chosen in the settings
    auto group = new QButtonGroup(this);
    group->addButton(m_lastTime);
    group->addButton(m_default);
    m_lastTime->setChecked(GeneralSettings::rememberOpenedTabs());
    m_default->setChecked(!GeneralSettings::rememberOpenedTabs() && Layout::openAtStartup());
    connect(group, &QButtonGroup::buttonClicked, this, [this] {
        const bool last = m_lastTime->isChecked();
        GeneralSettings::setRememberOpenedTabs(last);
        GeneralSettings::self()->save();
        Layout::setOpenAtStartup(!last);
    });

    auto buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    connect(m_list, &QListWidget::currentRowChanged, this, [onSelected](int at) {
        for (QPushButton *entry : onSelected) {
            entry->setEnabled(at >= 0);
        }
    });
    // Each button does its work at once; there is nothing to confirm on the way out
    connect(setDefault, &QPushButton::clicked, this, [this] {
        const int at = m_list->currentRow();
        Layout::setDefaultId(m_layouts.at(at).id);
        fill(at);
    });
    connect(replace, &QPushButton::clicked, this, [this, current] {
        const int at = m_list->currentRow();
        Layout now = current();
        now.id = m_layouts.at(at).id;
        now.name = m_layouts.at(at).name;
        m_layouts[at] = now;
        Layout::store(m_layouts);
    });
    connect(rename, &QPushButton::clicked, this, [this] {
        const int at = m_list->currentRow();
        const QString name =
            QInputDialog::getText(this, i18nc("@title:window", "Rename Layout"), i18nc("@label", "Name:"), QLineEdit::Normal, m_layouts.at(at).name).trimmed();
        if (!name.isEmpty()) {
            m_layouts[at].name = name;
            Layout::store(m_layouts);
            fill(at);
        }
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        const int at = m_list->currentRow();
        m_layouts.removeAt(at);
        Layout::store(m_layouts);
        fill(qMin(at, int(m_layouts.size()) - 1));
    });

    fill(0);
    resize(520, 360);
}

void LayoutsDialog::fill(int row)
{
    const QString standard = Layout::defaultId();
    m_list->clear();
    for (const Layout &layout : std::as_const(m_layouts)) {
        m_list->addItem(layout.id == standard ? i18nc("@item", "%1  (default)", layout.name) : layout.name);
    }
    m_list->setCurrentRow(m_layouts.isEmpty() ? -1 : qMax(0, row));
    if (m_layouts.isEmpty()) {
        Q_EMIT m_list->currentRowChanged(-1);
    }
}

#include "moc_layoutsdialog.cpp"
